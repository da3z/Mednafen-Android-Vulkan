#!/usr/bin/env python3
"""N64 ABI-3 interoperability against a locally built Windows Vulkan reference.

Separate from the unchanged official-1.32.1 reference allowlist used by the
original-core suite. A successful connection alone is never a test pass.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import traceback

ROOT=Path(__file__).resolve().parent.parent
spec=importlib.util.spec_from_file_location('android_netplay',ROOT/'scripts/test-android-netplay.py')
r=importlib.util.module_from_spec(spec);spec.loader.exec_module(r)

class N64EvidenceState(r.base.State):
    def __init__(self, data, start=0):
        super().__init__(data, start)
        self.raw = bytes(data[start:self.end])

r.base.State = N64EvidenceState

def after_rdp_load_digest(saved):
    """Expected reserialization of a 1.16 state after rdp_intake_load.

    Both unmodified PC and Android loaders reconstruct the six-bit RDP
    opcode. Only this saved-file comparison applies that documented load
    transform. Peer states and all subsequent input remain byte-exact.
    """
    data = bytearray(saved.raw)
    pos = 32 + 3 * r.base.u32(data, 24) * r.base.u32(data, 28)
    body = pos
    found = False
    while pos < len(data):
        section = bytes(data[pos:pos+32]).split(b'\0')[0]
        end = pos + 36 + r.base.u32(data, pos+32)
        pos += 36
        while pos < end:
            size = data[pos]
            key = bytes(data[pos+1:pos+1+size])
            pos += size + 1
            size = r.base.u32(data, pos)
            pos += 4
            if section == b'N64' and key == b'state_buffer.data()':
                core = pos
                r.require(size == 9524192 and data[core:core+8] == b'M64+SAVE' and
                    data[core+8:core+12] == b'\0\x01\0\x10', 'Unexpected N64 state layout')
                # Fixed 1.16 layout: base + mouse + flash/noise + latches +
                # calendar + RSP regs - legacy LUTs + compact LUTs + HLE.
                rdp = core + 16789580 + 20 + 146 + 16 + 20 + 710 - (8388608 - 8196) + 47858
                r.require(r.base.u32(data, rdp) == 1, 'Missing ParaLLEl-RDP state')
                seen = r.base.u32(data, rdp+4)
                tiles = r.base.u32(data, rdp+8)
                for i, opcode in enumerate([*range(0x2a,0x30), *range(0x37,0x40)]):
                    if seen & (1 << i):
                        address = rdp+12+i*8+3
                        r.require(data[address] & 63 == opcode, 'Invalid saved RDP opcode')
                        data[address] = opcode
                for bank, opcode in enumerate((0x35, 0x32)):
                    for tile in range(8):
                        if tiles & (1 << (bank*8+tile)):
                            address = rdp+132+bank*64+tile*8+3
                            r.require(data[address] & 63 == opcode, 'Invalid saved tile opcode')
                            data[address] = opcode
                            address += 4
                            r.require((data[address] >> 0) & 7 == tile, 'Invalid saved tile index')
                found = True
            pos += size
    r.require(found, 'Missing N64 core field')
    return hashlib.sha256(data[body:]).digest()

def check_n64_recordings(pc, android, saves, module):
    # Both participants use the Vulkan fork's queued F7 path. Unlike the
    # untouched official reference, neither records an extra speculative load.
    # Keep this validator local: the official-core suite must retain its rules.
    r.require(module == 'n64', 'N64-only movie validator')
    expected = 5 if saves else 3
    r.require(len(pc) == len(android) == expected,
              f'Unexpected N64 movie state counts: {len(pc)}, {len(android)}')
    if saves:
        r.require(saves[0].digest != saves[1].digest, 'Indistinguishable manual saves')
        r.require(pc[2].digest == android[2].digest == after_rdp_load_digest(saves[0]),
                  'First N64 load differs from the saved file')
        r.require(pc[3].digest == android[3].digest == after_rdp_load_digest(saves[1]),
                  'Second N64 load differs from the saved file')
        for client in (pc, android):
            r.require([cmd for s in client for cmd in s.commands] == [1, 2],
                      'Missing or extra N64 reset/power event')
            r.require(not any(s.commands for s in client[:3]), 'Early N64 reset/power')
        r.base.check_controls(android[1], module)
    count = 0
    for i in range(1, expected - 1):
        x, y = pc[i], android[i]
        r.require(x.digest == y.digest and x.width == y.width == 24,
                  f'N64 common state {i} differs')
        common = min(len(x.inputs), len(y.inputs))
        r.require(common >= 10 * 24 and x.inputs[:common] == y.inputs[:common],
                  f'N64 shared input differs or is too short at state {i}')
        if i < expected - 2:
            r.require(len(x.inputs) == len(y.inputs), f'N64 input lengths differ at load {i}')
        count += common // 24
    if len(pc[-2].inputs) == len(android[-2].inputs):
        r.require(pc[-1].same_game(android[-1], module),
                  'N64 independent final states differ at equal input counts')
    return count

r.base.check_recordings = check_n64_recordings
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--reference',type=Path,required=True)
p.add_argument('--serial',required=True)
p.add_argument('--game',type=Path,required=True)
p.add_argument('--output',type=Path,required=True)
p.add_argument('--order',choices=['both','stock-first','android-first'],default='both')
a=p.parse_args()
a.stock=a.reference.resolve(strict=True);a.vulkan=a.stock
a.game=a.game.resolve(strict=True);a.output=a.output.resolve()
a.adb=ROOT/'tools/android-sdk/platform-tools/adb.exe'
a.package='org.mednafen.vulkan';a.display=0;a.module='n64';a.shader=None
a.server='gs.emu-land.net';a.port=4046;a.firmware=ROOT/'firmware'
a.exercise_menu=False;a.exercise_console=False;a.skip_push=False
a.android_adb=r.Adb(a)
r.base.BUTTONS['n64']=(0x80,1)
a.output.mkdir(parents=True,exist_ok=False)
result={'passed':False,'reference_kind':'Windows N64 ABI 3, supplied PC source',
    'reference_sha256':hashlib.sha256(a.stock.read_bytes()).hexdigest(),
    'core_archive_sha256':hashlib.sha256((ROOT/'source/mednafen/src/n64/parallel-n64.tar.xz').read_bytes()).hexdigest(),
    'started':r.timestamp(),'orders':[]}
try:
    r.prepare_assets(a)
    for first in (True,False):
        if a.order!='both' and a.order!=('stock-first' if first else 'android-first'):continue
        result['orders'].append(r.run_order(a,first))
    result['passed']=True
except BaseException as e:
    result['error']=str(e);result['traceback']=traceback.format_exc()
    raise
finally:
    result['finished']=r.timestamp()
    (a.output/'result.json').write_text(json.dumps(result,indent=2),encoding='utf8')
