#!/usr/bin/env python3
"""Run the provided games on Android and retain Vulkan/core/save diagnostics.

Uses only user-provided ROM and firmware files. Each test receives all Mednafen
arguments before native startup through its private arguments.json. No video
driver option is supplied, so a passing test also checks the Android default.
Run this script exclusively against its Android device, never during netplay.
"""
import argparse
import datetime
import gzip
import hashlib
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys
import time
import traceback
import zlib


PROJECT = Path(__file__).resolve().parents[1]
CASES = {
    'nes': ('nes', 'Mega Man (USA).nes'),
    'snes': ('snes', 'Castlevania - Dracula X (USA).sfc'),
    'snes_faust': ('snes_faust', 'Castlevania - Dracula X (USA).sfc'),
    'gb': ('gb', 'Black Bass - Lure Fishing (USA, Europe).gbc'),
    'gba': ('gba', 'Sonic Advance (USA) (En,Ja).gba'),
    'md': ('md', 'Side Pocket (USA).md'),
    'sms': ('sms', 'Sonic The Hedgehog (USA, Europe, Brazil) (En).sms'),
    'gg': ('gg', 'Mappy (Japan).gg'),
    'pce': ('pce', "Bomberman '93 (USA).pce"),
    'pce_fast': ('pce_fast', "Bomberman '93 (USA).pce"),
    'pce_cd': ('pce', 'Akumajou Dracula X - Chi no Rondo (Japan) (FABT, FACT).cue'),
    'pce_fast_cd': ('pce_fast', 'Akumajou Dracula X - Chi no Rondo (Japan) (FABT, FACT).cue'),
    'psx': ('psx', "Disney's Donald Duck - Goin' Quackers (USA).cue"),
    'ss': ('ss', 'Bulk Slash (English v1.001).cue'),
}


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def digest(path):
    with path.open('rb') as source:
        return hashlib.file_digest(source, 'sha256').hexdigest()


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


class Device:
    def __init__(self, options):
        self.options = options
        self.prefix = [str(options.adb)] + (['-s', options.serial] if options.serial else [])
        self.commands = []

    def adb(self, *args, data=None, stream=None, check=True, timeout=120):
        self.commands.append({'time': datetime.datetime.now().isoformat(), 'args': list(args)})
        result = subprocess.run(self.prefix+list(args), input=data, stdin=stream,
                                capture_output=True, timeout=timeout)
        if check and result.returncode:
            raise RuntimeError(f'adb {args}: {result.stdout.decode(errors="replace")} '
                               f'{result.stderr.decode(errors="replace")}')
        return result

    def shell(self, *args, **kwargs):
        return self.adb('shell', '-T', shlex.join(str(arg) for arg in args), **kwargs)

    def private(self, *args, **kwargs):
        return self.shell('run-as', self.options.package, *args, **kwargs)

    def write(self, target, data=None, stream=None):
        command = shlex.join(['run-as', self.options.package, 'sh', '-c',
                              'cat > '+shlex.quote(target)])
        self.adb('shell', '-T', command, data=data, stream=stream)

    def read(self, target, check=True):
        command = shlex.join(['run-as', self.options.package, 'cat', target])
        return self.adb('exec-out', command, check=check).stdout

    def send(self, command, check=True):
        result = self.shell('am', 'broadcast', '-a', self.options.package+'.COMMAND',
                            '-p', self.options.package, '--es', 'command', command,
                            check=check)
        if check:
            require(re.search(rb'Broadcast completed: result=1(?:\D|$)', result.stdout),
                    'Android rejected test command: '+result.stdout.decode(errors='replace'))
        return result

    def press(self, scancode, hold=.25):
        self.send(f'key {scancode} 1')
        time.sleep(hold)
        self.send(f'key {scancode} 0')

    def pid(self):
        return self.shell('pidof', self.options.package, check=False).stdout.strip().decode()


