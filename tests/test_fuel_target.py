"""Exercise schema-4 fuel arithmetic in the actual linked C167 image."""
from pathlib import Path
import os
import re
import subprocess
import test_target as target

root = target.ROOT
out = root / 'build/fuel-policy'
out.mkdir(parents=True, exist_ok=True)
keil = Path(os.environ.get('KEIL_C166', str(Path.home() / 'AppData/Local/Keil_v5/C166')))
fields = {name: f'offsetof(Ecu,{name})' for name in ['cal', 'rotation', 'authority', 'sensors', 'control']}
for typ, members in [('Calibration', ['bytes']), ('Rotation', ['rpm']),
                     ('Authority', ['plan']), ('EnginePlan', ['requested_us', 'pulse_us', 'rpm', 'long_ticks']),
                     ('Controls', ['mode', 'running_at', 'afterstart', 've', 'ae_percent', 'ae_peak',
                                  'key_on', 'target_afr', 'dfco', 'applied_trim', 'trim_enabled', 'wideband_stale']),
                     ('Sensor', ['value', 'quality']),
                     ('Sensors', ['tps', 'clt', 'iat', 'battery', 'map', 'oxygen', 'afr10', 'wideband_ready'])]:
    fields.update({f'{typ}.{member}': f'offsetof({typ},{member})' for member in members})
probe = out / 'layout.c'
probe.write_text('#include "ecu.h"\n#include <stddef.h>\nconst u16 layout[]={' +
                 ','.join(fields.values()) + '};\n')
result = subprocess.run([str(keil / 'BIN/C166.EXE'), str(probe), 'LARGE', 'MOD167', 'SRC',
                         f'INCDIR({root / "include"})'], cwd=out, capture_output=True, text=True)
assert result.returncode == 0 and '0 WARNING(S),  0 ERROR(S)' in result.stdout, result.stdout
values = [int(v, 16) for v in re.findall(r'\bDW\s+([0-9A-F]+)H', probe.with_suffix('.SRC').read_text())]
assert len(values) == len(fields)
layout = dict(zip(fields, values))
variables = {name: int(at, 16) for at, name in re.findall(
    r'^\s+([0-9A-F]{6})H\s+(\w+)\s+VAR', (target.BUILD / 'TU5JP.m66').read_text(), re.M)}
mem = target.mem
base = variables['ecu']
cal = base + layout['cal'] + layout['Calibration.bytes']
rotation = base + layout['rotation']
control = base + layout['control']
plan = base + layout['authority'] + layout['Authority.plan']
checks = 0


def pointer(address, register):
    return {register: address & 0x3fff, register + 1: address >> 14}


def be16(at, value):
    mem.write8(cal + at, value >> 8)
    mem.write8(cal + at + 1, value & 255)


def table(at, value, count=16, wide=False):
    for i in range(count):
        if wide: be16(at + 2*i, value)
        else: mem.write8(cal + at + i, value)


def sensor(name, value, quality=1):
    at = base + layout['sensors'] + layout[f'Sensors.{name}']
    mem.write16(at + layout['Sensor.value'], value & 65535)
    mem.write8(at + layout['Sensor.quality'], quality)


def setup():
    target.call('ecu_init', {8: 1})
    target.call('cal_example', pointer(cal, 8))
    mem.write16(rotation + layout['Rotation.rpm'], 1000)
    mem.write16(plan + layout['EnginePlan.rpm'], 1000)
    mem.write8(control + layout['Controls.mode'], 1)
    sensor('iat', 0); sensor('map', 100); sensor('clt', 20); sensor('battery', 12000)


def fuel(now, expected, bounded=None):
    global checks
    # C166 uses R8..R12, then the user stack; the final pointer straddles it.
    mem.write16(0x383e00, cal >> 14)
    mem.write16(0x383e02, plan & 0x3fff)
    mem.write16(0x383e04, plan >> 14)
    target.call('fuel_plan', {8: now & 65535, 9: now >> 16,
        **pointer(rotation, 10), 12: cal & 0x3fff})
    actual = mem.read16(plan + layout['EnginePlan.requested_us'])
    assert actual == expected, (now, actual, expected)
    assert mem.read16(plan + layout['EnginePlan.pulse_us']) == (min(expected, 25000) if bounded is None else bounded)
    checks += 1


