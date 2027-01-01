#!/usr/bin/env python3
"""Windows integration test: official 1.32.1 OpenGL against this Vulkan build.

Use a trusted server. Both clients are real emulator processes. Only the two
test windows receive key events, and each process uses a temporary home.
Requires Python 3.10+ on Windows. See BUILD-RU.txt. GPL-2.0-or-later.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as ct
from ctypes import wintypes as wt
import gzip
from hashlib import sha256
import os
from pathlib import Path
import re
import secrets
import struct
import subprocess
import sys
import tempfile
import time


STOCK = {
    '4ac5560a1f0f23de7e86cb8d3550ad06ec327242f7622852da09cafbf3a15bdf': 'win64',
    'a8bcd5719a50f65b6864ac8fd9d7346e3773fe91acd069f1f5613058ea3e1293': 'win32',
}
STOCK_DLLS = {
    'win64': {
        'SDL2.dll': '4e9a38bba91a80d4dfa7219cc7e96dfdf6a5f660e16c8fc3b6ad4128e3202e18',
        'libcharset-1.dll': '692e940662f3794c62c535bbfb45dd09647ee1895588a60d59a742fdc187f575',
        'libgcc_s_seh-1.dll': '09b3faae275cd635066c93c96c753022f15a6a20177ec94ca2d7f01099bf65d7',
        'libiconv-2.dll': '366cab2108c42249148ff9513b8e529abf24970149e883e34e916242f1300eee',
    },
    'win32': {
        'SDL2.dll': 'eb9ebb5e85ea43c6e341fdd90b0404e04433842dd679cc28d4e0cdf64ecc3b4a',
        'libcharset-1.dll': '483ada0b2be9848a6516c3cacf4a99a4f9660a73be6e8a0a8c2cf1ab96335b26',
        'libgcc_s_dw2-1.dll': '4e3a1d20b283f0bf841a1de0cfe33561663316108e07b3f09ed6db87a13ef46c',
        'libiconv-2.dll': '0f2a006ef2e24b390f5a0dc9623abd52a093081b56188490d1577e2e2d081d43',
    },
}
BUILTIN = {'gg', 'gb', 'gba', 'lynx', 'wswan', 'ngp', 'vb'}
# Bits for the two digital inputs bound to D and H below. Other buttons,
# switches and auxiliary devices (e.g. GB tilt) are compared separately as
# part of each complete input record.
BUTTONS = {
    'nes': (0x80, 1), 'gb': (0x10, 1), 'gba': (0x10, 1), 'md': (8, 0x40),
    'sms': (8, 0x10), 'gg': (8, 0x10), 'snes_faust': (0x80, 0x100),
    'pce': (0x20, 1), 'pce_fast': (0x20, 1), 'psx': (0x20, 0x4000),
    'ss': (0x80, 0x400), 'vb': (0x40, 1), 'ngp': (8, 0x10), 'lynx': (0x20, 1),
    'wswan': (2, 0x200), 'pcfx': (0x200, 1), 'apple2': (8, 1),
}


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def u32(data, offset):
    return struct.unpack_from('<I', data, offset)[0]


def explicit_card_digest(view, start, end, flag, card):
    # Reconstruct the one permitted change between a compact *source file*
    # and Vulkan's F7. Include every register and all 2 MiB of zero RAM in
    # the expected digest. Never normalize a pair of server broadcasts.
    section, stop = card
    require(start <= flag < section < stop <= end, 'Invalid Arcade Card section order')
    size = 0x200000
    field = b'\x05ACRAM' + struct.pack('<I', size)
    digest = sha256(view[start:flag])
    digest.update(b'\x01')
    digest.update(view[flag+1:section+32])
    digest.update(struct.pack('<I', stop-section-36 + len(field) + size))
    digest.update(view[section+36:stop])
    digest.update(field)
    digest.update(bytes(size))
    digest.update(view[stop:end])
    return digest.digest()


class State:
    """A normal (portable) MDFN state and the input records following it."""

    def __init__(self, data, start=0):
        require(data[start:start+8] == b'MDFNSVST', 'Invalid movie/state marker')
        self.end = start + (u32(data, start+20) & 0x7fffffff)
        pos = start + 32 + 3 * u32(data, start+24) * u32(data, start+28)
        require(pos < self.end <= len(data), 'Invalid state length')
        # Exclude only the header with wall clock time and the RGB preview.
        view = memoryview(data)
        body = pos
        self.digest = sha256(view[pos:self.end]).digest()
        self.vulkan_digest = self.digest
        self.card_used = None
        flag = card = None
        core = sha256()
        self.local = {}
        self.width = 0
        self.first_port = 0
        self.second_port = 0
        self.inputs = bytearray()
        self.commands = []
        self.fx_clocks = {}
        quad_command = None
        while pos < self.end:
            name = data[pos:pos+32].split(b'\0')[0]
            end = pos + 36 + u32(data, pos+32)
            require(end <= self.end, 'Invalid section length')
            if name == b'ArcadeCardUsed':
                require(data[pos+36:end-1] == b'\x09ACRAMUsed\x01\0\0\0' and data[end-1] in (0, 1),
                        'Invalid Arcade Card flag')
                flag = end - 1
                self.card_used = bool(data[flag])
            if name == b'ArcadeCard':
                card = (pos, end)
            # A pair of independently timed F5 saves is compared separately
            # from server loads. Only the latter have identical port buffers.
            if name in (b'MDFNRINP', b'MAIN', b'VCE', b'GPU', b'CDRM', b'SCH4', b'SCH5'):
                core.update(view[pos:pos+36])
                pos += 36
                channel = {}
                while pos < end:
                    start_field = pos
                    key = data[pos+1:pos+1+data[pos]]
                    pos += 1 + data[pos]
                    length = u32(data, pos)
                    pos += 4 + length
                    if name == b'GPU' and key == b'InCmd_CC' and length == 1:
                        quad_command = data[pos-1]
                    if name in (b'SCH4', b'SCH5') and key in (b'control', b'noisectrl'):
                        channel[key] = data[pos-length:pos]
                    if name == b'MDFNRINP':
                        core.update(view[start_field:pos-length])
                        if key.startswith(b'00'):
                            self.first_port = length
                        elif key.startswith(b'01'):
                            self.second_port = length
                        self.width += length
                    elif (name, key) in ((b'MAIN', b'PCE_TimestampBase'), (b'VCE', b'pixel_offset')):
                        # Debugger timebase and render offset (affected by frameskip).
                        core.update(view[start_field:pos-length])
                        self.local[key] = data[pos-length:pos]
                    elif ((name == b'CDRM' and key in (b'monotonic_timestamp', b'pce_lastsapsp_timestamp')) or
                          (name in (b'SCH4', b'SCH5') and key == b'noisecount' and
                           channel.get(b'control') == channel.get(b'noisectrl') == b'\0')):
                        # Check PC-FX sample-clock rounding below. Keep the
                        # noise register, channel configuration and active
                        # counters in the strict comparison.
                        core.update(view[start_field:pos-length])
                        self.fx_clocks[name+b'/'+key] = int.from_bytes(data[pos-length:pos], 'little', signed=True)
                    elif (name == b'GPU' and quad_command is not None and quad_command & 0xec == 0x28
                          and re.fullmatch(rb'InQuad_F3Vertices\[[0-2]\]\.[uv]', key)):
                        # Stock 1.32.1 copies unused texture coordinates from
                        # its stack for an untextured quad. Compare all UVs
                        # for textured commands, and every byte at server loads.
                        core.update(view[start_field:pos-length])
                        self.local[key] = data[pos-length:pos]
                    else:
                        core.update(view[start_field:pos])
                require(pos == end, 'Invalid field length')
            else:
                core.update(view[pos:end])
            pos = end
        self.core = core.digest()
        if self.card_used is False:
            require(card is not None, 'Missing Arcade Card registers')
            self.vulkan_digest = explicit_card_digest(view, body, self.end, flag, card)
        require(self.width and self.first_port, 'No input data for this module')

    def same_game(self, other, module):
        if self.core != other.core or (self.local != other.local and module not in ('pce', 'psx')):
            return False
        if self.fx_clocks == other.fx_clocks:
            return True
        if module != 'pcfx' or self.fx_clocks.keys() != other.fx_clocks.keys():
            return False
        # SoundBox_Flush carries up to eleven CPU ticks into the next
        # frame. PC-FX doesn't serialize that local time origin. Both CD
        # timestamps must move together, preserving the full interval.
        delta = {k: v - other.fx_clocks[k] for k, v in self.fx_clocks.items()}
        offset = delta.pop(b'CDRM/monotonic_timestamp', 0)
        return (abs(offset) < 12 and delta.pop(b'CDRM/pce_lastsapsp_timestamp', 0) == offset
                and all(abs(d) <= 1 for d in delta.values()))


def read_movie(path):
    data = path.read_bytes()
    result = [State(data)]
    pos = result[0].end
    while pos < len(data):
        cmd = data[pos]
        pos += 1
        if cmd == 0x80:
            result.append(State(data, pos))
            pos = result[-1].end
        elif cmd in (1, 2):
            result[-1].commands.append(cmd)
        else:
            require(cmd == 0, f'Unexpected movie command {cmd:02x}')
            end = pos + result[-1].width
            result[-1].inputs.extend(data[pos:end])
            pos = end
    require(pos == len(data) and not result[-1].inputs, 'Incomplete recording')
    return result


def check_controls(state, module):
    # Require sustained input on the expected controller(s) after each
    # command. A room in which both peers simply stayed idle must fail.
    right, action = BUTTONS[module]
    both = right | action
    first = state.first_port
    second = 0 if module in BUILTIN else state.second_port
    require(second or module in BUILTIN, 'Missing second gamepad')
    normal = (right, action if second else 0)
    expected = [('initial', normal)]
    if second:
        expected += [('swap', (action, right)), ('swap back', normal)]
    expected += [('dupe', (both, 0)), ('drop', normal),
                 ('take', (action, 0)), ('take back', normal)]
    i = consecutive = 0
    for pos in range(0, len(state.inputs), state.width):
        data = state.inputs[pos:pos+state.width]
        row = (int.from_bytes(data[:first], 'little') & both,
               int.from_bytes(data[first:first+second], 'little') & both)
        consecutive = consecutive + 1 if row == expected[i][1] else 0
        if consecutive == 4:
            i += 1
            consecutive = 0
            if i == len(expected):
                return
    raise RuntimeError(f'Controller routing not confirmed: {expected[i][0]}')


def check_recordings(gl, vk, saves, module):
    # Initial local state, common state at guest entry, optional F7 states,
    # and final local state when the independently timed stop keys arrive.
    # The standard PCE core also receives a shared state after each reset.
    extra = 2 if saves and module == 'pce' else 0
    require(len(gl) == len(vk)+bool(saves) and len(vk) >= (5+extra if saves else 3),
            f'Unexpected state count: OpenGL {len(gl)}, Vulkan {len(vk)}')
    # Only a compact stock load can require a single follow-up state
    # containing the bank when the game accesses it. Keep both broadcasts
    # for the byte-for-byte comparison and concatenate their input records
    # only for the controller test.
    def after_card(i, stop):
        if (i+1 < stop and module in ('pce', 'pce_fast') and vk[i].card_used is False
                and vk[i+1].card_used is True):
            return i+2
        return i+1

    intervals = len(vk)-1-extra
    if saves:
        # The official sender also records its own load before the echo.
        stock = after_card(1, intervals-2)
        manual = after_card(stock, intervals-1)
        require(manual+1 == intervals, 'Unexpected state before reset')
        require(gl[stock].digest == gl[stock+1].digest, 'Official load differs from its echo')
        gl[stock-1].inputs.extend(gl[stock].inputs)
        del gl[stock]
        require(saves[0].digest != saves[1].digest, 'The two saves are indistinguishable')
        require(saves[0].digest == gl[stock].digest and saves[1].vulkan_digest == gl[manual].digest,
                'Loaded data differs from the saved state')
        require([cmd for s in vk for cmd in s.commands] == [1, 2], 'Missing reset or power event')
        require(not any(s.commands for s in vk[:manual]), 'Unexpected early reset or power event')
    else:
        require(after_card(1, intervals) == intervals, 'Unexpected state on reconnect')
    count = 0
    for i, (a, b) in enumerate(zip(gl[1:-1], vk[1:-1]), 1):
        require(a.digest == b.digest and a.width == b.width, f'Common state {i} differs')
        shared = min(len(a.inputs), len(b.inputs))
        if i < len(gl)-2:
            require(len(a.inputs) == len(b.inputs), f'Input lengths differ at load {i}')
        correction = (i+1 < intervals and after_card(i, intervals) == i+2 and
                      (not saves or i+1 not in (stock, manual)))
        require((correction or shared >= 10 * a.width) and a.inputs[:shared] == b.inputs[:shared],
                f'Input mismatch or insufficient data in interval {i}')
        count += shared // a.width
    if len(gl[-2].inputs) == len(vk[-2].inputs):
        require(gl[-1].same_game(vk[-1], module), 'Final emulation states differ at equal input counts')
    if saves:
        for piece in vk[2:stock]:
            vk[1].inputs.extend(piece.inputs)
        check_controls(vk[1], module)
    return count


def window_api():
    user = ct.WinDLL('user32', use_last_error=True)
    user.GetWindowThreadProcessId.argtypes = [wt.HWND, ct.POINTER(wt.DWORD)]
    user.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ct.c_int]
    user.IsWindowVisible.argtypes = [wt.HWND]
    user.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
    return user


class Client:
    def __init__(self, args, root, key, driver):
        self.user = window_api()
        self.driver = driver
        self.recording = False
        self.home = root / driver
        self.home.mkdir()
        self.log = self.home / 'process.log'
        vulkan = driver == 'vulkan'
        cfg = {'video.driver': driver, 'input.ckdelay': 0, 'sound.volume': 0,
               'netplay.host': args.server, 'netplay.port': args.port,
               'netplay.gamekey': key, 'netplay.nick': driver[0]+secrets.token_hex(4),
               'filesys.path_firmware': args.firmware, 'command.save_movie': 'keyboard 0x0 16'}
        self.module = args.module
        port = 'builtin' if self.module in BUILTIN else 'port1'
        device = 'gamepad'
        if self.module == 'apple2':
            device = 'atari'
            cfg.update({'apple2.input.port1': device, 'apple2.input.port2': device})
        prefix = f'{self.module}.input.{port}.{device}.'
        action = {'sms': 'fire1', 'gg': 'button1', 'pce': 'i', 'pce_fast': 'i',
                  'pcfx': 'i', 'psx': 'cross', 'apple2': 'button'}.get(self.module, 'a')
        right = {'wswan': 'right-x', 'vb': 'right-l'}.get(self.module, 'right')
        cfg[prefix + action] = 'keyboard 0x0 11'  # H
        cfg[prefix + right] = 'keyboard 0x0 7'    # D
        if self.module in ('pce', 'pce_fast'):
            cfg[prefix + 'mode_select'] = ''  # M is reserved for recording.
        (self.home/'mednafen.cfg').write_text(''.join(f'{k} {v}\n' for k, v in cfg.items()), encoding='utf8')
        self.env = dict(os.environ, MEDNAFEN_HOME=str(self.home), MEDNAFEN_NOPOPUPS='1',
                        MEDNAFEN_NOSTDREDIR='1', LANGUAGE='en', LC_ALL='C')
        self.args = [args.vulkan if vulkan else args.stock, '-force_module', args.module,
                     '-video.driver', driver]
        if vulkan:
            self.args.append('-force_vulkan')
            self.env['SDL_OPENGL_LIBRARY'] = str(self.home/'no-opengl.dll')
        self.args.append(args.game)

    def __enter__(self):
        with self.log.open('wb') as output:
            self.process = subprocess.Popen(self.args, env=self.env, cwd=self.home,
                                            stdout=output, stderr=output)
        try:
            self.window(25)
        except BaseException:
            self.stop()
            raise
        return self

    def window(self, timeout=4):
        found = []

        @ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        def visit(hwnd, param):
            pid = wt.DWORD()
            self.user.GetWindowThreadProcessId(hwnd, ct.byref(pid))
            if pid.value == self.process.pid and self.user.IsWindowVisible(hwnd):
                name = ct.create_unicode_buffer(100)
                self.user.GetClassNameW(hwnd, name, len(name))
                if name.value.startswith('SDL'):
                    found.append(hwnd)
            return True

        deadline = time.monotonic() + timeout
        while self.process.poll() is None and time.monotonic() < deadline:
            self.user.EnumWindows(visit, 0)
            if found:
                return found[0]
            time.sleep(.05)
        raise RuntimeError(f'{self.driver}: no game window. {self.logs()[-600:]}')

    def logs(self):
        return self.log.read_text('utf8', errors='replace')

    def stop(self):
        if self.process.poll() is None:
            try:
                # Finish a recording even when a check failed. Some 1.32.1
                # modules release resources too soon during normal shutdown.
                if self.recording:
                    self.press(ord('M'), delay=.5)
                self.user.PostMessageW(self.window(1), 0x10, 0, 0)
                self.process.wait(timeout=8)
            except (OSError, RuntimeError, subprocess.TimeoutExpired):
                self.process.kill()
                self.process.wait()

    def __exit__(self, exc_type, *unused):
        self.stop()
        if exc_type is None:
            log = self.logs()
            drivers = set(re.findall(r'^\s*Driver: (.+)$', log, re.M))
            require(self.process.returncode == 0 and 'Starting Mednafen 1.32.1' in log and
                    drivers == {'OpenGL' if self.driver == 'opengl' else 'Vulkan'} and
                    f'Using module: {self.module}(' in log, f'{self.driver}: {log[-700:]}')
            if self.driver == 'vulkan':
                require('Vulkan swapchain:' in log, 'Vulkan output not confirmed')
            device = 'Using Vulkan device ' if self.driver == 'vulkan' else 'OpenGL Implementation:'
            print(next((line.strip() for line in log.splitlines() if device in line), self.driver), flush=True)

    def press(self, vk, hold=.12, delay=.14):
        self.key(vk, True)
        time.sleep(hold)
        self.key(vk, False)
        time.sleep(delay)

    def key(self, vk, down):
        win = self.window()
        lp = 1 | (self.user.MapVirtualKeyW(vk, 0) << 16)
        if not down:
            lp |= 0xc0000000
        if not self.user.PostMessageW(win, 0x100 if down else 0x101, vk, lp):
            raise ct.WinError(ct.get_last_error())

    def command(self, text, delay=.33):
        self.press(ord('T'))
        win = self.window()
        for ch in text:
            if not self.user.PostMessageW(win, 0x102, ord(ch), 1):
                raise ct.WinError(ct.get_last_error())
        self.press(13, delay=delay)

    def save(self, slot=0):
        old = {f: f.stat().st_mtime_ns for f in (self.home/'mcs').glob(f'*.mc{slot}')}
        self.press(0x74, delay=.55)
        files = list((self.home/'mcs').glob(f'*.mc{slot}'))
        require(len(files) == 1, f'{self.driver}: missing or ambiguous save')
        require(old.get(files[0]) != files[0].stat().st_mtime_ns, f'{self.driver}: save was not updated')
        return State(gzip.decompress(files[0].read_bytes()))

    def start_movie(self):
        directory = self.home/'mcm'
        require(not list(directory.glob('*.mcm')), f'{self.driver}: previous recording still present')
        self.press(ord('M'), hold=.16, delay=.25)
        # The stock client may skip rendering while catching up. Its first
        # state is flushed by SaveMovie; don't join the room before it exists.
        deadline = time.monotonic() + 6
        while time.monotonic() < deadline and self.process.poll() is None:
            files = list(directory.glob('*.mcm'))
            if len(files) == 1 and files[0].stat().st_size > 32:
                self.recording = True
                self.movie_path = files[0]
                return
            time.sleep(.05)
        raise RuntimeError(f'{self.driver}: initial recording was not written')

    def finish_movie(self, attempt):
        self.press(ord('M'), hold=.16, delay=.25)
        # Windows keeps this file open until the final state is written.
        # Move each closed recording out of the slot before reusing it.
        target = self.home/f'connection-{attempt + 1}.mcm'
        deadline = time.monotonic() + 8
        while True:
            try:
                self.movie_path.rename(target)
                self.recording = False
                return read_movie(target)
            except PermissionError:
                if time.monotonic() >= deadline or self.process.poll() is not None:
                    raise RuntimeError(f'{self.driver}: recording did not finish')
                time.sleep(.05)


def compare_running(pool, gl, vk):
    # These saves must be made by the running machines, without a state
    # transfer. Windows may deliver the two hotkeys on adjacent frames. Vary
    # their relative timing to capture a common frame, keeping every slot local.
    offsets = [0, .016, -.016, .008, -.008, .026, -.026, 0, .004, -.004, .013, -.013,
               .021, -.021, .033, -.033, .041, -.041, .049, -.049, .057, -.057, 0]
    for attempt, lag in enumerate(offsets):
        slot = 1 + attempt % 9
        list(pool.map(lambda c: c.press(ord(str(slot))), [gl, vk]))

        def snapshot(c, delay):
            if delay > 0:
                time.sleep(delay)
            return c.save(slot)

        a, b = pool.map(snapshot, [gl, vk], [-lag, lag])
        if a.same_game(b, gl.module):
            list(pool.map(lambda c: c.press(ord('0')), [gl, vk]))
            differences = [k.decode() for x, y in ((a.local, b.local), (a.fx_clocks, b.fx_clocks))
                           for k in x if x[k] != y.get(k)]
            print(f'Independent game states matched (slot {slot}). Local differences: {differences}', flush=True)
            return
        if attempt == 0 and gl.module == 'pce':
            # Use the core's master clock to estimate how far apart these
            # independent keypresses landed. Still require a full comparison.
            t, u = (int.from_bytes(s.local[b'PCE_TimestampBase'], 'little') for s in (a, b))
            lag = (t - u) / 21477272.727273
            if .008 < abs(lag) < .150:
                offsets[1:1] = [lag, lag - .006, lag + .006]
    raise RuntimeError('No matching pair of independently saved game states; check timing and core settings')


def run(args, gl_first):
    key = secrets.token_hex(16)
    with tempfile.TemporaryDirectory(prefix='mednafen-netplay-') as tmp, ThreadPoolExecutor(2) as pool:
        root = Path(tmp)
        with Client(args, root, key, 'opengl') as gl, Client(args, root, key, 'vulkan') as vk:
            a, b = (gl, vk) if gl_first else (vk, gl)

            def play():
                list(pool.map(lambda pair: pair[0].press(ord(pair[1]), .45), [(a, 'D'), (b, 'H')]))

            print(f'First: {a.driver}. Guest: {b.driver}.', flush=True)
            time.sleep(.8)
            a.command('/connect', 1)
            a.press(13, .2)
            for attempt in range(2):
                saves = []
                list(pool.map(lambda c: c.start_movie(), [gl, vk]))
                b.command('/connect', 2.5)
                if not attempt:
                    play()
                    if args.module not in BUILTIN:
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
                    # Keep an input asserted for the second save. Even a
                    # stationary test pattern can have a changing pad latch.
                    a.key(ord('D'), True)
                    try:
                        time.sleep(.35)
                        saves.append(vk.save())
                    finally:
                        a.key(ord('D'), False)
                    gl.press(0x76, delay=2.2)
                    a.press(ord('H'), .35)
                    vk.press(0x76, delay=2.2)
                    compare_running(pool, gl, vk)
                    gl.press(0x79, delay=1)
                    vk.press(0x7a, delay=1)
                a.press(ord('D'), .3)
                if attempt:
                    compare_running(pool, gl, vk)
                a.command('/ping')
                b.command('/ping')
                recorded = list(pool.map(lambda c: c.finish_movie(attempt), [gl, vk]))
                rows = check_recordings(*recorded, saves, args.module)
                print(f'Connection {attempt+1}: {rows} shared input records verified.', flush=True)
                b.command('/quit', .7)
                a.press(13)
            a.command('/quit')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ('stock', 'vulkan', 'firmware', 'game'):
        ap.add_argument('--'+name, required=True, type=lambda s: Path(s).resolve(strict=True))
    ap.add_argument('--server', required=True, help='Trusted Mednafen server hostname')
    ap.add_argument('--port', type=int, default=4046)
    ap.add_argument('--module', required=True, choices=sorted(BUTTONS))
    args = ap.parse_args()
    require(os.name == 'nt', 'Run this test in Windows')
    require(args.stock != args.vulkan and args.firmware.is_dir(), 'Invalid program or firmware path')
    require(0 < args.port < 65536 and re.fullmatch(r'[A-Za-z0-9.:-]+', args.server), 'Invalid server address')
    original = sha256(args.stock.read_bytes()).hexdigest()
    require(original in STOCK, 'Expected the unmodified Mednafen 1.32.1 win64 or win32 executable')
    for name, expected in STOCK_DLLS[STOCK[original]].items():
        require(sha256((args.stock.parent/name).read_bytes()).hexdigest() == expected,
                f'Expected the official {name} next to the reference executable')
    require(STOCK[original] != 'win32' or args.module != 'ss', 'Saturn requires the win64 reference')
    print('Reference', STOCK[original], 'SHA-256:', original)
    print('Vulkan SHA-256:', sha256(args.vulkan.read_bytes()).hexdigest())
    for first in (True, False):
        run(args, first)
    require(original == sha256(args.stock.read_bytes()).hexdigest(), 'Changed reference binary')
    print('Netplay state and input checks passed.')


if __name__ == '__main__':
    try:
        main()
    except Exception as exc:
        sys.exit(f'Netplay test failed: {exc}')