def fixtures(device, options, selected, output):
    """Copy exact supplied bytes to app-private storage, reusing matching files."""
    remote = options.remote_fixtures
    device.private('mkdir', '-p', remote+'/roms', remote+'/firmware')
    sources = {path.resolve() for path in options.firmware.iterdir() if path.is_file()}
    for case in selected:
        source = (options.roms/CASES[case][1]).resolve(strict=True)
        sources.add(source)
        if source.suffix.lower() == '.cue':
            for name in re.findall(r'^\s*FILE\s+"([^"]+)"', source.read_text(), re.M | re.I):
                track = (source.parent/name).resolve(strict=True)
                require(track.parent == options.roms, 'CUE track escapes the provided ROM directory')
                sources.add(track)
    entries = []
    for source in sorted(sources):
        folder = 'firmware' if source.parent == options.firmware else 'roms'
        target = remote+'/'+folder+'/'+source.name
        expected = digest(source)
        entry = {'source': str(source), 'target': target, 'size': source.stat().st_size,
                 'sha256': expected, 'copied': False}
        if not options.skip_push:
            actual = device.private('sha256sum', target, check=False).stdout.decode().split()
            if not actual or actual[0] != expected:
                print('Copying:', source.name, flush=True)
                staging = '/data/local/tmp/mednafen-smoke-transfer'
                device.adb('push', str(source), staging)
                device.private('cp', staging, target)
                device.shell('rm', '-f', staging)
                actual = device.private('sha256sum', target).stdout.decode().split()
                require(actual and actual[0] == expected,
                        f'Fixture transfer mismatch: {source.name}: {actual}, expected {expected}')
                entry['copied'] = True
        else:
            actual = device.private('sha256sum', target, check=False).stdout.decode().split()
            require(actual and actual[0] == expected, 'Fixture SHA256 mismatch: '+target)
        entries.append(entry)
    write_json(output/'fixtures.json', entries)


def logs(device, remote, output):
    combined = []
    for name in ('stdout.txt', 'stderr.txt'):
        data = device.read(remote+'/'+name, check=False)
        (output/name).write_bytes(data)
        combined.append(data.decode('utf-8', errors='replace'))
    return '\n'.join(combined)


