"""OEM crank-path behaviour on the linked C167 image.

Above the block threshold the firmware follows the ROM (CC15 2B0B6, XP1
68678): T0 is re-sampled at every block end and never judged against the PEC
count, individual teeth are not judged, and only the gap pattern at the block
ending on tooth 1 can drop sync. A gap found one interval off moves the
boundary of the block in flight (9BB4/9BAC).

Real PEC, T0 counter input, interrupt arbitration and compare outputs run in
the emulator. Faults are injected on one input, or as the lost capture request
right after a block's last transfer that reproduces the logged sync losses.
Checked: no sync loss, no inhibit, the absorb counters and that every spark is
still delivered within one tooth of a fault-free run. Two extra counts in one
block and a wheel with the wrong tooth count still drop sync. No physical
noise or analog behaviour is claimed.

Usage: python tests/test_crank_repair_target.py [--stock-95080]
"""
import sys
import test_oem_scheduler_target as t


def counters(run):
    base = t.variables['timing_health'] + t.layout['TimingHealth,capture_repairs']
    return run.m.mem.read16(base), run.m.mem.read16(base + 2)


def falling_edges(run):
    return run.m.gen['gen0'].edges // 2


def synchronized(rpm, dwell, advance=0, cranking=False):
    run = t.Run(rpm=rpm, dwell=dwell, advance=advance, cranking=cranking)
    run.run_revolutions(4)
    assert run.enabled and run.value(run.rotation, 'Rotation', 'state', 1) == 2, run.report()
    return run


def finish(run, revolutions, allow_faults):
    report = run.run_revolutions(run.m.gen['gen0'].revolutions + revolutions, allow_faults)
    report['absorbed'] = counters(run)
    return report


def scenario(rpm, dwell, inject=(), revolutions=6, allow_faults=False, advance=0):
    """At each (falling edge number, tooth fraction, kind) inject one spike:
    't0' counts on T0 only, 'cc15' captures on CC15 only."""
    run = synchronized(rpm, dwell, advance)
    base = falling_edges(run)
    gen = run.m.gen['gen0']
    for edge, fraction, kind in inject:
        run.run_until(lambda: falling_edges(run) >= base + edge, allow_faults)
        stop = run.m.cpu.cycles + int(fraction * gen.slot_cycles())
        run.run_until(lambda: run.m.cpu.cycles >= stop, allow_faults)
        if kind == 't0':
            assert run.m.timers.count_input('T0', False)
        else:
            run.m.capcom.external_edge('P2', 15, False, run.m.cpu.cycles)
    return finish(run, revolutions, allow_faults)


def lost_request(rpm, dwell, boundary, hold=0.0, revolutions=6):
    """Lose the capture request of the edge right after the last transfer of
    the block ending on `boundary`. With hold > 0 the block-end interrupt is
    instead held off for that many teeth, so the following edge overwrites
    CC15 before its transfer."""
    run = synchronized(rpm, dwell)
    m = run.m
    slot = m.gen['gen0'].slot_cycles()
    state = {'armed': True, 'clear': False, 'until': 0, 'hit': False}
    tooth = lambda: run.value(run.rotation, 'Rotation', 'tooth', 1)
    service = m.pec.service
    poll = m.itc.poll

    def on_service(channel):
        result = service(channel)
        if channel == 2 and result and state['armed'] and (m.pec.pecc[2] & 255) == 0 and \
                tooth() == (31 if boundary == 1 else 1):
            state.update(armed=False, hit=True)
            if hold:
                state['until'] = m.cpu.cycles + int(slot * hold)
            else:
                state['clear'] = True
        return result

    def on_poll():
        if m.cpu.cycles < state['until']:
            return False
        result = poll()
        if state['clear']:
            state['clear'] = False
            m.intctl.regs['CC15IC'] &= ~0x80
        return result

    m.pec.service, m.itc.poll = on_service, on_poll
    report = finish(run, revolutions, False)
    assert state['hit'], report
    return report


def compare(report, control, rpm, early=1, late=0, late_teeth=None):
    """Spark for spark against the fault-free control: none missing or extra.
    Per coil at most `early` sparks exactly one tooth early (the reference was
    one tooth off for that half turn, as on the ROM) and at most `late` sparks
    later than planned (a charge that missed its tooth falls back to the ROM's
    charge-now, fire-by-time path: retarded, never advanced)."""
    tooth_us = 60e6 / rpm / 60
    for pin in control['fire_error_us']:
        got, want = report['fire_error_us'][pin], control['fire_error_us'][pin]
        assert len(got) == len(want), (pin, got, want)
        off = [g - w for g, w in zip(got, want) if abs(g - w) > 2]
        ahead = [d for d in off if d < 0]
        behind = [d for d in off if d > 0]
        assert len(ahead) <= early and len(behind) <= late, (pin, got, want)
        assert all(abs(d + tooth_us) < 0.15 * tooth_us for d in ahead), (pin, got, want)
        if late_teeth is not None:
            assert all(d < (late_teeth + 0.15) * tooth_us for d in behind), (pin, got, want)


