#!/usr/bin/env python3
"""Measure N64 Android playback from the first portable state of a local movie.

Private device logs, save states and screenshots stay in the selected output.
ROMs and test state files must be supplied locally by the operator.
"""
import argparse
import gzip
import hashlib
import importlib.util
import json
from pathlib import Path
import secrets
import struct
import time

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('netplay', ROOT/'scripts/test-android-netplay.py')
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--serial', required=True)
    p.add_argument('--game', type=Path, required=True)
    p.add_argument('--state', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--buffer-ms', type=int, default=0)
    p.add_argument('--period-us', type=int, default=0)
    p.add_argument('--boot-thps2', action='store_true', help='Navigate local THPS2 into Career/Hangar instead of loading the state')
    p.add_argument('--seconds', type=float, default=45)
    a = p.parse_args()
    a.output = a.output.resolve()
    a.output.mkdir(parents=True, exist_ok=False)
    a.adb = ROOT/'tools/android-sdk/platform-tools/adb.exe'
    a.package = 'org.mednafen.vulkan'
    a.module = 'n64'
    a.display = 0
    a.shader = None
    a.skip_push = False
    a.firmware = ROOT/'firmware'
    a.server = 'gs.emu-land.net'
    a.port = 4046
    a.game = a.game.resolve(strict=True)
    a.android_adb = r.Adb(a)
    r.prepare_assets(a)
    c = r.AndroidClient(a, a.output, secrets.token_hex(16), 'vulkan')
    cfg = c.adb.read(c.remote_home+'/mednafen.cfg').decode()
    cfg += f'filesys.fname_state perf.%X\nsound.buffer_time {a.buffer_ms}\nsound.period_time {a.period_us}\n'
    for port in range(1, 5):
        for button, sc in {'a':11, 'b':13, 'right':7, 'start':14}.items():
            cfg += f'n64.input.port{port}.gamepad.{button} keyboard 0x0 {sc}\n'
    c.adb.write(c.remote_home+'/mednafen.cfg', cfg.encode())
    data = a.state.read_bytes()
    if data.startswith(b'\x1f\x8b'):
        data = gzip.decompress(data)
    r.require(data.startswith(b'MDFNSVST'), 'Expected portable Mednafen state/movie')
    end = struct.unpack_from('<I', data, 20)[0] & 0x7fffffff
    r.require(32 <= end <= len(data), 'Truncated portable state')
    c.adb.app('mkdir', '-p', c.remote_home+'/mcs')
    c.adb.write(c.remote_home+'/mcs/perf.mc0', gzip.compress(data[:end]))
    with c:
        if a.boot_thps2:
            for key in [ord('H'), ord('K')] + [ord('H')]*5:
                c.press(key, hold=.7, delay=4)
        else:
            c.press(0x76, hold=.7, delay=3)
            r.require('State 0 load error' not in c.logs(), 'State load failed')
        c.send('key 225 1')
        c.send('key 58 1')
        c.send('key 58 0')
        c.send('key 225 0')
        pid = c.adb.shell('pidof', a.package).decode().strip()
        masks = c.adb.app('sh', '-c', f'for f in /proc/{pid}/task/*/status; do cat "$f"; done', check=False)
        (a.output/'thread-status-before.txt').write_bytes(masks)
        c.performance.audio('gameplay-before')
        movie_begin_before = time.monotonic()
        c.start_movie()
        movie_begin_after = time.monotonic()
        started = time.monotonic()
        cycle = 0
        while time.monotonic() - started < a.seconds:
            c.press(ord('H'), hold=.5, delay=.05)
            c.key(ord('D'), True)
            c.press(ord('J'), hold=.12, delay=.05)
            c.key(ord('D'), False)
            time.sleep(.65)
            if cycle in (0, 10, 20):
                image = c.adb.run('exec-out', 'screencap', '-p')
                (a.output/f'gameplay-{cycle}.png').write_bytes(image[image.index(b'\x89PNG'):])
            cycle += 1
        elapsed = time.monotonic() - started
        movie_end_before = time.monotonic()
        states = c.finish_movie(0)
        movie_end_after = time.monotonic()
        c.performance.audio('gameplay-after')
        samples = [s for s in c.performance.samples if started <= c.performance.started+s['elapsed'] <= movie_end_before]
        cpu_average = sum(sum(row['cpu_percent'] for row in s['threads']) for s in samples)/max(1,len(samples))
        duration_min = movie_end_before-movie_begin_after
        duration_max = movie_end_after-movie_begin_before
        frames = sum(len(s.inputs)//s.width for s in states if s.width)
        result = {'state_sha256': hashlib.sha256(data[:end]).hexdigest(), 'wall_seconds': elapsed, 'recorded_frames': frames,
                  'approximate_vi_per_second': frames/((duration_min+duration_max)/2),
                  'vi_per_second_lower_bound': frames/duration_max,
                  'vi_per_second_upper_bound': frames/duration_min,
                  'gameplay_cpu_average': cpu_average, 'gameplay_samples': len(samples),
                  'pid': int(pid),
                  'buffer_ms': a.buffer_ms,
                  'period_us': a.period_us,
                  'note': 'VI rate is bounded by movie hotkey acknowledgement intervals. 100% CPU equals one logical CPU; use gameplay-only samples.'}
        (a.output/'result.json').write_text(json.dumps(result, indent=2))
        print(json.dumps(result), flush=True)

if __name__ == '__main__':
    main()
