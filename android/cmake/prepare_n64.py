"""Prepare the pinned ParaLLEl sources and portable accuracy build manifest.

The manifest selects Makefile.common sources with STATIC_LINKING=1,
WITH_DYNAREC=, HAVE_OPENGL=0, HAVE_PARALLEL=1, HAVE_PARALLEL_RSP=1,
HAVE_THR_AL=1, WITH_CRC=brumme, plus build-core.sh's standalone helpers.
"""
import argparse
import hashlib
import json
from pathlib import Path
import tarfile
import subprocess
import sys

p = argparse.ArgumentParser()
p.add_argument('--source', type=Path, required=True)
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
manifest = json.loads(Path(__file__).with_name('n64-manifest.json').read_text())
archive = a.source / 'parallel-n64.tar.xz'
assert hashlib.sha256(archive.read_bytes()).hexdigest() == manifest['archive_sha256'], 'N64 archive differs from pinned manifest'
stamp = manifest['archive_sha256'] + ''.join(hashlib.sha256((a.source / n).read_bytes()).hexdigest()
    for n in ('audio-state.inc', 'legalize-rdp-bank.py', 'restore-vi-clock.py'))
dest = a.output / 'n64-core'
marker = dest / '.mednafen-source-stamp'
if not marker.exists() or marker.read_text() != stamp:
    dest.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as tar:
        tar.extractall(dest, filter='data')
    audio = dest / 'mupen64plus-core/src/plugin/audio_libretro/audio_backend_libretro.c'
    with audio.open('ab') as out:
        out.write(b'\n' + (a.source / 'audio-state.inc').read_bytes())
    for script in ('legalize-rdp-bank.py', 'restore-vi-clock.py'):
        subprocess.run([sys.executable, str(a.source / script), str(dest)], check=True)
    marker.write_text(stamp)
lines = ['# Generated from the pinned ParaLLEl archive.']
for key in ('sources', 'includes'):
    lines.append('set(N64_' + key.upper())
    for name in manifest[key]:
        path = dest / name
        assert path.exists(), path
        lines.append('  "' + path.resolve().as_posix() + '"')
    lines.append(')')
lines.append('set(N64_DEFINES ' + ' '.join(manifest['defines']) + ')')
(a.output / 'n64-sources.cmake').write_text('\n'.join(lines) + '\n')
