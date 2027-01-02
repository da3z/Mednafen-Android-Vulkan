#!/usr/bin/env python3
"""N64 ARM64/Vulkan smoke with audio, independent saves, load and reset.

Use locally supplied games only. This does not establish netplay determinism.
"""
import argparse
import importlib.util
import json
from pathlib import Path
import time
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('android_netplay', ROOT/'scripts/test-android-netplay.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--serial', required=True)
p.add_argument('--apk', type=Path, required=True)
p.add_argument('--output', type=Path, required=True)
p.add_argument('--game', type=Path, action='append', required=True)
p.add_argument('--seconds', type=float, default=30)
cli = p.parse_args()
a = SimpleNamespace(adb=ROOT/'tools/android-sdk/platform-tools/adb.exe', serial=cli.serial,
    package='org.mednafen.vulkan', display=0, module='n64', shader=None,
    server='gs.emu-land.net', port=4046, firmware=ROOT/'firmware', skip_push=False)
a.android_adb = runner.Adb(a)
cli.output.mkdir(parents=True, exist_ok=False)
result = {'passed':False, 'scope':'N64 offline smoke only', 'apk_sha256':runner.hashlib.sha256(cli.apk.read_bytes()).hexdigest(), 'games':[]}
try:
    a.android_adb.run('install','-r',str(cli.apk.resolve()),timeout=180)
    # Set the device music stream to the nearest available step to 25%.
    audio = a.android_adb.shell('cmd','media_session','volume','--stream','3','--get').decode()
    import re
    maximum = int(re.search(r'range \[0\.\.(\d+)\]',audio)[1])
    current = int(re.search(r'volume is (\d+)', audio)[1])
    target = round(maximum*.25)
    # Retroid may acknowledge --set without changing the actual stream.
    key = 'KEYCODE_VOLUME_DOWN' if current > target else 'KEYCODE_VOLUME_UP'
    for _ in range(abs(current-target)):
        a.android_adb.shell('input','-d','0','keyevent',key)
    result['device_audio'] = a.android_adb.shell('cmd','media_session','volume','--stream','3','--get').decode()
    runner.require(f'volume is {target} ' in result['device_audio'], 'Device volume did not reach 25% step')
    for i, game in enumerate(cli.game):
        a.game=game.resolve(strict=True); a.output=cli.output/str(i); a.output.mkdir()
        runner.prepare_assets(a)
        with runner.AndroidClient(a,a.output,'offline-smoke','vulkan') as client:
            client.wait_for_log('ParaLLEl N64 8fde4dac',90)
            time.sleep(cli.seconds)
            client.press(13)
            first=client.save()
            time.sleep(3)
            second=client.save()
            runner.require(first.core != second.core,'N64 core state did not advance')
            runner.require(first.width == second.width == 24,'Expected four 6-byte controller ports')
            client.press(0x76) # F7 load
            time.sleep(3)
            client.press(0x79) # F10 reset
            time.sleep(3)
            third=client.save()
            log=client.logs()
            runner.require('Initializing sound...' in log and 'SDL' in log,'Missing sound startup log')
            shot=a.android_adb.run('exec-out','screencap','-p')
            (a.output/'screenshot.png').write_bytes(shot[shot.index(b'\x89PNG'):])
            (a.output/'audio.txt').write_bytes(a.android_adb.shell('dumpsys','audio'))
            result['games'].append({'game':game.name,'input_bytes':first.width,'state_advanced':True,'save_load_reset':True})
    result['passed']=True
finally:
    (cli.output/'result.json').write_text(json.dumps(result,indent=2),encoding='utf8')

