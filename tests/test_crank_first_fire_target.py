"""First firing during cranking on the linked C167 image.

The crank generator follows a speed profile instead of a fixed rpm: cranking
with compression ripple (slowest at each TDC, 114 degrees after the first
tooth past the gap and every 180 degrees), then one cylinder fires and the
speed climbs to `kick` times the cranking speed over `rise` degrees and sags
back over a turn and a half. Log of 9 Nov: 340 rpm, then 786 rpm within one
0.2 s sample, at each counted sync loss.

Real PEC, T0 counter input, interrupt arbitration and compare outputs run in
the emulator, with the cranking plan of that log (15 degrees, 3 ms dwell,
8.5 ms pulse). The foreground is the supplied heartbeat, so the engine mode
stays CRANKING. Ideal edges: no sensor amplitude, noise or reverse rotation.

--rock replays a starter that nearly stalls on a compression: the crank rocks
back and goes over TDC on the second try, with or without that cylinder
firing. The teeth crossed twice are counted, the half-turn block ends early
and the gap check fails: a counted loss, reason 2, and sync again at the next
gap in the same turn.

Usage: python tests/test_crank_first_fire_target.py [--stock-95080] [--sweep | --rock]
"""
import math
import sys
import test_oem_scheduler_target as t
from c167re.emu.machine import DEFAULT_CLOCK_HZ

REASONS = ['none', 'gap early', 'gap missing', 'irregular', 'noise', 'capture', 'capture fault']
TDC = 114.0


def profile(base, ripple, kick, rise, fired_tdc, decay=540.0):
    def rpm(angle):
        speed = base * (1.0 - ripple * math.cos(math.radians(2.0 * (angle - TDC))))
        since = angle - (TDC + 180.0 * fired_tdc)
        if kick > 1.0 and since > 0:
            gain = 0.5 * (1 - math.cos(math.pi * since / rise)) if since < rise else \
                math.exp(-(since - rise) / decay)
            speed *= 1.0 + (kick - 1.0) * gain
        return speed
    return rpm


def crank(base=320, ripple=0.3, kick=2.5, rise=60, fired_tdc=9, revolutions=10, traffic=True):
    rpm = profile(base, ripple, kick, rise, fired_tdc)
    run = t.Run(rpm=base, dwell=3000, pulse=8500, advance=150, cranking=True, traffic=traffic)
    gen = run.m.gen['gen0']
    hz = getattr(gen, 'clock_hz', DEFAULT_CLOCK_HZ)
    gen.slot_cycles = lambda: max(1, int(hz / rpm((gen.revolutions * 60 + gen.slot) * 6.0 + 3.0)))
    events, seen = [], 0
    health = t.variables['timing_health']
    while gen.revolutions < revolutions:
        target = gen.revolutions * 60 + gen.slot + 1
        run.run_until(lambda: gen.revolutions * 60 + gen.slot >= target, allow_faults=True)
        losses = run.value(run.rotation, 'Rotation', 'losses', 4)
        if losses != seen:
            seen = losses
            angle = (gen.revolutions * 60 + gen.slot) * 6.0
            events.append(dict(revolution=gen.revolutions, slot=gen.slot,
                               after_fired_tdc=round(angle - TDC - 180.0 * fired_tdc),
                               rpm=round(rpm(angle)),
                               reason=REASONS[run.value(run.rotation, 'Rotation', 'loss_reason', 1)],
                               tooth=run.value(run.rotation, 'Rotation', 'loss_tooth', 1)))
    report = run.report()
    base_at = health + t.layout['TimingHealth,capture_repairs']
    return dict(losses=seen, events=events, state=report['state'], inhibits=report['inhibits'],
                absorbed=(run.m.mem.read16(base_at), run.m.mem.read16(base_at + 2)),
                resyncs=run.m.mem.read16(health + t.layout['TimingHealth,capture_resyncs']),
                capture_reason=run.m.mem.read16(health + t.layout['TimingHealth,capture_reason']),
                overruns=report['capture_overruns'],
                sparks={pin: len(v) for pin, v in report['fire_error_us'].items()})


CLOCK_HZ = DEFAULT_CLOCK_HZ

