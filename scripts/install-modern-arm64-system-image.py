"""Install the pinned official Android 16 ARM64 image inside this project."""
from pathlib import Path
from datetime import datetime, timezone
import hashlib
import json
import subprocess
import zipfile

root = Path(__file__).resolve().parents[1]
archive = root / 'tools/downloads/arm64-v8a-36_r02.zip'
url = 'https://dl.google.com/android/repository/sys-img/android/arm64-v8a-36_r02.zip'
expected = '62ad6714df790f89c8a8ad32552ffe20bb16fe87'
archive.parent.mkdir(parents=True, exist_ok=True)
if not archive.exists():
    subprocess.run(['curl.exe', '-L', '--fail', '--retry', '3', '--connect-timeout',
                    '20', url, '-o', str(archive)], check=True)
with archive.open('rb') as handle:
    actual = hashlib.file_digest(handle, 'sha1').hexdigest()
if actual != expected:
    raise RuntimeError(f'Official repository checksum mismatch: {actual}')
destination = root / 'tools/android-sdk/system-images/android-36/default'
destination.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(archive) as package:
    package.extractall(destination)
report = {'package': 'system-images;android-36;default;arm64-v8a',
          'archive_url': url, 'official_sha1': expected,
          'installed_directory': str(destination / 'arm64-v8a'),
          'verified_at': datetime.now(timezone.utc).isoformat()}
(root / 'tools/android-modern-arm64-system-image.json').write_text(
    json.dumps(report, indent=2) + '\n', encoding='utf8')
print(json.dumps(report, indent=2))
