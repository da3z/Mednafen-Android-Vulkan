"""Install the official API30 AOSP ARM64 image locally for runtime tests."""
from pathlib import Path
import hashlib
import subprocess
import zipfile

root = Path(__file__).resolve().parent.parent
archive = root / 'tools/downloads/arm64-v8a-30_r02.zip'
archive.parent.mkdir(parents=True, exist_ok=True)
if not archive.exists():
    subprocess.run([
        'curl.exe', '-L', '--fail', '--retry', '3', '--connect-timeout', '20',
        'https://dl.google.com/android/repository/sys-img/android/arm64-v8a-30_r02.zip',
        '-o', str(archive)
    ], check=True)
with archive.open('rb') as handle:
    actual = hashlib.file_digest(handle, 'sha1').hexdigest()
if actual != 'e96298145a5e0bfd6da4816f51b06c520d8dba72':
    raise RuntimeError(f'Official repository checksum mismatch: {actual}')
destination = root / 'tools/android-sdk/system-images/android-30/default'
destination.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(archive) as package:
    package.extractall(destination)
print(destination / 'arm64-v8a')
