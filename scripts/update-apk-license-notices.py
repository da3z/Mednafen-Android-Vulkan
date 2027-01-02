"""Add overlay attribution to the existing APK without changing executable content."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--java', required=True, help='Path to java.exe')
    args = parser.parse_args()
    apk = ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk'
    build = ROOT/'build/license-update'
    build.mkdir(parents=True, exist_ok=True)
    tools = ROOT/'tools/android-sdk/build-tools/35.0.0'
    additions = {
        'assets/licenses/common-overlays-COPYING': (ROOT/'gamepads/COPYING').read_bytes(),
        'assets/licenses/common-overlays-NOTICE.md': (ROOT/'gamepads/NOTICE.md').read_bytes(),
    }
    original = apk.read_bytes()
    with zipfile.ZipFile(apk) as src:
        entries = {i.filename: src.read(i) for i in src.infolist()
                   if not i.filename.startswith('META-INF/')}
        with zipfile.ZipFile(build/'unsigned.apk', 'w', zipfile.ZIP_DEFLATED) as dest:
            for i in src.infolist():
                if not i.filename.startswith('META-INF/') and i.filename not in additions:
                    dest.writestr(i, src.read(i))
            for name, data in additions.items():
                dest.writestr(name, data)
    subprocess.run([str(tools/'zipalign.exe'), '-f', '-P', '16', '4',
                    str(build/'unsigned.apk'), str(build/'aligned.apk')], check=True)
    signer = [args.java, '-jar', str(tools/'lib/apksigner.jar')]
    subprocess.run(signer + ['sign', '--ks', str(ROOT/'tools/android-debug.keystore'),
                            '--ks-pass', 'pass:android', '--key-pass', 'pass:android',
                            '--out', str(build/'signed.apk'), str(build/'aligned.apk')], check=True)
    subprocess.run(signer + ['verify', '--verbose', str(build/'signed.apk')], check=True)
    subprocess.run([str(tools/'zipalign.exe'), '-c', '-P', '16', '4', str(build/'signed.apk')], check=True)
    with zipfile.ZipFile(build/'signed.apk') as updated:
        assert updated.testzip() is None
        payload = {n: updated.read(n) for n in updated.namelist() if not n.startswith('META-INF/')}
    assert set(payload) == set(entries) | set(additions)
    assert all(payload[n] == data for n, data in entries.items() if n not in additions)
    assert all(payload[n] == data for n, data in additions.items())
    data = (build/'signed.apk').read_bytes()
    for target in (apk, ROOT/'artifacts/1.32.1.apk'):
        target.write_bytes(data)
        target.with_suffix('.apk.sha256').write_text(f'{sha(data)}  {target.name}\n', encoding='ascii')
    report = {
        'passed': True, 'original_tested_apk_sha256': sha(original), 'apk_sha256': sha(data),
        'changes': sorted(additions), 'signature_and_alignment_verified': True,
        'unchanged_payload_sha256': {n: sha(d) for n, d in entries.items() if n not in additions},
        'notes': ['Only overlay license/attribution assets and APK signature/ZIP packaging changed.',
                  'Executable code and existing resources are byte-identical to the tested APK.',
                  'Historical device and netplay reports retain the tested APK hash; no new runtime tests.'],
    }
    (ROOT/'artifacts/apk-license-update.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    print(json.dumps({k:v for k,v in report.items() if k != 'unchanged_payload_sha256'}, indent=2))


if __name__ == '__main__':
    main()
