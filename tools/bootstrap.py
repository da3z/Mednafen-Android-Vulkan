"""Download project-local, pinned Android build/test dependencies."""
from pathlib import Path
import concurrent.futures, hashlib, subprocess, zipfile, tarfile

ROOT = Path(__file__).resolve().parent
DOWNLOADS = ROOT / 'downloads'
DOWNLOADS.mkdir(parents=True, exist_ok=True)
PACKAGES = [
 ('https://dl.google.com/android/repository/android-ndk-r27d-windows.zip', '56607cbccd3642d4a1991f6bb3114a00f884f426', 'android-sdk/ndk', 'android-ndk-r27d', '27.3.13750724'),
 ('https://dl.google.com/android/repository/platform-35_r02.zip', '0bb560a90a7a2cbd0dd8348224d518b638fe7949', 'android-sdk/platforms', 'android-35', 'android-35'),
 ('https://dl.google.com/android/repository/build-tools_r35_windows.zip', 'af059bb67cf7786f45ee0db85e2d24985df1b4b6', 'android-sdk/build-tools', 'android-15', '35.0.0'),
 ('https://dl.google.com/android/repository/platform-tools_r37.0.4-win.zip', '1f41bf0a29e264e62226a9800c7e5b7c0f2b39e8', 'android-sdk', 'platform-tools', 'platform-tools'),
 ('https://dl.google.com/android/repository/emulator-windows_x64-16970787.zip', '7599293267e61ce67423f87848ff8219da09258b', 'android-sdk', 'emulator', 'emulator'),
 ('https://www.libsdl.org/release/SDL2-2.32.10.tar.gz', None, 'deps', 'SDL2-2.32.10', 'SDL2-2.32.10'),
 ('https://downloads.xiph.org/releases/flac/flac-1.5.0.tar.xz', None, 'deps', 'flac-1.5.0', 'flac-1.5.0'),
 ('https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.xz', None, 'deps', 'libogg-1.3.5', 'libogg-1.3.5'),
 ('https://zlib.net/fossils/zlib-1.3.1.tar.gz', None, 'deps', 'zlib-1.3.1', 'zlib-1.3.1'),
 ('https://ftp.gnu.org/pub/gnu/libiconv/libiconv-1.18.tar.gz', None, 'deps', 'libiconv-1.18', 'libiconv-1.18'),
]

def install(p):
    url, expected, parent, old, new = p
    dest = ROOT / parent / new
    if dest.exists():
        print('EXISTS', dest, flush=True)
        return
    archive = DOWNLOADS / url.rsplit('/', 1)[-1]
    if not archive.exists():
        print('DOWNLOAD', url, flush=True)
        subprocess.run(['curl.exe', '-L', '--fail', '--retry', '3', '--connect-timeout', '30', '--max-time', '900', '--silent', '--show-error', '-o', str(archive.with_suffix(archive.suffix + '.part')), url], check=True)
        archive.with_suffix(archive.suffix + '.part').rename(archive)
    digest = hashlib.file_digest(archive.open('rb'), 'sha1').hexdigest()
    if expected and digest != expected:
        raise ValueError(f'Checksum mismatch {archive}: {digest}')
    print('EXTRACT', archive.name, flush=True)
    base = ROOT / parent
    base.mkdir(parents=True, exist_ok=True)
    if archive.suffix == '.zip':
        with zipfile.ZipFile(archive) as z:
            z.extractall(base)
    else:
        with tarfile.open(archive) as t:
            t.extractall(base, filter='data')
    if old != new:
        (base / old).rename(dest)
    print('READY', dest, flush=True)

if __name__ == '__main__':
    with concurrent.futures.ThreadPoolExecutor(max_workers=5) as pool:
        futures = [pool.submit(install, p) for p in PACKAGES]
        for f in concurrent.futures.as_completed(futures):
            f.result()
