"""Put the current source and matching APK in a verified ZIP at project root."""
from pathlib import Path
import hashlib
import io
import json
import zipfile

ROOT = Path(__file__).resolve().parents[1]
source = ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-source.zip'
apk = ROOT/'artifacts/1.32.1.apk'
target = ROOT/'Mednafen-1.32.1-Android-source-and-apk.zip'
manifest = {}
apk_data = apk.read_bytes()
with zipfile.ZipFile(io.BytesIO(apk_data)) as package:
    assert not any(n.lower().endswith(('.slang', '.slangp', '.glslp')) for n in package.namelist())
with zipfile.ZipFile(source) as src, zipfile.ZipFile(target, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as dest:
    for item in src.infolist():
        data = src.read(item.filename)
        assert not item.filename.lower().endswith(('.slang', '.slangp', '.glslp'))
        assert not item.filename.startswith('tools/deps/librashader-0.12.0/test/')
        assert 'shaders_slang' not in Path(item.filename).parts
        dest.writestr(item.filename, data)
        manifest[item.filename] = hashlib.sha256(data).hexdigest()
    dest.writestr('1.32.1.apk', apk_data, compress_type=zipfile.ZIP_STORED)
    manifest['1.32.1.apk'] = hashlib.sha256(apk_data).hexdigest()
    dest.writestr('DELIVERY-MANIFEST.json', json.dumps(manifest, indent=2)+'\n')
with zipfile.ZipFile(target) as check:
    assert check.testzip() is None
    assert len(check.namelist()) == len(set(check.namelist()))
    assert set(check.namelist()) == set(manifest) | {'DELIVERY-MANIFEST.json'}
    for name, expected in manifest.items():
        assert hashlib.sha256(check.read(name)).hexdigest() == expected, name
    assert 'android/AndroidManifest.xml' in manifest
    assert not any(n.startswith(('firmware/', 'roms/')) for n in manifest)
with target.open('rb') as handle:
    digest = hashlib.file_digest(handle, 'sha256').hexdigest()
target.with_suffix('.zip.sha256').write_text(f'{digest}  {target.name}\n', encoding='ascii')
print(json.dumps({'archive':str(target), 'bytes':target.stat().st_size,
                  'files':len(manifest)+1, 'sha256':digest,
                  'apk_sha256':manifest['1.32.1.apk'], 'verified':True}, indent=2))
