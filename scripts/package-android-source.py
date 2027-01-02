"""Package the Android port and matching library source, excluding games and SDKs."""
from pathlib import Path
import hashlib
import json
import zipfile

ROOT = Path(__file__).resolve().parents[1]
target = ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-source.zip'
directories = ['source/mednafen', 'android', 'scripts', 'mednaffe-0.9.3', 'gamepads', 'licenses',
               'tools/deps/SDL2-2.32.10', 'tools/deps/flac-1.5.0',
               'tools/deps/zlib-1.3.1', 'tools/deps/libiconv-1.18', 'tools/deps/librashader-0.12.0']
files = {ROOT/'README.md', ROOT/'README.ru.md', ROOT/'README-ANDROID-RU.md', ROOT/'tools/bootstrap.py',
         ROOT/'artifacts/PUBLICATION-PRIVACY-AUDIT.json',
         ROOT/'artifacts/publication-verification.json',
         ROOT/'artifacts/apk-license-update.json',
         ROOT/'artifacts/apk-frontend-update.json',
         ROOT/'artifacts/about-license-ui/result.json',
         ROOT/'artifacts/FINAL-AUDIO-NETPLAY-RU.md',
         ROOT/'artifacts/netplay/final-all-audio/final-audit.json'}
for report_name in ('n64-overlay-validation.json', 'n64-current-validation.json', 'independent-state-slots-validation.json'):
    report_path = ROOT/'artifacts'/report_name
    if report_path.exists():
        files.add(report_path)
for name in ('result.json', 'independent-evidence-audit.json', 'movie-evidence-audit.json',
             'connection-1-console-progress.json', 'connection-2-console-progress.json'):
    files.update((ROOT/'artifacts/netplay/console-ime-retroid-final-v2').rglob(name))
for run in ('final-all-audio', 'final-all-audio-repeat', 'final-all-audio-repeat-v2'):
    for name in ('result.json', 'independent-evidence-audit.json', 'movie-evidence-audit.json'):
        files.update((ROOT/'artifacts/netplay'/run).rglob(name))
for directory in directories:
    for path in (ROOT/directory).rglob('*'):
        if not path.is_file() or any(part in ('__pycache__', '.git', 'jniLibs', 'target') for part in path.relative_to(ROOT).parts):
            continue
        # Ship the Slang implementation, not ready-to-use presets or test assets.
        relative = path.relative_to(ROOT).as_posix()
        if (relative.startswith('tools/deps/librashader-0.12.0/test/') or
                path.suffix.lower() in ('.slang', '.slangp', '.glslp') or
                'shaders_slang' in path.relative_to(ROOT).parts):
            continue
        files.add(path)
for name in ('ANDROID12-VALIDATION-RU.md', 'android12-validation.json',
             'smoke/android12-off/result.json', 'smoke/android12-slang/result.json',
             'netplay/android12-slang/result.json', 'netplay/android12-slang/nes/result.json',
             'netplay/android12-slang/psx/result.json', 'android12-ui-final/result.json',
             'SHADERS-VALIDATION-RU.md', 'shader-validation.json', 'shader-ui/result.json',
             'smoke/slang-arm64/result.json', 'smoke/slang-off-arm64/result.json',
             'netplay/slang-arm64/result.json', 'netplay/slang-arm64/nes/result.json', 'netplay/slang-arm64/psx/result.json',
             'GAMEPAD-VALIDATION-RU.md', 'gamepad-tests/result.json', 'gamepad-tests/validation.json',
             'netplay/gamepad-arm64/psx/result.json', 'netplay/gamepad-arm64-nes-repeat/nes/result.json', 'smoke/gamepad-arm64/result.json',
             'smoke/gamepad-arm64-ss-repeat/result.json', 'netplay/gamepad-arm64/result.json',
             'netplay/gamepad-arm64-nes-repeat/result.json', 'FRONTEND-VALIDATION-RU.md', 'android-defaults.cfg', 'frontend/native-comparison.json', 'frontend/validation.json',
             'netplay/frontend-nes-menu-v2/result.json', 'netplay/frontend-nes-menu-audio/result.json', 'smoke/frontend-arm64/result.json',
             'ANDROID-VALIDATION-RU.md', 'NETPLAY-AUDIT-RU.md',
             'netplay-source-audit.json', 'android-runtime.md', 'netplay/README.md',
             'PSX-COMPATIBILITY-FIX-RU.md', 'psx-reset-order-analysis.json',
             'SATURN-TEST-FIX-RU.md', 'saturn-command-evidence.json',
             'live-movie-parser-validation.json',
             'psx-stock-reset-disassembly.txt', 'netplay/latest-summary.json',
             'native-validation.json', 'installed-apk-audit.json',
             'RETROID-ARM64-VALIDATION-RU.md', 'retroid-movie-buffer-analysis.json',
             'netplay/latest-summary-android16-device.json',
             'smoke/retroid-arm64-final/result.json',
             'netplay/retroid-arm64-final/result.json',
             'netplay/retroid-arm64-gg-repeat/result.json',
             'retroid-arm64-evidence-audit.json'):
    files.add(ROOT/'artifacts'/name)
manifest = {}
with zipfile.ZipFile(target, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
    for path in sorted(files):
        relative = path.relative_to(ROOT).as_posix()
        archive.write(path, relative)
        manifest[relative] = hashlib.sha256(path.read_bytes()).hexdigest()
    archive.writestr('SOURCE-MANIFEST.json', json.dumps(manifest, indent=2)+'\n')
with target.open('rb') as handle:
    digest = hashlib.file_digest(handle, 'sha256').hexdigest()
target.with_suffix('.zip.sha256').write_text(f'{digest}  {target.name}\n', encoding='ascii')
print(f'{target}: {len(files)} files, {target.stat().st_size} bytes, SHA256 {digest}')
