"""Install the official API30 AOSP x86_64 image locally for runtime tests."""
from pathlib import Path
import hashlib
import subprocess
import zipfile

root = Path(__file__).resolve().parent.parent
archive = root / 'tools/downloads/x86_64-30_r11.zip'
archive.parent.mkdir(parents=True, exist_ok=True)
if not archive.exists():
    subprocess.run([
        'curl.exe', '-L', '--fail', '--retry', '3', '--connect-timeout', '20',
        'https://dl.google.com/android/repository/sys-img/android/x86_64-30_r11.zip',
        '-o', str(archive)
    ], check=True)
with archive.open('rb') as handle:
    actual = hashlib.file_digest(handle, 'sha1').hexdigest()
if actual != '5e4de3946d46f88856c35efcc4d797b381456347':
    raise RuntimeError(f'Official repository checksum mismatch: {actual}')
destination = root / 'tools/android-sdk/system-images/android-30/default'
destination.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(archive) as package:
    package.extractall(destination)
print(destination / 'x86_64')