def run_case(device, options, case, output, stamp):
    output.mkdir()
    module, game = CASES[case]
    remote = f'/data/user/0/{options.package}/files/smoke-{stamp}-{case}'
    argv = ['-force_module', module,
            '-filesys.path_firmware', options.remote_fixtures+'/firmware',
            options.remote_fixtures+'/roms/'+game]
    result = {'case': case, 'module': module, 'game': game, 'args': argv,
              'home': remote, 'passed': False, 'started': datetime.datetime.now().isoformat()}
    started = False
    first_command = len(device.commands)
    print('Launching:', json.dumps(argv, ensure_ascii=False), flush=True)
    try:
        device.shell('am', 'force-stop', options.package)
        device.private('mkdir', '-p', remote)
        device.write(remote+'/arguments.json', json.dumps(argv).encode())
        # A clean config deliberately omits video.driver and video.force_vulkan.
        shader = (f'{module}.vulkan.shader {options.shader}\n' if options.shader else '')
        device.write(remote+'/mednafen.cfg', ('input.ckdelay 0\nsound.volume 100\n'+shader).encode())
        device.adb('logcat', '-b', 'all', '-c')
        launch = device.shell('am', 'start', '-W', '--display', str(options.display), '-n', options.package+'/'+options.activity,
                              '--es', 'home', remote)
        (output/'am-start.txt').write_bytes(launch.stdout+launch.stderr)
        started = True
        deadline = time.monotonic()+options.start_timeout
        while time.monotonic() < deadline:
            text = logs(device, remote, output)
            if ('Vulkan swapchain:' in text and
                    re.search(r'Using module:\s*'+re.escape(module)+r'\s*\(', text) and
                    (not options.shader or 'Vulkan Slang frame:' in text)):
                break
            if any(error in text for error in ('Vulkan initialization failed',
                                               'Could not initialize', 'Unrecognized argument')):
                raise RuntimeError('Startup error: '+text[-3000:])
            if not device.pid():
                raise RuntimeError('Android process exited during startup: '+text[-3000:])
            time.sleep(.5)
        else:
            raise RuntimeError('Core/Vulkan initialization timed out: '+text[-3000:])
        result['pid'] = device.pid()
        deadline = time.monotonic()+options.seconds
        while time.monotonic() < deadline:
            require(device.pid(), 'Android process exited during the run')
            time.sleep(.5)
        activity = device.shell('dumpsys', 'activity', 'activities').stdout
        (output/'activity-displays.txt').write_bytes(activity)
        capture_args = ['exec-out', 'screencap', '-p']
        if options.capture_display is not None:
            capture_args += ['-d', str(options.capture_display)]
        screenshot = device.adb(*capture_args).stdout
        require(screenshot.startswith(b'\x89PNG\r\n\x1a\n'), 'Android screenshot is not PNG')
        (output/'screen.png').write_bytes(screenshot)
        device.press(62)  # SDL_SCANCODE_F5, normal Mednafen state-save path.
        deadline = time.monotonic()+options.save_timeout
        state = None
        while time.monotonic() < deadline:
            listing = device.private('find', remote+'/mcs', '-type', 'f', '-name', '*.mc0',
                                     check=False).stdout.decode().splitlines()
            if listing:
                try:
                    data = device.read(listing[0])
                    unpacked = gzip.decompress(data)
                    require(len(unpacked) > 32, 'State is too short')
                    require(unpacked.startswith((b'MDFNSVST', b'MEDNAFENSVESTATE')),
                            'Unexpected Mednafen state header')
                    (output/'slot0.mc0').write_bytes(data)
                    state = {'compressed_bytes': len(data), 'raw_bytes': len(unpacked),
                             'sha256': hashlib.sha256(data).hexdigest()}
                    break
                except (EOFError, gzip.BadGzipFile, zlib.error):
                    pass
            time.sleep(.3)
        require(state, 'F5 did not produce a complete save state')
        result['save_state'] = state
        require(device.pid(), 'Android process exited after saving')
        device.send('quit')
        deadline = time.monotonic()+15
        native_finished = False
        while time.monotonic() < deadline:
            sdl_log = device.adb('logcat', '-d', check=False).stdout
            native_output = device.read(remote+'/stdout.txt', check=False)
            native_finished = (b'Finished main function' in sdl_log or
                               b'Android native main finished: 0\n' in native_output)
            if native_finished:
                break
            time.sleep(.25)
        require(native_finished, 'SDL native main did not finish after SDL_QUIT')
        result['native_main_finished'] = native_finished
        started = False
        text = logs(device, remote, output)
        drivers = set(re.findall(r'^\s*Driver:\s*(.+?)\s*$', text, re.M))
        require(drivers == {'Vulkan'}, 'Expected only default Vulkan driver, got '+repr(drivers))
        require('Vulkan swapchain:' in text, 'Vulkan swapchain was not created')
        if options.shader:
            require('Vulkan Slang preset loaded: '+options.shader in text and 'Vulkan Slang frame:' in text, 'Slang preset was not rendered')
            result['slang_preset'] = options.shader
        result['passed'] = True
        print('PASS:', case, flush=True)
    except Exception as error:
        result['error'] = str(error)
        result['traceback'] = traceback.format_exc()
        print('FAIL:', case, str(error), flush=True)
    finally:
        if started:
            device.send('quit', check=False)
            time.sleep(.5)
        text = logs(device, remote, output)
        logcat = device.adb('logcat', '-d', '-v', 'threadtime', check=False).stdout
        (output/'logcat.txt').write_bytes(logcat)
        crashes = device.adb('logcat', '-b', 'crash', '-d', '-v', 'threadtime', check=False).stdout
        (output/'crash.txt').write_bytes(crashes)
        fatal = re.findall(r'(?:Fatal signal|FATAL EXCEPTION|Abort message:)[^\n]*',
                           (text+'\n'+crashes.decode(errors='replace')))
        if fatal:
            result['passed'] = False
            result['fatal_errors'] = fatal
        result['finished'] = datetime.datetime.now().isoformat()
        write_json(output/'launch.json', {'home': remote, 'args': argv})
        write_json(output/'commands.json', device.commands[first_command:])
        write_json(output/'result.json', result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--adb', type=Path, default=PROJECT/'tools/android-sdk/platform-tools/adb.exe')
    parser.add_argument('--serial', default='emulator-5558')
    parser.add_argument('--display', type=int, default=0, help='Android display for the game activity')
    parser.add_argument('--capture-display', help='Physical SurfaceFlinger ID of the same display for screenshots')
    parser.add_argument('--package', default='org.mednafen.vulkan')
    parser.add_argument('--activity', default='.MednafenActivity')
    parser.add_argument('--roms', type=Path, default=PROJECT/'roms')
    parser.add_argument('--firmware', type=Path, default=PROJECT/'firmware')
    parser.add_argument('--remote-fixtures')
    parser.add_argument('--cases', nargs='+', choices=list(CASES), default=list(CASES))
    parser.add_argument('--seconds', type=float, default=8)
    parser.add_argument('--shader', help='Android path to startup-only Slang preset')
    parser.add_argument('--start-timeout', type=float, default=90)
    parser.add_argument('--save-timeout', type=float, default=20)
    parser.add_argument('--skip-push', action='store_true')
    parser.add_argument('--fixtures-only', action='store_true')
    parser.add_argument('--list', action='store_true', help='Show planned cases without touching a device')
    parser.add_argument('--output', type=Path)
    options = parser.parse_args()
    if options.list:
        print(json.dumps({case: {'module': CASES[case][0], 'game': CASES[case][1]}
                          for case in options.cases}, ensure_ascii=False, indent=2))
        return
    options.adb = options.adb.resolve(strict=True)
    options.roms = options.roms.resolve(strict=True)
    options.firmware = options.firmware.resolve(strict=True)
    if options.remote_fixtures is None:
        options.remote_fixtures = f'/data/user/0/{options.package}/files/fixtures'
    stamp = datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
    output = (options.output or PROJECT/'artifacts/smoke'/stamp).resolve()
    output.mkdir(parents=True, exist_ok=False)
    write_json(output/'options.json', {key: str(value) if isinstance(value, Path) else value
                                       for key, value in vars(options).items()})
    device = Device(options)
    report = {'started': datetime.datetime.now().isoformat(), 'serial': options.serial,
              'tests': [], 'passed': False, 'fixtures_only': options.fixtures_only}
    print('Artifacts:', output, flush=True)
    try:
        require(device.shell('getprop', 'sys.boot_completed').stdout.strip() == b'1',
                'Android has not completed booting')
        device.private('pwd')  # Fail early if this is not the installed debug APK.
        properties = device.shell('getprop').stdout
        (output/'android-properties.txt').write_bytes(properties)
        for field, prop in [('abi', 'ro.product.cpu.abi'), ('model', 'ro.product.model'),
                            ('android_api', 'ro.build.version.sdk')]:
            report[field] = device.shell('getprop', prop).stdout.decode().strip()
        report['display'] = options.display
        installed = device.shell('pm', 'path', options.package).stdout.decode().strip().removeprefix('package:')
        report['installed_apk_sha256'] = device.shell('sha256sum', installed).stdout.decode().split()[0]
        fixtures(device, options, options.cases, output)
        if not options.fixtures_only:
            for case in options.cases:
                report['tests'].append(run_case(device, options, case, output/case, stamp))
        report['passed'] = all(test['passed'] for test in report['tests'])
    except Exception as error:
        report['error'] = str(error)
        report['traceback'] = traceback.format_exc()
    finally:
        report['finished'] = datetime.datetime.now().isoformat()
        write_json(output/'result.json', report)
    print('Result:', output/'result.json', flush=True)
    if not report['passed']:
        sys.exit(1)


if __name__ == '__main__':
    main()