CONFIGS = [(2000, 3000), (6000, 5000)]  # the second charges across a block end


def clean(report):
    return report['losses'] == 0 and report['inhibits'] == 0


def case_spikes():
    results = []
    for rpm, dwell in CONFIGS:
        control = scenario(rpm, dwell)
        assert clean(control) and control['absorbed'] == (0, 0), control
        for edge in (3, 11, 17, 26, 33, 41, 49, 55):
            for kind, fraction in (('t0', 0.4), ('cc15', 0.02), ('cc15', 0.5)):
                report = scenario(rpm, dwell, [(edge, fraction, kind)])
                assert clean(report), (rpm, edge, kind, report)
                assert report['absorbed'][0] == 1, (rpm, edge, kind, report)
                compare(report, control, rpm, late=0 if kind == 't0' else 1)
                results.append((rpm, dwell, edge, kind, fraction))
    return results


def case_lost_request():
    """The fault behind the logged cause 5 losses, at both block boundaries."""
    results = []
    for rpm, dwell in ((800, 3000), (1300, 3000), (2000, 3000), (2800, 3000)):
        control = scenario(rpm, dwell)
        for boundary in (1, 31):
            for hold in (0.0, 1.25):
                report = lost_request(rpm, dwell, boundary, hold)
                assert clean(report), (rpm, boundary, hold, report)
                # The block ended one tooth late: its half turn runs one tooth
                # late until the gap check moves the next boundary back.
                compare(report, control, rpm, early=0, late=1, late_teeth=1)
                results.append((rpm, boundary, hold, report['absorbed']))
    return results


def injector_pulses(report):
    return {pin: len(w) for pin, w in report['pulse_widths_us'].items() if pin.startswith(('P7', 'P8'))}


def case_low_rpm():
    """Half-turn blocks from the first gap: no injection may be lost below the
    speed where a block outlasts the 16-bit injector timer, and a crank slower
    than the 200 ms stop timeout per block must stay synchronized."""
    results = []
    for rpm in (120, 200, 300, 500, 800, 1100):
        run = synchronized(rpm, 3000, cranking=rpm <= 300)
        gen = run.m.gen['gen0']
        before = injector_pulses(run.report())
        report = run.run_revolutions(gen.revolutions + 8)
        assert clean(report) and report['state'] == 2, (rpm, report)
        after = injector_pulses(report)
        counts = {pin: after[pin] - before.get(pin, 0) for pin in after}
        assert len(counts) == 4 and all(7 <= n <= 9 for n in counts.values()), (rpm, counts)
        results.append((rpm, counts))
    return results


def case_one_gap_sync():
    """Sync on the first gap, within about one turn of the first edge."""
    run = t.Run(rpm=800, dwell=3000)
    gen = run.m.gen['gen0']
    run.run_until(lambda: run.value(run.rotation, 'Rotation', 'state', 1) == 2, True)
    assert gen.revolutions <= 2, gen.revolutions
    return gen.revolutions


def case_stall():
    """The crank stopping mid-block drops angle and rpm."""
    run = synchronized(300, 3000, cranking=True)
    gen = run.m.gen['gen0']
    slot = gen.slot_cycles()
    gen.enabled = False
    for _ in range(60):  # idle time would take minutes to step through
        run.m.cpu.cycles += int(4 * slot)
        run.m._service()
        stop = run.m.cpu.cycles + 2000
        report = run.run_until(lambda: run.m.cpu.cycles >= stop, True)
    assert report['state'] == 0 and report['inhibits'] & 1, report
    assert not run.value(run.rotation, 'Rotation', 'rpm'), report
    return report


def case_repeated():
    """No guard window: two one-count differences close together are absorbed."""
    report = scenario(2000, 3000, [(5, 0.4, 't0'), (40, 0.4, 't0')], revolutions=4)
    assert clean(report) and report['absorbed'][0] == 2, report
    return report


def case_two_counts():
    """Two extra counts in one block are more than the boundary can absorb."""
    report = scenario(2000, 3000, [(5, 0.3, 't0'), (5, 0.6, 't0')], revolutions=4, allow_faults=True)
    assert report['absorbed'] == (0, 0) and report['losses'] == 1, report
    return report


def case_wrong_wheel():
    """A wheel that does not have 58 teeth per turn fails the gap pattern."""
    run = synchronized(2000, 3000)
    run.m.gen['gen0'].missing = 4
    report = run.run_revolutions(6, True)
    assert report['losses'] and report['inhibits'] & 1, report
    return report


if __name__ == '__main__':
    spikes = case_spikes()
    lost = case_lost_request()
    low = case_low_rpm()
    print(low)
    case_one_gap_sync()
    case_stall()
    case_repeated()
    case_two_counts()
    case_wrong_wheel()
    print('PASS OEM crank path target: %d spike cases, %d lost-request cases, %d low-rpm cases, '
          'one-gap sync, stall, repeated, two-count, wrong wheel' % (len(spikes), len(lost), len(low)))
