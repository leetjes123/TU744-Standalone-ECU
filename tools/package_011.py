"""Assemble the 0.0.11-beta package after builds and verification.

Run tools/package_ecu.py first (it writes release/TU744-v0.0.11-beta/firmware),
with basemaps/TU5JP_1.6_8v_speed_density_v0.0.9.bin as the built-in tune.
Afterwards it zips the package to build/TU744-v0.0.11-beta.zip.
"""
from pathlib import Path
import hashlib
import json
import shutil
import zipfile
from artifacts import verify_firmware

ROOT = Path(__file__).resolve().parents[1]
VERSION = '0.0.11-beta'
BASEMAPS = '0.0.9'
OUT = ROOT/f'release/TU744-v{VERSION}'
verify_firmware(ROOT,ROOT/'build/stock-95080','stock-95080')
image_manifest=json.loads((OUT/'firmware/image-manifest.json').read_text())
assert image_manifest['firmware_version']==VERSION and image_manifest['calibration_schema']==5
assert image_manifest['physical_hardware_validation'] is False
assert hashlib.sha256((OUT/f'firmware/TU744_{VERSION}_M95080.bin').read_bytes()).hexdigest()==image_manifest['binary_sha256']
basemap=f'basemaps/TU5JP_1.6_8v_speed_density_v{BASEMAPS}.bin'
assert hashlib.sha256((ROOT/basemap).read_bytes()).hexdigest()==image_manifest['tune_sha256']
tu3=f'basemaps/TU3JP_1.4_8v_speed_density_v{BASEMAPS}.bin'
files = {
    basemap: basemap,
    tu3: tu3,
    f'build/wizard-{VERSION}/TuningWizard_{VERSION}.exe':f'wizard/TuningWizard_{VERSION}.exe',
    'wizard/OPERATOR_MANUAL.md':'wizard/OPERATOR_MANUAL.md',
    f'docs/RELEASE-{VERSION}.md':'README.md',
    'src/knock_defaults.inc':'src/knock_defaults.inc',
}
not_run=['BENCH AND ENGINE: 0.0.11-beta was never run on a real ECU, a K-line cable, a bench or an engine',
         'Tuning Wizard 0.0.11-beta against a real ECU, including the higher baud rates and the fallback to lower ones',
         'Logging speed: measured in the Keil simulator only, on a build that differs from this one in the version text; the simulator does not count external memory wait states',
         'Idle ignition on the half-turn speed: checked in the simulators with a simple engine model only; a real crank turns less evenly',
         'uVision project build',
         'Known failing, the same on 0.0.10: tests/test_iac_hold.py, tests/test_lifecycle_target.py, tests/test_audit_target.py',
         'Known failing, the same on 0.0.10: tests/test_foreground_target.py stops at the brief DEADLINE inhibit after boot (verification/foreground_image shows the boot without that stop)',
         'Known failing, the same on 0.0.10: tests/test_oem_scheduler_faults.py and tests/test_timing_progress.py, pending_capture in tests/test_output_closure_target.py, case_lost_request in tests/test_crank_repair_target.py',
         'Known failing, the same on 0.0.10: the noise cases of tests/test_scheduler_regressions.py, which also stop tests/test_engine_target.py']
logs={}
for name in [f'firmware-{VERSION}-native',f'firmware-{VERSION}-stock-native',f'keil-{VERSION}-stock-95080',
             f'wizard-{VERSION}-tests',f'wizard-{VERSION}-smoke',f'target-tests-{VERSION}',f'foreground_image-{VERSION}']:
    data=(ROOT/f'build/{name}.log').read_bytes()
    text=data.decode('utf-16' if data.startswith(b'\xff\xfe') else 'utf-8-sig',errors='replace')
    assert not any(m in text for m in ('Traceback','Assertion failed','FAIL')), name
    for root in (str(ROOT),ROOT.as_posix(),str(ROOT).replace('\\','\\\\')):
        text=text.replace(root,'.')
    assert str(Path.home()) not in text and Path.home().as_posix() not in text, name
    logs[f'verification/{name}.log']=text.replace('\r\n','\n')
for source,destination in files.items():
    target=OUT/destination; target.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(ROOT/source,target)
(OUT/'verification').mkdir(exist_ok=True)
for destination,text in logs.items():
    (OUT/destination).write_bytes(text.encode('utf-8'))
(OUT/'verification/NOT-RUN.txt').write_bytes((
    'Not run or known failing for this package:\n'+''.join(f'- {name}\n' for name in not_run)).encode())
inventory=[]
for p in sorted(OUT.rglob('*')):
    if p.is_file() and p.name!='SHA256SUMS.txt':
        inventory.append(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.relative_to(OUT).as_posix())
(OUT/'SHA256SUMS.txt').write_bytes(('\n'.join(inventory)+'\n').encode())
archive=ROOT/f'build/TU744-v{VERSION}.zip'
with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
    for p in sorted(OUT.rglob('*')):
        if p.is_file(): z.write(p,f'TU744-v{VERSION}/'+p.relative_to(OUT).as_posix())
print(f'PASS local {VERSION} package: {len(inventory)} files')
print(OUT)
print(archive)
