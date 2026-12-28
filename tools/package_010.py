"""Assemble the 0.0.10 pre-release package after builds and verification.

Run tools/package_ecu.py first (it writes release/TU744-v0.0.10/firmware),
with basemaps/TU5JP_1.6_8v_speed_density_v0.0.9.bin as the built-in tune.
The package carries Tuning Wizard 0.0.10 from build/wizard-0.0.10, the 0.0.9
basemaps and, apart from them, the two drafts matched to the stock ROM.
Afterwards it zips the package to build/TU744-v0.0.10.zip.
"""
from pathlib import Path
import hashlib
import json
import shutil
import zipfile
from artifacts import verify_firmware

ROOT = Path(__file__).resolve().parents[1]
VERSION = '0.0.10'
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
for draft in ('0.0.9','0.0.10'):
    name=f'TU5JP_1.6_8v_stock_DRAFT_v{draft}.bin'
    files[f'basemaps/{name}']=f'basemaps/draft-do-not-flash/{name}'
not_run=['BENCH AND ENGINE: 0.0.10 was never run on a real ECU, a bench or an engine; for the 0.0.9 changes no such test is recorded either',
         'Tuning Wizard 0.0.10 against a real ECU',
         'Keil comparison of the draft maps: run on 0.0.10-test1, which has no wideband sensor check and is otherwise the same code; three cold starts were repeated on the first 0.0.10 files, also without that check',
         'Wideband sensor check: tested natively, on C167 code in the emulator and with a simulated engine and sensor; its starting values were never tried on a car',
         'Emulator tests run on 0.0.10-test1 and not repeated on this binary: crank path spike cases, scheduler regressions (fuel, load, gap, race)',
         'Foreground boot at 250 rpm: runs without faults, but the time limit of the test is too short to count 12 turns',
         'Known failing, the same on 0.0.9: tests/test_iac_hold.py, tests/test_lifecycle_target.py, tests/test_audit_target.py',
         'Known failing, the same on 0.0.9: tests/test_foreground_target.py stops at the brief DEADLINE inhibit after boot (verification/foreground_image shows the boot without that stop)',
         'Known failing, the same on 0.0.9: tests/test_oem_scheduler_faults.py (all four parts), pending_capture in tests/test_output_closure_target.py, case_lost_request in tests/test_crank_repair_target.py',
         'Known failing, the same on 0.0.9: the noise cases of tests/test_scheduler_regressions.py, which also stop tests/test_engine_target.py']
logs={}
for name in [f'firmware-{VERSION}-native',f'firmware-{VERSION}-stock-native',f'keil-{VERSION}-stock-95080',
             f'wizard-{VERSION}-tests',f'wizard-{VERSION}-smoke',f'target-tests-{VERSION}',f'foreground_image-{VERSION}']:
    data=(ROOT/f'build/{name}.log').read_bytes()
    text=data.decode('utf-16' if data.startswith(b'\xff\xfe') else 'utf-8-sig',errors='replace')
    assert not any(m in text for m in ('Traceback','Assertion failed','FAIL')), name
    for root in (str(ROOT),ROOT.as_posix(),str(ROOT).replace('\\','\\\\')):
        text=text.replace(root,'.')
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
