#!/usr/bin/env python3
"""Real-server interoperability test: untouched Mednafen 1.32.1 and Android Vulkan.

Uses the Windows reference runner's portable state/movie validators. Android's
debug broadcast endpoint supplies SDL input; no emulator protocol is mocked.
Only the user-provided game and firmware paths are copied to Android.
GPL-2.0-or-later.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
import gzip
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import secrets
import shlex
import subprocess
import sys
import tarfile
import tempfile
import time
import traceback
import zlib

ROOT = Path(__file__).resolve().parent.parent
BASE_PATH = ROOT / 'source/mednafen/mswin/vulkan/check-netplay.py'
SPEC = importlib.util.spec_from_file_location('mednafen_desktop_netplay', BASE_PATH)
base = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(base)
PERF_SPEC = importlib.util.spec_from_file_location('android_performance', ROOT/'scripts/android_performance.py')
perf = importlib.util.module_from_spec(PERF_SPEC)
PERF_SPEC.loader.exec_module(perf)
require = base.require
class DesktopClient(base.Client):
    def __init__(self, args, root, key, driver):
        super().__init__(args, root, key, driver)
        # Keep the desktop reference silent, as requested. Its audio device
        # still initializes; Android audio is enabled at volume 100.
        path = self.home / 'mednafen.cfg'
        text = path.read_text(encoding='utf8')
        text = re.sub(r'^sound.volume .*$', 'sound.volume 0', text, flags=re.M)
        path.write_text(text + 'sound 1\n', encoding='utf8')

    def save(self, slot=0):
        directory = self.home / 'mcs'
        old = {f: f.stat().st_mtime_ns for f in directory.glob(f'*.mc{slot}')}
        self.press(0x74, delay=.55)
        deadline = time.monotonic() + 8
        last_error = None
        retry_at = time.monotonic() + 4
        retried = False
        while time.monotonic() < deadline:
            files = list(directory.glob(f'*.mc{slot}'))
            if len(files) == 1 and old.get(files[0]) != files[0].stat().st_mtime_ns:
                try:
                    return base.State(gzip.decompress(files[0].read_bytes()))
                except (OSError, EOFError, zlib.error, RuntimeError, IndexError, base.struct.error) as error:
                    last_error = error
            if not retried and time.monotonic() >= retry_at:
                retried = True
                self.press(ord(str(slot)), hold=.3)
                self.press(0x74, hold=.3, delay=.55)
            time.sleep(.05)
        raise RuntimeError(f'{self.driver}: incomplete or missing updated save: {last_error}')
SDL_SCANCODES = {
    **{ord(chr(ord('A') + i)): 4 + i for i in range(26)},
    **{ord(str(i)): 29 + i for i in range(1, 10)},
    ord('0'): 39, 13: 40, 27: 41,
    **{0x70 + i: 58 + i for i in range(12)},
}


def timestamp():
    return datetime.now(timezone.utc).isoformat()


def live_movie_commands(data):
    """Read complete commands, allowing an unfinished final stream record."""
    if len(data) < 32:
        return []
    require(data[:8] == b'MDFNSVST', 'Invalid live movie header')
    initial_end = base.u32(data, 20) & 0x7fffffff
    if len(data) < initial_end:
        return []
    width = base.State(data).width
    pos, observed = initial_end, []
    while pos < len(data):
        cmd = data[pos]
        pos += 1
        if cmd == 0x80:
            if len(data) < pos + 32:
                break
            require(data[pos:pos+8] == b'MDFNSVST', 'Invalid live movie state')
            pos += base.u32(data, pos + 20) & 0x7fffffff
        elif cmd in (1, 2):
            observed.append(cmd)
        else:
            require(cmd == 0, f'Unexpected live movie command {cmd:02x}')
            pos += width
    return observed


class Adb:
    def __init__(self, args):
        self.prefix = [str(args.adb), '-s', args.serial]
        self.package = args.package
        self.commands = []

    def run(self, *arguments, data=None, check=True, timeout=40):
        command = self.prefix + list(arguments)
        result = subprocess.run(command, input=data, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, timeout=timeout)
        self.commands.append({'time': timestamp(), 'command': command,
                              'returncode': result.returncode})
        if check and result.returncode:
            raise RuntimeError(f'ADB failed ({result.returncode}): {command}\n'
                               f'{result.stderr.decode("utf8", errors="replace")}\n'
                               f'{result.stdout[-1000:].decode("utf8", errors="replace")}')
        return result.stdout

    def shell(self, *arguments, **kwargs):
        return self.run('shell', ' '.join(shlex.quote(str(a)) for a in arguments), **kwargs)

    def app(self, *arguments, **kwargs):
        return self.run('exec-out', shlex.join(['run-as', self.package,
                                                *map(str, arguments)]), **kwargs)

    def write(self, path, content):
        # Windows adb shell stdin can truncate binary payloads at control
        # bytes. Use the binary-safe sync protocol and verify the installed
        # bytes, including configuration writes used by test setup.
        with tempfile.TemporaryDirectory(prefix='mednafen-adb-') as directory:
            source = Path(directory)/'payload'
            source.write_bytes(content)
            self.push_app(source, path)

    def push_app(self, source, target, copy=True):
        source = Path(source)
        with source.open('rb') as handle:
            expected = hashlib.file_digest(handle, 'sha256').hexdigest()
        actual = self.app('sha256sum', target, check=False).decode().split()
        entry = {'source': str(source), 'target': str(target),
                 'size': source.stat().st_size, 'sha256': expected, 'copied': False}
        if actual and actual[0] == expected:
            return entry
        require(copy, f'Android asset missing or SHA256 mismatch: {target}')
        staging = '/data/local/tmp/mednafen-netplay-transfer-' + secrets.token_hex(8)
        self.run('push', str(source), staging, timeout=300)
        self.app('cp', staging, target)
        self.shell('rm', '-f', staging)
        actual = self.app('sha256sum', target).decode().split()
        require(actual and actual[0] == expected,
                f'Android asset SHA256 mismatch: {source}: {actual}, expected {expected}')
        entry['copied'] = True
        return entry

    def read(self, path, check=True):
        return self.app('cat', path, check=check)

    def files(self, directory, pattern):
        output = self.app('find', directory, '-type', 'f', '-name', pattern, check=False)
        return [p.strip() for p in output.decode('utf8', errors='replace').splitlines()
                if p.startswith('/')]


def config(args, key, driver, firmware):
    cfg = {'input.ckdelay': 0, 'sound': 1, 'sound.volume': 100,
           'netplay.host': args.server, 'netplay.port': args.port,
           'netplay.gamekey': key, 'netplay.nick': driver[0] + secrets.token_hex(4),
           'filesys.path_firmware': firmware, 'command.save_movie': 'keyboard 0x0 16'}
    if driver == 'opengl':
        cfg['video.driver'] = driver
    module = args.module
    if driver == 'vulkan' and args.shader:
        cfg[module+'.vulkan.shader'] = args.shader
    port = 'builtin' if module in base.BUILTIN else 'port1'
    device = 'gamepad'
    if module == 'apple2':
        device = 'atari'
        cfg.update({'apple2.input.port1': device, 'apple2.input.port2': device})
    prefix = f'{module}.input.{port}.{device}.'
    action = {'sms': 'fire1', 'gg': 'button1', 'pce': 'i', 'pce_fast': 'i',
              'pcfx': 'i', 'psx': 'cross', 'apple2': 'button'}.get(module, 'a')
    right = {'wswan': 'right-x', 'vb': 'right-l'}.get(module, 'right')
    cfg[prefix + action] = 'keyboard 0x0 11'
    cfg[prefix + right] = 'keyboard 0x0 7'
    if module in ('pce', 'pce_fast'):
        cfg[prefix + 'mode_select'] = ''
    return ''.join(f'{k} {v}\n' for k, v in cfg.items()).encode('utf8')


class AndroidClient:
    def __init__(self, args, root, key, driver):
        self.args = args
        self.adb = args.android_adb
        self.driver = 'vulkan'
        self.module = args.module
        self.recording = False
        self.home = root / 'android'
        self.home.mkdir()
        self.remote_home = (f'/data/user/0/{args.package}/files/netplay-tests/'
                            f'{root.parent.parent.name}/{root.parent.name}/{root.name}')
        self.adb.app('mkdir', '-p', self.remote_home)
        self.adb.write(self.remote_home + '/mednafen.cfg',
                       config(args, key, 'vulkan', args.android_firmware))
        # Intentionally omit all video options: this tests Vulkan as the default.
        native_args = ['-force_module', args.module, args.android_game]
        self.adb.write(self.remote_home + '/arguments.json', json.dumps(native_args).encode('utf8'))
        (self.home / 'launch.json').write_text(json.dumps({
            'time': timestamp(), 'home': self.remote_home, 'args': native_args,
        }, indent=2), encoding='utf8')

    def __enter__(self):
        self.adb.shell('am', 'force-stop', self.args.package)
        self.adb.run('logcat', '-b', 'all', '-c')
        output = self.adb.shell('am', 'start', '-W', '--display', str(self.args.display), '-n',
                                self.args.package + '/.MednafenActivity',
                                '--es', 'home', self.remote_home)
        (self.home / 'am-start.log').write_bytes(output)
        try:
            self.wait_for_log('Vulkan swapchain:', 45)
            if self.args.shader:
                self.wait_for_log('Vulkan Slang frame:', 120)
            (self.home / 'activity-displays.txt').write_bytes(
                self.adb.shell('dumpsys', 'activity', 'activities'))
            self.performance = perf.AndroidPerformanceMonitor(
                self.adb, self.args.package, self.home/'performance').start()
        except BaseException:
            self.stop()
            raise
        return self

    def logs(self):
        return '\n'.join(self.adb.read(self.remote_home + '/' + n, check=False)
                         .decode('utf8', errors='replace')
                         for n in ('stdout.txt', 'stderr.txt'))

    def wait_for_log(self, text, timeout=15):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            log = self.logs()
            if text in log:
                return log
            time.sleep(.15)
        raise RuntimeError(f'Android: missing {text!r}. {self.logs()[-1800:]}')

    def send(self, command):
        result = self.adb.shell('am', 'broadcast', '-a', self.args.package + '.COMMAND',
                                '-p', self.args.package, '--es', 'command', command)
        require(re.search(rb'Broadcast completed: result=1(?:\D|$)', result),
                f'Android command rejected: {command}: {result!r}')

    def key(self, vk, down):
        require(vk in SDL_SCANCODES, f'Missing SDL mapping for Windows key {vk}')
        self.send(f'key {SDL_SCANCODES[vk]} {int(down)}')

    def press(self, vk, hold=.12, delay=.14):
        self.key(vk, True)
        time.sleep(hold)
        self.key(vk, False)
        time.sleep(delay)

    def command(self, text, delay=.33):
        self.send('net ' + text)
        time.sleep(delay)

    def save(self, slot=0):
        directory = self.remote_home + '/mcs'
        # Cache the previous result: remote preflight reads inside the timed
        # capture path add a core-dependent ADB delay before F5.
        if not hasattr(self, 'last_saved_content'):
            self.last_saved_content = {}
        before = self.last_saved_content.get(slot)
        self.press(0x74, delay=.55)
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            files = self.adb.files(directory, f'*.mc{slot}')
            if len(files) == 1:
                content = self.adb.read(files[0])
                if content != before:
                    try:
                        unpacked = gzip.decompress(content)
                        state = base.State(unpacked)
                    except (EOFError, gzip.BadGzipFile, zlib.error, RuntimeError, IndexError, base.struct.error):
                        time.sleep(.1)
                        continue
                    local = self.home / 'mcs' / Path(files[0]).name
                    local.parent.mkdir(exist_ok=True)
                    local.write_bytes(content)
                    self.last_saved_content[slot] = content
                    return state
            time.sleep(.1)
        raise RuntimeError('Android: missing, ambiguous, or unchanged save file')

    def start_movie(self):
        directory = self.remote_home + '/mcm'
        require(not self.adb.files(directory, '*.mcm'), 'Android: previous movie still in slot')
        self.press(ord('M'), hold=.16, delay=.25)
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            files = self.adb.files(directory, '*.mcm')
            if len(files) == 1 and len(self.adb.read(files[0])) > 32:
                self.recording = True
                self.movie_path = files[0]
                return
            time.sleep(.1)
        raise RuntimeError('Android: initial recording was not written')

    def wait_movie_commands(self, expected, timeout=90):
        """Wait for server-accepted commands, not merely ADB key delivery.

        A live FileStream may end inside a state or input record. Inspect only
        complete records; finish_movie/check_recordings still validate the
        entire closed recording without this allowance.
        FileStream buffers 4096 bytes. GG writes only two bytes per frame,
        so a command may remain invisible for over 34 seconds at 60 fps.
        This deadline covers buffer visibility, not server round-trip time.
        """
        started = time.monotonic()
        observed = []
        while time.monotonic() - started < timeout:
            data = self.adb.read(self.movie_path)
            observed = live_movie_commands(data)
            require(observed == expected[:len(observed)],
                    f'Unexpected command sequence: {observed}, expected {expected}')
            if observed == expected:
                elapsed = time.monotonic() - started
                self.command_acknowledgements = getattr(self, 'command_acknowledgements', [])
                self.command_acknowledgements.append({
                    'time': timestamp(), 'commands': observed, 'wait_seconds': elapsed,
                    'movie_bytes': len(data)})
                (self.home / 'command-acknowledgements.json').write_text(
                    json.dumps(self.command_acknowledgements, indent=2), encoding='utf8')
                print(f'Server commands {observed} observed in Android movie after {elapsed:.3f}s.', flush=True)
                return
            time.sleep(.25)
        raise RuntimeError(f'Server commands not recorded within {timeout}s: {observed}, expected {expected}')

    def finish_movie(self, attempt):
        self.press(ord('M'), hold=.16, delay=.4)
        target = self.home / f'connection-{attempt + 1}.mcm'
        deadline = time.monotonic() + 10
        last = None
        while time.monotonic() < deadline:
            data = self.adb.read(self.movie_path)
            if data == last:
                try:
                    target.write_bytes(data)
                    parsed = base.read_movie(target)
                except (RuntimeError, ValueError, IndexError, base.struct.error):
                    pass
                else:
                    self.adb.app('mv', self.movie_path,
                                 self.remote_home + '/' + target.name)
                    self.recording = False
                    return parsed
            last = data
            time.sleep(.15)
        raise RuntimeError('Android: movie did not finish')

    def collect(self):
        raw = self.adb.app('tar', '-cf', '-', '-C', self.remote_home, '.', check=False)
        if raw:
            try:
                with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
                    archive.extractall(self.home, filter='data')
            except tarfile.TarError:
                (self.home / 'collection.tar.partial').write_bytes(raw)
        logcat = self.adb.run('logcat', '-d', '-v', 'threadtime', check=False)
        (self.home / 'logcat.txt').write_bytes(logcat)
        crashes = self.adb.run('logcat', '-b', 'crash', '-d', '-v', 'threadtime', check=False)
        (self.home / 'crash.txt').write_bytes(crashes)
        self.fatal_errors = re.findall(rb'(?:Fatal signal|FATAL EXCEPTION|Abort message:)[^\n]*',
                                      crashes)

    def stop(self):
        if hasattr(self, 'performance'):
            self.performance.stop()
        try:
            if self.recording:
                self.press(ord('M'), delay=.5)
                self.recording = False
            self.send('quit')
            time.sleep(.6)
        except (RuntimeError, OSError, subprocess.TimeoutExpired):
            pass
        self.adb.shell('am', 'force-stop', self.args.package)
        self.collect()

    def __exit__(self, exc_type, *unused):
        self.stop()
        if exc_type is None:
            log = self.logs()
            require(not self.fatal_errors, f'Android crashed: {self.fatal_errors!r}')
            drivers = set(re.findall(r'^\s*Driver: (.+)$', log, re.M))
            require('Starting Mednafen 1.32.1' in log and drivers == {'Vulkan'} and
                    f'Using module: {self.module}(' in log and 'Vulkan swapchain:' in log,
                    f'Android Vulkan startup not confirmed: {log[-1000:]}')
            print(next((line.strip() for line in log.splitlines()
                        if 'Using Vulkan device ' in line), 'Android Vulkan'), flush=True)


def game_files(game):
    result = {game}
    if game.suffix.lower() == '.cue':
        text = game.read_text('utf8', errors='replace')
        for name in re.findall(r'^\s*FILE\s+(?:"([^"]+)"|(\S+))', text, re.M | re.I):
            result.add((game.parent / (name[0] or name[1])).resolve(strict=True))
    elif game.suffix.lower() == '.m3u':
        for line in game.read_text('utf8-sig').splitlines():
            if line.strip() and not line.startswith('#'):
                result |= game_files((game.parent / line.strip()).resolve(strict=True))
    return result


def prepare_assets(args):
    adb = args.android_adb
    # run-as keeps assets inside the app sandbox without storage permissions,
    # adb root, or Android/data shell access that changes between Android APIs.
    remote = f'/data/user/0/{args.package}/files/netplay-assets'
    android_roms = remote + '/' + args.module
    entries = []
    adb.app('mkdir', '-p', android_roms, remote + '/firmware')
    for path in sorted(game_files(args.game)):
        relative = path.relative_to(args.game.parent).as_posix()
        parent = str(Path(relative).parent).replace('\\', '/')
        if parent != '.':
            adb.app('mkdir', '-p', android_roms + '/' + parent)
        entries.append(adb.push_app(path, android_roms + '/' + relative, not args.skip_push))
    for path in args.firmware.rglob('*'):
        if not path.is_file():
            continue
        relative = path.relative_to(args.firmware).as_posix()
        parent = str(Path(relative).parent).replace('\\', '/')
        if parent != '.':
            adb.app('mkdir', '-p', remote + '/firmware/' + parent)
        entries.append(adb.push_app(path, remote + '/firmware/' + relative, not args.skip_push))
    args.android_game = android_roms + '/' + args.game.name
    args.android_firmware = remote + '/firmware'
    (args.output/'assets.json').write_text(json.dumps(entries, indent=2), encoding='utf8')


def compare_running(pool, gl, vk, phase):
    # ADB broadcast latency differs from PostMessage. Capture independent F5
    # states over a wider offset range; never normalize away emulated state.
    offsets = [0, .016, -.016, .008, -.008, .033, -.033, .05, -.05,
               .075, -.075, .1, -.1, .125, -.125, 0, .004, -.004,
               .012, -.012, .024, -.024, .041, -.041, .062, -.062]
    offsets = [-.15, -.2, -.25, -.3, -.35, -.4, -.5, -.175, -.225,
               -.275, -.325, -.375, -.425, -.45, -.475] + offsets
    # Dense coverage of the ADB delivery interval for cores without an
    # absolute state clock. The strict state comparison still decides success.
    offsets = [-.10, -.08, -.12, -.06, -.14] + offsets
    offsets += [-.04 - .003 * ((i * 37) % 80) for i in range(80)]
    captures = {'opengl': [], 'vulkan': []}
    adaptive_attempts = 0
    previous_n64_capture_gap = None
    n64_capture_drift = None
    for attempt, lag in enumerate(offsets):
        slot = 1 + attempt % 9
        list(pool.map(lambda c: c.press(ord(str(slot))), [gl, vk]))
        def snapshot(client, delay):
            if delay > 0:
                time.sleep(delay)
            return client.save(slot)
        a, b = pool.map(snapshot, [gl, vk], [-lag, lag])
        for client in (gl, vk):
            directory = client.home / 'independent-captures' / phase
            directory.mkdir(parents=True, exist_ok=True)
            saved = list((client.home / 'mcs').glob(f'*.mc{slot}'))
            require(len(saved) == 1, 'Ambiguous independent snapshot evidence')
            (directory / f'{attempt:03d}-slot{slot}.mc').write_bytes(saved[0].read_bytes())
        # Serialized clock fields help aim the next independent F5 pair
        # at the same emulated frame; still require the full same_game check.
        if gl.module in ('nes', 'gb', 'pce', 'snes_faust', 'md', 'sms', 'gg', 'psx', 'n64') and adaptive_attempts < (120 if gl.module == 'n64' else 48):
            def clock_fields(client):
                path = next((client.home / 'mcs').glob(f'*.mc{slot}'))
                data = gzip.decompress(path.read_bytes())
                pos = 32 + 3 * base.u32(data, 24) * base.u32(data, 28)
                fields = {}
                while pos < (base.u32(data, 20) & 0x7fffffff):
                    name = data[pos:pos+32].split(b'\0')[0]
                    end = pos + 36 + base.u32(data, pos + 32)
                    pos += 36
                    while pos < end:
                        length = data[pos]
                        key = data[pos+1:pos+1+length]
                        pos += 1 + length
                        length = base.u32(data, pos)
                        pos += 4
                        fields[name, key] = int.from_bytes(data[pos:pos+length], 'little') if length <= 8 else None
                        pos += length
                return fields
            x, y = clock_fields(gl), clock_fields(vk)
            if gl.module == 'nes':
                delta = (x[b'CPUC', b'timestampbase'] - y[b'CPUC', b'timestampbase']) / 1789772.727273
            elif gl.module == 'n64':
                # Only steer independent F5 timing. The frame-cycle fraction
                # is serialized; full unmodified state equality still passes
                # or fails the test. Search nearby frame gaps, not state bytes.
                rate_bits = x[b'N64', b'frame_rate']
                rate = base.struct.unpack('<d', rate_bits.to_bytes(8, 'little'))[0]
                delta = None
                if rate_bits == y[b'N64', b'frame_rate'] and 20 <= rate <= 120:
                    increment = int(93750000 * 4294967296.0 / rate + .5) & 0xffffffff
                    difference = (x[b'N64', b'cycles_remainder'] - y[b'N64', b'cycles_remainder']) & 0xffffffff
                    error, frames = min((abs((difference - n * increment + 2**31) % 2**32 - 2**31), n)
                                        for n in range(-1800, 1801))
                    if error == 0:
                        delta = frames / rate
            elif gl.module == 'pce':
                delta = (x[b'MAIN', b'PCE_TimestampBase'] - y[b'MAIN', b'PCE_TimestampBase']) / 21477272.727273
            elif gl.module in ('md', 'sms', 'gg'):
                delta = (x[b'Z80', b'z80_tstates'] - y[b'Z80', b'z80_tstates']) / 3579545.454545
            elif gl.module == 'snes_faust':
                # NTSC non-interlaced PPU and APU phases identify nearby
                # frame offsets modulo the APU accumulator. Only timing uses it.
                difference = ((x[b'APU', b'run_count_mod'] - y[b'APU', b'run_count_mod']) *
                              pow(3129, -1, 65536) + x[b'PPU', b'LineCounter'] -
                              y[b'PPU', b'LineCounter']) % 65536
                error, frames = min((abs((difference - n * 357368 + 32768) % 65536 - 32768), n)
                                    for n in range(-100, 101))
                delta = frames * 357368 / 21477272.727273 if error < 3 else 0
            elif gl.module == 'psx':
                # Match nearby frame counts against independent SPU and GPU
                # phases. Use only non-interlaced modes with consistent clocks.
                # This chooses F5 timing; full same_game still decides a pass.
                delta = None
                mode = x[b'GPU', b'DisplayMode']
                if mode == y[b'GPU', b'DisplayMode'] and not mode & 0x20:
                    period = 393216  # 512 SPU samples, 768 CPU ticks each.
                    difference = ((x[b'SPU', b'CWA'] - y[b'SPU', b'CWA']) * 768 -
                                  x[b'SPU', b'clock_divider'] + y[b'SPU', b'clock_divider']) % period
                    pal = bool(mode & 8)
                    ratio = 102948 if pal else 103896
                    line_ticks = 3405 if pal else 3412.5
                    frame_ticks = line_ticks * (314 if pal else 263)
                    phase_ticks = ((x[b'GPU', b'scanline'] - y[b'GPU', b'scanline']) * line_ticks -
                                   x[b'GPU', b'LineClockCounter'] + y[b'GPU', b'LineClockCounter'] +
                                   (x[b'GPU', b'GPUClockCounter'] - y[b'GPU', b'GPUClockCounter']) / 65536)
                    error, frames = min((abs(((n * frame_ticks + phase_ticks) * 65536 / ratio -
                                               difference + period / 2) % period - period / 2), n)
                                        for n in range(-100, 101))
                    if error < 2:
                        delta = frames * frame_ticks / (53203425 if pal else 53693181.818)
            else:
                # GB divider wraps; use the nearest plausible frame difference
                # only to steer timing, never as an equality criterion.
                def divclock(fields):
                    return (fields[b'MAIN', b'register_DIV'] * 64 - fields[b'MAIN', b'gbDivTicks']) % 16384
                difference = (divclock(x) - divclock(y)) % 16384
                error, frames = min((abs((difference - n * 17556 + 8192) % 16384 - 8192), n)
                                    for n in range(-120, 121))
                delta = frames * 70224 / 4194304 if error < 9 else 0
            # Sub-frame jitter avoids repeatedly landing on opposite boundaries.
            if delta is not None:
                jitter = (0, .003, -.003, .006, -.006)[adaptive_attempts % 5]
                # Larger N64 states can stall one participant for over a second
                # during F5 compression/readback. Keep timing compensation out
                # of the state equality rules, but allow the snapshot to catch up.
                limit = 8.0 if gl.module == 'n64' else 1.0
                drift = 0.0
                if gl.module == 'n64':
                    # F5/readback stalls one peer more than the other. Predict
                    # that measured per-capture drift; correcting only the
                    # last frame gap leaves the next pair perpetually late.
                    gap = lag + delta
                    if previous_n64_capture_gap is not None:
                        measured = max(-1.0, min(1.0, gap - previous_n64_capture_gap))
                        n64_capture_drift = (measured if n64_capture_drift is None else
                                             .5 * n64_capture_drift + .5 * measured)
                        drift = n64_capture_drift
                    previous_n64_capture_gap = gap
                correction = max(-limit, min(limit, lag + delta + drift + jitter))
                print(f'{gl.module} capture clock delta {delta:+.4f}s; next offset {correction:+.4f}s', flush=True)
                offsets.insert(attempt + 1, correction)
                adaptive_attempts += 1
        captures['opengl'].append(a)
        captures['vulkan'].append(b)
        matching = [(i, j) for i, x in enumerate(captures['opengl'])
                    for j, y in enumerate(captures['vulkan']) if x.same_game(y, gl.module)]
        if matching:
            evidence = {'phase': phase, 'module': gl.module, 'attempt': attempt,
                        'matching_capture_indices': matching, 'offset_seconds': lag}
            (gl.home.parent / (phase + '-independent-match.json')).write_text(
                json.dumps(evidence, indent=2), encoding='utf8')
            list(pool.map(lambda c: c.press(ord('0')), [gl, vk]))
            print(f'Independent game states matched (slot {slot}, offset {lag:+.3f}s).', flush=True)
            return
    raise RuntimeError('No matching independently saved frame; possible timing or determinism mismatch')


def require_ime(vk):
    text = vk.adb.shell('dumpsys', 'input_method').decode('utf8', errors='replace')
    require(bool(re.search(r'(?:mInputShown|isInputViewShown|mIsInputViewShown)=true', text)),
            'Android keyboard is not confirmed visible')
    require('org.mednafen.vulkan' in text, 'IME is not associated with Mednafen')


def exercise_console(vk, root, attempt):
    # Coordinates are deliberately limited to the requested Retroid display 0.
    require(vk.args.display == 0, 'Console UI test requires upper display 0')
    def tap(x, y):
        vk.adb.shell('input', '-d', '0', 'tap', str(x), str(y))
        time.sleep(.6)
    tap(960, 800)  # Netplay console in the in-game menu.
    tap(800, 500)  # Focus the dialog's text field.
    require_ime(vk)
    image = vk.adb.run('exec-out', 'screencap', '-p')
    (root/f'connection-{attempt+1}-console-ime.png').write_bytes(image[image.index(b'\x89PNG'):])
    vk.press(ord('9'))
    def clock():
        vk.save(9)
        path = next((vk.home/'mcs').glob('*.mc9'))
        data = gzip.decompress(path.read_bytes())
        marker = b'\x0dtimestampbase'
        pos = data.index(marker) + len(marker)
        width = base.u32(data, pos)
        return int.from_bytes(data[pos+4:pos+4+width], 'little')
    before = clock()
    started = time.monotonic()
    time.sleep(8)
    after = clock()
    elapsed = time.monotonic() - started
    vk.press(ord('0'))
    require_ime(vk)
    emulated = (after-before)/1789772.727273
    require(emulated > 6, f'Emulation stalled while IME visible: {emulated:.3f}s')
    report = {'ime_visible_before_and_after': True, 'wall_seconds': elapsed,
              'emulated_seconds': emulated, 'display': 0, 'passed': True}
    (root/f'connection-{attempt+1}-console-progress.json').write_text(json.dumps(report, indent=2), encoding='utf8')
    print(f'Console + IME visible: {emulated:.2f}s emulated during {elapsed:.2f}s probe.', flush=True)


def run_order(args, gl_first):
    order = 'stock-first' if gl_first else 'android-first'
    root = args.output / order
    root.mkdir()
    result = {'order': order, 'started': timestamp(), 'connections': []}
    key = 'android-vulkan-' + secrets.token_hex(16)
    with ThreadPoolExecutor(2) as pool:
        with DesktopClient(args, root, key, 'opengl') as gl, AndroidClient(args, root, key, 'vulkan') as vk:
            a, b = (gl, vk) if gl_first else (vk, gl)
            def play():
                # ADB broadcast delivery can outlast the desktop hold. Start
                # the shared hold only after both clients received key-down.
                buttons = [(a, ord('D')), (b, ord('H'))]
                list(pool.map(lambda pair: pair[0].key(pair[1], True), buttons))
                time.sleep(.65)
                list(pool.map(lambda pair: pair[0].key(pair[1], False), buttons))
                time.sleep(.14)
            print(f'First: {a.driver}. Guest: {b.driver}.', flush=True)
            time.sleep(.8)
            a.command('/connect', 1.2)
            if a is gl:
                a.press(13, .2)
            for attempt in range(2):
                saves = []
                list(pool.map(lambda c: c.start_movie(), [gl, vk]))
                b.command('/connect', 3.5)
                if args.exercise_menu:
                    vk.adb.shell('input', '-d', str(args.display), 'keyevent', '4')
                    time.sleep(.5)
                    menu_log = vk.adb.shell('am', 'broadcast', '-a', args.package+'.COMMAND', '-p', args.package, '--es', 'command', 'overlay-status').decode('utf8', errors='replace')
                    require('result=1' in menu_log and 'open:1;SDL:RESUMED' in menu_log, 'Android overlay must be open while SDL remains resumed: '+menu_log)
                    (root / f'connection-{attempt+1}-overlay.log').write_text(menu_log, encoding='utf8')
                    if args.exercise_console:
                        exercise_console(vk, root, attempt)
                if not attempt:
                    play()
                    if args.module not in base.BUILTIN:
                        b.command('/swap 1 2')
                        play()
                        a.command('/swap 1 2')
                        play()
                    b.command('/dupe 1')
                    play()
                    b.command('/drop 1')
                    play()
                    b.command('/take 1')
                    play()
                    a.command('/take 1')
                    play()
                    saves.append(gl.save())
                    a.key(ord('D'), True)
                    try:
                        time.sleep(.35)
                        saves.append(vk.save())
                    finally:
                        a.key(ord('D'), False)
                    gl.press(0x76, delay=2.8)
                    a.press(ord('H'), .35)
                    vk.press(0x76, delay=2.8)
                    compare_running(pool, gl, vk, f'connection-{attempt+1}')
                    # Stock hotkeys need time to be sampled on slow Saturn
                    # frames. Key delivery and server execution are separate:
                    # wait for each accepted command before sending the next
                    # or stopping the recording. M itself is not ordered by
                    # the netplay command queue and can otherwise overtake it.
                    command_hold = 1.0 if args.module in ('ss', 'n64') else .12
                    gl.press(0x79, hold=command_hold, delay=1.2)
                    vk.wait_movie_commands([1])
                    vk.press(0x7a, hold=command_hold, delay=1.2)
                    vk.wait_movie_commands([1, 2])
                a.press(ord('D'), .5)
                if attempt:
                    compare_running(pool, gl, vk, f'connection-{attempt+1}')
                a.command('/ping')
                b.command('/ping')
                recorded = list(pool.map(lambda c: c.finish_movie(attempt), [gl, vk]))
                if args.exercise_menu:
                    status = vk.adb.shell('am', 'broadcast', '-a', args.package+'.COMMAND', '-p', args.package, '--es', 'command', 'overlay-status').decode('utf8', errors='replace')
                    require('result=1' in status and 'open:1;SDL:RESUMED' in status, 'Overlay was closed or paused during test: '+status)
                    (root / f'connection-{attempt+1}-overlay-final.log').write_text(status, encoding='utf8')
                    if args.exercise_console:
                        require_ime(vk)
                rows = base.check_recordings(*recorded, saves, args.module)
                audio = vk.adb.shell('dumpsys', 'media.audio_flinger')
                (root / f'connection-{attempt+1}-audio-flinger.txt').write_bytes(audio)
                print(f'{order} connection {attempt+1}: {rows} shared input records verified.', flush=True)
                result['connections'].append({'attempt': attempt + 1, 'shared_input_records': rows,
                                               'manual_save_load': bool(saves), 'android_menu_open': args.exercise_menu})
                (root / 'result.json').write_text(json.dumps(result, indent=2), encoding='utf8')
                if args.exercise_menu:
                    vk.adb.shell('input', '-d', str(args.display), 'keyevent', '4')
                    if args.exercise_console:
                        time.sleep(.4)
                        vk.adb.shell('input', '-d', str(args.display), 'keyevent', '4')
                b.command('/quit', .8)
                if a is gl:
                    a.press(13)
            a.command('/quit')
    for peer in ('opengl', 'android'):
        cfg_text = (root/peer/'mednafen.cfg').read_text(encoding='utf8')
        expected_volume = 100 if peer == 'android' else 0
        require(re.search(r'^sound 1$', cfg_text, re.M) and
                re.search(rf'^sound.volume {expected_volume}$', cfg_text, re.M),
                f'{peer}: sound enabled with volume {expected_volume} required')
        log_paths = [root/peer/'stdout.txt', root/peer/'stderr.txt', root/peer/'process.log']
        logs = '\n'.join(p.read_text(encoding='utf8', errors='replace') for p in log_paths if p.is_file())
        expected_audio_driver = 'SDL' if peer == 'android' else 'WASAPI(Shared mode)'
        require('Initializing sound...' in logs and f'Using "{expected_audio_driver}" audio driver' in logs,
                f'{peer}: {expected_audio_driver} sound initialization not confirmed')
        require('Error opening a sound device' not in logs, f'{peer}: sound device failed')
    result['audio'] = {'android_enabled': True, 'android_volume': 100, 'desktop_volume': 0}
    result['passed'] = True
    result['finished'] = timestamp()
    (root / 'result.json').write_text(json.dumps(result, indent=2), encoding='utf8')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exercise-menu', action='store_true', help='Keep Android menu open throughout each connected test, including state/movie verification')
    parser.add_argument('--exercise-console', action='store_true', help='Retroid upper display: open netplay text dialog and IME; require emulation progress and keep IME open during interoperability checks')
    parser.add_argument('--shader', help='Android-only Slang preset path; original Windows client remains unchanged')
    parser.add_argument('--stock', type=Path, default=ROOT/'tools/official64/mednafen.exe')
    parser.add_argument('--adb', type=Path, default=ROOT/'tools/android-sdk/platform-tools/adb.exe')
    parser.add_argument('--serial', default='emulator-5558')
    parser.add_argument('--display', type=int, default=0, help='Android display for the game activity')
    parser.add_argument('--package', default='org.mednafen.vulkan')
    parser.add_argument('--apk', type=Path, help='Optional APK to install before the test')
    parser.add_argument('--firmware', type=Path, default=ROOT/'firmware')
    parser.add_argument('--game', required=True, type=Path)
    parser.add_argument('--module', required=True, choices=sorted(base.BUTTONS))
    parser.add_argument('--server', default='gs.emu-land.net')
    parser.add_argument('--port', type=int, default=4046)
    parser.add_argument('--order', choices=['both','stock-first','android-first'], default='both')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--skip-push', action='store_true', help='Reuse game and firmware already pushed by this runner')
    args = parser.parse_args()
    if args.exercise_console:
        require(args.module == 'nes', 'Console clock probe currently supports NES only')
        args.exercise_menu = True
    require(os.name == 'nt', 'The untouched desktop client requires Windows')
    for name in ('stock', 'adb', 'game', 'firmware'):
        setattr(args, name, getattr(args, name).resolve(strict=True))
    require(args.firmware.is_dir(), 'Firmware must be a directory')
    require(0 < args.port < 65536 and re.fullmatch(r'[A-Za-z0-9.:-]+', args.server), 'Invalid server address')
    original = base.sha256(args.stock.read_bytes()).hexdigest()
    require(original in base.STOCK, 'Expected untouched official Mednafen 1.32.1 executable')
    for name, expected in base.STOCK_DLLS[base.STOCK[original]].items():
        require(base.sha256((args.stock.parent/name).read_bytes()).hexdigest() == expected,
                f'Expected untouched official dependency: {name}')
    require(base.STOCK[original] == 'win64', 'Use the official win64 reference for this Android test')
    args.output = (args.output or ROOT/'artifacts/netplay'/
                   (datetime.now().strftime('%Y%m%d-%H%M%S') + '-' + args.module)).resolve()
    args.output.mkdir(parents=True, exist_ok=False)
    args.vulkan = args.stock  # DesktopClient selects stock when driver is OpenGL.
    args.android_adb = Adb(args)
    metadata = {'started': timestamp(), 'server': args.server, 'port': args.port,
                'module': args.module, 'game': str(args.game), 'serial': args.serial, 'display': args.display,
                'game_sha256': base.sha256(args.game.read_bytes()).hexdigest(),
                'reference_sha256': original, 'orders': [], 'passed': False,
                'sound_enabled': True, 'sound_volume': 100, 'desktop_sound_volume': 0,
                'exercise_menu': args.exercise_menu, 'android_slang_preset': args.shader}
    metadata['exercise_console_and_ime'] = args.exercise_console
    try:
        require(args.android_adb.shell('getprop', 'sys.boot_completed').strip() == b'1', 'Android has not booted')
        if args.apk:
            args.apk = args.apk.resolve(strict=True)
            metadata['apk_sha256'] = base.sha256(args.apk.read_bytes()).hexdigest()
            args.android_adb.run('install', '-r', str(args.apk), timeout=180)
        require(args.android_adb.app('id', check=False).startswith(b'uid='), 'Package missing or run-as unavailable')
        properties = args.android_adb.shell('getprop')
        (args.output/'android-properties.txt').write_bytes(properties)
        for field, prop in [('abi', 'ro.product.cpu.abi'), ('model', 'ro.product.model'),
                            ('android_api', 'ro.build.version.sdk')]:
            metadata[field] = args.android_adb.shell('getprop', prop).decode().strip()
        package_paths = args.android_adb.shell('pm', 'path', args.package).decode().splitlines()
        require(len(package_paths) == 1 and package_paths[0].startswith('package:'),
                'Expected one installed base APK')
        installed = args.android_adb.shell('sha256sum', package_paths[0][8:]).decode().split()[0]
        metadata['installed_apk_sha256'] = installed
        if args.apk:
            require(installed == metadata['apk_sha256'], 'Installed APK differs from selected artifact')
        prepare_assets(args)
        for first in (True, False):
            if args.order != 'both' and args.order != ('stock-first' if first else 'android-first'):
                continue
            metadata['orders'].append(run_order(args, first))
        require(original == base.sha256(args.stock.read_bytes()).hexdigest(), 'Reference executable changed')
        metadata['passed'] = True
        print('Android Vulkan / original 1.32.1 netplay state and input checks passed.', flush=True)
    except BaseException as error:
        metadata['error'] = str(error)
        metadata['traceback'] = traceback.format_exc()
        raise
    finally:
        metadata['finished'] = timestamp()
        (args.output/'result.json').write_text(json.dumps(metadata, indent=2), encoding='utf8')
        (args.output/'adb-commands.json').write_text(json.dumps(args.android_adb.commands, indent=2), encoding='utf8')


if __name__ == '__main__':
    try:
        main()
    except Exception as exc:
        sys.exit(f'Android netplay test failed: {exc}')
