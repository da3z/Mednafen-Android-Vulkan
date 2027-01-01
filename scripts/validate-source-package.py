"""Verify the delivery ZIP, manifest, matching source and SHA-256 sidecars."""
from pathlib import Path, PurePosixPath
import hashlib
import json
import zipfile

ROOT = Path(__file__).resolve().parents[1]
archive_path = ROOT / 'artifacts/Mednafen-Vulkan-1.32.1-android-source.zip'
apk_path = ROOT / 'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk'
for path in (archive_path, apk_path):
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    expected = path.with_suffix(path.suffix + '.sha256').read_text('ascii').split()[0]
    assert digest == expected, path
with zipfile.ZipFile(archive_path) as archive:
    assert archive.testzip() is None
    names = archive.namelist()
    assert len(names) == len(set(names))
    manifest = json.loads(archive.read('SOURCE-MANIFEST.json'))
    assert set(names) == set(manifest) | {'SOURCE-MANIFEST.json'}
    for name, expected in manifest.items():
        path = PurePosixPath(name)
        assert not path.is_absolute() and '..' not in path.parts, name
        assert path.parts[0] not in {'roms', 'firmware'}, name
        assert not {'android-sdk', 'jniLibs', '__pycache__'} & set(path.parts), name
        assert path.suffix.lower() not in {'.slang', '.slangp', '.glslp'}, name
        assert 'shaders_slang' not in path.parts, name
        assert not name.startswith('tools/deps/librashader-0.12.0/test/'), name
        data = archive.read(name)
        assert hashlib.sha256(data).hexdigest() == expected, name
        assert hashlib.sha256((ROOT / name).read_bytes()).hexdigest() == expected, name
    psx = 'source/mednafen/src/psx/cdc.cpp'
    assert b'const int32 seek_time = CalcSeekTime' in archive.read(psx)
    assert b'const int32 reset_time = PSX_GetRandU32(0, 3250000)' in archive.read(psx)
    apk_sha = hashlib.sha256(apk_path.read_bytes()).hexdigest()
    update = json.loads(archive.read('artifacts/apk-frontend-update.json'))
    assert update['passed'] and update['apk_sha256'] == apk_sha
    tested_sha = update['original_tested_apk_sha256']
    with zipfile.ZipFile(apk_path) as apk:
        unchanged = update['unchanged_payload_sha256']
        additions = set(update['added_entries'])
        changed = set(update['changed_existing_entries'])
        assert changed == {'classes.dex', 'AndroidManifest.xml', 'resources.arsc'}
        assert all(n.startswith(('res/', 'META-INF/', 'assets/licenses/common-overlays-')) for n in additions)
        assert set(apk.namelist()) == set(unchanged) | additions | changed
        for name, expected in unchanged.items():
            assert hashlib.sha256(apk.read(name)).hexdigest() == expected, name
        assert apk.read('assets/licenses/common-overlays-COPYING') == archive.read('gamepads/COPYING')
        assert apk.read('assets/licenses/common-overlays-NOTICE.md') == archive.read('gamepads/NOTICE.md')
        assert 'res/mipmap-anydpi-v26/ic_launcher.xml' in apk.namelist()
    ui = json.loads(archive.read('artifacts/about-license-ui/result.json'))
    assert ui['passed'] and ui['apk_sha256'] == apk_sha
    for license_path in ('source/mednafen/COPYING', 'mednaffe-0.9.3/COPYING', 'gamepads/COPYING', 'gamepads/NOTICE.md'):
        assert license_path in manifest
    for name in ('native-validation.json', 'installed-apk-audit.json'):
        archived = json.loads(archive.read('artifacts/' + name))
        assert tested_sha in json.dumps(archived), name
    overlay = json.loads(archive.read('artifacts/gamepad-tests/validation.json'))
    assert overlay['passed']  # Historical network report retains its original APK hash.
    shader = json.loads(archive.read('artifacts/shader-validation.json'))
    assert shader['passed'] and shader['apk_sha256'] == tested_sha
    for name in ('shader-ui/result.json', 'gamepad-tests/result.json'):
        current = json.loads(archive.read('artifacts/' + name))
        assert current['passed'] and current['apk_sha256'] == tested_sha, name
    assert 'tools/deps/librashader-0.12.0/Cargo.lock' in manifest
    assert 'android/src/org/mednafen/vulkan/GamepadOverlay.java' in manifest
    assert 'source/mednafen/src/drivers/android-touch.h' in manifest
    assert 'gamepads/clean-outline/19.5x9/ps1.cfg' in manifest
report = {'passed': True, 'files_verified': len(manifest),
          'source_zip_sha256': hashlib.sha256(archive_path.read_bytes()).hexdigest(),
          'apk_sha256': apk_sha, 'crc_and_manifest': True,
          'matches_workspace': True, 'psx_fix_included': True,
          'excluded_private_assets_and_sdk': True}
(ROOT / 'artifacts/source-package-validation.json').write_text(
    json.dumps(report, indent=2) + '\n', encoding='utf8')
print(json.dumps(report, indent=2))