setup()
table(0x490, 80, wide=True)
fuel(0, 2850)
sensor('map', 50); fuel(0, 1850)
sensor('map', 0, 4); fuel(0, 0)
mem.write8(cal + 0x5D4, 1); fuel(0, 2850)
be16(0x5DF, 10000); fuel(0, 4850)
be16(0x5DF, 5000)
table(0x490, 400, wide=True); fuel(0, 10850)
assert mem.read16(control + layout['Controls.ve']) == 400
table(0x490, 0, wide=True); fuel(0, 0)
table(0x490, 80, wide=True)
sensor('iat', 100); fuel(0, (5000*27315//37315)*80//100//2 + 850)
sensor('iat', 0)
table(0, 100, 256); table(0x4B0, 150); table(0x4C0, 10)
mem.write8(control + layout['Controls.mode'], 2)
mem.write16(control + layout['Controls.running_at'], 0xff00)
mem.write16(control + layout['Controls.running_at'] + 2, 0xffff)
fuel(0xffffff00, 4600)
fuel(244, 3975)
fuel(744, 3350)
assert mem.read8(control + layout['Controls.afterstart']) == 100
table(0x4C0, 0); fuel(0xffffff00, 3350)
mem.write16(control + layout['Controls.ae_percent'], 150); fuel(744, 4600)
be16(0x5DF, 10000); fuel(744, 8350)
be16(0x5DF, 5000); table(0x4C0, 10); fuel(0xffffff00, 6475)
mem.write8(control + layout['Controls.mode'], 1); fuel(0xffffff00, 2850)
# Maximum valid VE/MAP/fuel demand must saturate, not wrap before dead time.
mem.write8(cal + 0x5D4, 0); be16(0x5DF, 20000)
table(0x490, 1000, wide=True); sensor('map', 600); sensor('iat', -40)
fuel(0, 60850, 25000)

# Cranking pulses over 25 ms: 32-bit ticks, saturated 16-bit telemetry.
def long_ticks(): return mem.read16(plan + layout['EnginePlan.long_ticks']) | mem.read16(plan + layout['EnginePlan.long_ticks'] + 2) << 16


setup()
mem.write16(rotation + layout['Rotation.rpm'], 220)
be16(0x5DF, 12000); table(0x490, 2000, wide=True); mem.write8(cal + 0x8CF, 85)
fuel(0, 60850, 25000); assert long_ticks() == 0
mem.write8(cal + 0xAC0, 200)
fuel(0, 65535, 65535); assert long_ticks() == 120850 + 120850 // 4
mem.write8(cal + 0xAC0, 100)
fuel(0, 65535, 65535); assert long_ticks() == 125000
mem.write8(control + layout['Controls.mode'], 2); table(0, 255, 256)
mem.write16(rotation + layout['Rotation.rpm'], 600)
table(0x4C0, 0); be16(0x5DF, 50000); fuel(0, 60850, 25000); assert long_ticks() == 0
# After-start by revolutions: 1 % per turn at 6000 rpm, one pass per turn.
setup()
mem.write8(control + layout['Controls.mode'], 2); table(0, 100, 256)
mem.write16(rotation + layout['Rotation.rpm'], 6000)
mem.write8(cal + 0xAB8, 1); table(0xB10, 100); table(0xB20, 100)
mem.write16(control + layout['Controls.running_at'], 5000)
mem.write16(control + layout['Controls.running_at'] + 2, 0)
fuel(5000, 5850); assert mem.read16(control + layout['Controls.afterstart']) == 200
for i in range(1, 69): target.call('fuel_plan', {8: 5000 + 10 * i, 9: 0, **pointer(rotation, 10), 12: cal & 0x3fff})
fuel(5690, 4600); assert mem.read16(control + layout['Controls.afterstart']) == 150

setup()
mem.write8(control + layout['Controls.mode'], 2)
table(0x759, 200, 48); table(0x799, 50, 8); mem.write8(cal + 0x758, 1)


def ae(now, tps, expected, quality=1):
    global checks
    sensor('tps', tps, quality)
    mem.write16(0x383e00, cal >> 14)
    target.call('acceleration_update', {8: now & 65535, 9: now >> 16,
                10: 10, 11: 1000, 12: cal & 0x3fff})
    actual = mem.read16(control + layout['Controls.ae_percent'])
    assert actual == expected, (now, actual, expected)
    checks += 1


ae(0xffffff00, 0, 100)
ae(0xffffff0a, 100, 150)
ae(4, 100, 125)
ae(254, 100, 100)
table(0x799, 0, 8); ae(264, 200, 100)
table(0x799, 255, 8); table(0x759, 255, 48); ae(274, 300, 495)
ae(284, 300, 100, quality=4)
ae(294, 300, 100); ae(304, 300, 100)

# Wideband check: a stuck reading, a sensor that answers, and the overrun cut.
def wideband(now, ms, afr):
    # afr is the reading, or for a live sensor the mixture without trim.
    for now in range(now + 100, now + ms + 1, 100):
        trim = mem.read16(control + layout['Controls.applied_trim'])
        mem.write16(base + layout['sensors'] + layout['Sensors.afr10'], afr if afr > 0 else -afr * 1024 // trim)
        mem.write16(0x383e00, plan >> 14)
        target.call('lambda_update', {8: now & 65535, 9: now >> 16, **pointer(cal, 10), 12: plan & 0x3fff})
    return now, mem.read8(control + layout['Controls.wideband_stale']), mem.read16(control + layout['Controls.applied_trim'])


def wideband_setup(travel, span, lean, time):
    setup()
    for at, value in {0x5D4: 0x20, 0x600: 1, 0x601: 100, 0x602: 200, 0x730: 10, 0x731: 160, 0x732: 96, 0x7BE: 60,
                      0x7BF: 0, 0x8C1: 1, 0x8C7: 0, 0x8CD: 0, 0xADC: travel, 0xADD: span, 0xADE: lean, 0xADF: time}.items():
        mem.write8(cal + at, value)
    be16(0x7BA, 0); be16(0x7BC, 12000); be16(0x90C, 500)
    sensor('clt', 90); sensor('tps', 0); sensor('oxygen', 147)
    mem.write16(control + layout['Controls.running_at'], 0); mem.write16(control + layout['Controls.running_at'] + 2, 0)
    for name, value in {'mode': 2, 'key_on': 1, 'dfco': 0}.items():
        mem.write8(control + layout[f'Controls.{name}'], value)
    for name, value in {'afterstart': 100, 'ae_percent': 100, 'target_afr': 147, 'applied_trim': 1024}.items():
        mem.write16(control + layout[f'Controls.{name}'], value)
    mem.write8(base + layout['sensors'] + layout['Sensors.wideband_ready'], 1)
    return 65000 # the 16-bit part of the time wraps in every case


def expect(result, stale, low, high):
    global checks
    assert result[1] == stale and low <= result[2] <= high, result
    checks += 1
    return result[0]


now = wideband_setup(0, 0, 0, 0); expect(wideband(now, 12000, 160), 0, 1280, 1280)
now = expect(wideband(wideband_setup(12, 3, 0, 0), 2900, 160), 0, 1130, 1160)
now = expect(wideband(now, 5000, 160), 1, 1024, 1024)
now = expect(wideband(now, 1000, 164), 0, 1040, 1090)
now = expect(wideband(wideband_setup(12, 3, 0, 0), 5000, 130), 1, 1024, 1024)
now = expect(wideband(wideband_setup(12, 3, 180, 20), 30000, -168), 0, 1155, 1175)
now = expect(wideband(now, 30000, -126), 0, 870, 890)
now = expect(wideband(wideband_setup(0, 0, 180, 20), 100, 147), 0, 1024, 1024)
mem.write8(control + layout['Controls.dfco'], 1)
now = expect(wideband(now, 1900, 147), 0, 1024, 1024)
now = expect(wideband(now, 400, 147), 2, 1024, 1024)
mem.write8(control + layout['Controls.dfco'], 0); now = expect(wideband(now, 5000, 160), 2, 1024, 1024)
mem.write8(control + layout['Controls.dfco'], 1); now = expect(wideband(now, 300, 190), 0, 1024, 1024)
print(f'PASS {checks} linked C167 fuel/AE cases: VE, multiplicative enrichment, wrap, saturation, neutral recovery, wideband check')