# Edge-list crank: any theta(t), including a stop and reverse rotation. The
# sensor line is high over the first half of each present tooth slot, so a
# tooth crossed backwards gives its edges again in the opposite order.
def level(theta):
    a = theta % 360.0
    slot = int(a // 6.0)
    return 1 if slot < 58 and (a - slot * 6.0) < 3.0 else 0

def edges(omega, t_end, start=0.0, step=20e-6):
    """omega(t, theta) -> rpm (signed). Returns [(cycles, rising, theta)]."""
    out = []; theta = start; lv = level(theta); tt = 0.0
    while tt < t_end:
        w = omega(tt, theta)
        theta += w * 6.0 * step; tt += step
        l = level(theta)
        if l != lv:
            out.append((int(tt * CLOCK_HZ), bool(l), theta)); lv = l
    return out

def play(edge_list, sample=0.02, t_end=None, dwell=3000, advance=150, pulse=8500, mode_cranking=True, trace=True):
    run = t.Run(rpm=320, dwell=dwell, pulse=pulse, advance=advance, cranking=mode_cranking, traffic=True)
    m = run.m; gen = m.gen['gen0']
    t0 = m.cpu.cycles
    q = [(t0 + c, r, th) for c, r, th in edge_list]
    pos = [0]
    def next_deadline():
        return q[pos[0]][0] if pos[0] < len(q) else None
    def poll(now):
        while pos[0] < len(q) and now >= q[pos[0]][0]:
            at, rising, th = q[pos[0]]; pos[0] += 1
            gen._edge(rising, at)
    gen.next_deadline = next_deadline; gen.poll = poll
    health = t.variables['timing_health']
    rows = []; seen = 0; events = []
    end = t0 + int((t_end or (edge_list[-1][0] / CLOCK_HZ + 0.1)) * CLOCK_HZ)
    nxt = t0
    while m.cpu.cycles < end:
        nxt += int(sample * CLOCK_HZ)
        run.run_until(lambda: m.cpu.cycles >= nxt, allow_faults=True)
        R = lambda n, w=2: run.value(run.rotation, 'Rotation', n, w)
        losses = R('losses', 4)
        th = q[pos[0] - 1][2] if pos[0] else 0.0
        row = dict(t=round((m.cpu.cycles - t0) / CLOCK_HZ, 3), theta=round(th), state=R('state', 1), tooth=R('tooth', 1),
                   rpm=R('rpm'), losses=losses, inh=run.value(run.authority, 'Authority', 'inhibits'),
                   resyncs=m.mem.read16(health + t.layout['TimingHealth,capture_resyncs']),
                   absorbed=(m.mem.read16(health + t.layout['TimingHealth,capture_repairs']), m.mem.read16(health + t.layout['TimingHealth,capture_repairs'] + 2)))
        if losses != seen:
            seen = losses
            row['LOSS'] = (REASONS[R('loss_reason', 1)], R('loss_tooth', 1))
            events.append((row['t'], row['theta'], row['LOSS']))
        rows.append(row)
        if trace: print(row, flush=True)
    sparks = sum(1 for c, p, b, v in m.ports.events if p == 'P2' and b in (0, 1) and v == 1)
    return dict(events=events, losses=seen, sparks=sparks, final=rows[-1])


def rock_back(rock_deg=12.0, tdc_index=1, ripple=0.4, kick_peak=790.0, fire=True, t_end=2.6):
    """Starter nearly stalls on a compression, the crank rocks back rock_deg and goes
    over TDC on the second try; that cylinder then fires (or not)."""
    base=320.0; TDC=114.0
    st={'phase':0,'th0':0.0,'t0':0.0,'tdc':None}
    def crank(th): return base*(1-ripple*math.cos(math.radians(2*(th-TDC))))
    def omega(t, th):
        if t < 0.15: return crank(th)*t/0.15
        if st['phase']==0:
            if t>1.0:
                k=math.floor((th-TDC)/180.0)+1
                tdc=TDC+180.0*k
                if (k%2)==tdc_index and tdc-th<20.0: st.update(phase=1,tdc=tdc,th0=th)
            return crank(th)
        if st['phase']==1:                       # stalls 5 deg before TDC
            left=st['tdc']-5.0-th
            if left<=0.05: st.update(phase=2,th0=th); return 0.0
            return max(15.0, crank(th)*left/15.0)
        if st['phase']==2:                       # rocks back
            if rock_deg<=0 or st['th0']-th>=rock_deg: st.update(phase=3,t0=t); return 0.0
            return -80.0
        if st['phase']==3:                       # starter pushes it over
            if th>=st['tdc']: st.update(phase=4); 
            return 60.0+ (crank(th)-60.0)*min(1.0,(t-st['t0'])/0.08)
        d=th-st['tdc']                           # after that TDC
        w=crank(th)
        if fire:
            g=0.5*(1-math.cos(math.pi*d/70.0)) if d<70.0 else math.exp(-(d-70.0)/540.0)
            w=max(w, crank(th)+(kick_peak-crank(th))*g) if d<70 else w*(1+(kick_peak/base-1)*g)
        return w
    return edges(omega, t_end)


if __name__ == '__main__':
    if '--rock' in sys.argv:
        # Near-stall on a compression, rock back, over TDC on the second try.
        for case in [dict(), dict(tdc_index=0), dict(rock_deg=6.0), dict(fire=False), dict(rock_deg=0.0)]:
            result = play(rock_back(**case), trace=False)
            print(case, result['events'], 'losses', result['losses'], flush=True)
        sys.exit(0)
    cases = [dict(kick=1.0), dict(), dict(fired_tdc=10)]
    if '--sweep' in sys.argv:
        cases = [dict(ripple=r, kick=k, rise=s, fired_tdc=f)
                 for r in (0.2, 0.35, 0.5) for k in (2.0, 2.5, 3.0, 3.5) for s in (36, 60, 90) for f in (9, 10)]
    failed = 0
    for case in cases:
        result = crank(**case)
        failed += bool(result['losses'])
        # Compression ripple alone must not cost sparks (10 turns, the first
        # one is spent synchronizing): 0.0.9-test2 delivered 1 of 17.
        if '--sweep' not in sys.argv and case.get('kick') == 1.0:
            assert sum(result['sparks'].values()) >= 16 and not result['losses'], result
        print(case, result, flush=True)
    print(f'{len(cases)} cases, {failed} with a sync loss')
