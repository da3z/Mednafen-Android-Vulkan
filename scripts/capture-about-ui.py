"""Capture help/license screens on Retroid's 1920x1080 upper display for visual review.

Uses coordinates because this dual-display firmware returns a null root from
uiautomator dump. Does not claim that screenshots passed an automatic UI test.
The app must already be installed, with file access granted and no game running.
"""
import json
import os
from pathlib import Path
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]


def main():
    adb = [str(ROOT/'tools/android-sdk/platform-tools/adb.exe'), '-s', os.environ['ANDROID_SERIAL']]
    out = ROOT/'artifacts/about-license-ui'
    out.mkdir(parents=True, exist_ok=True)

    def run(*args):
        return subprocess.check_output(adb+list(args), stderr=subprocess.PIPE)

    def tap(x, y):
        run('shell', 'input', '-d', '0', 'tap', str(x), str(y))
        time.sleep(.4)

    def shot(name):
        data = run('exec-out', 'screencap', '-p')
        # Dual-display screencap may prepend an informational message.
        (out/(name+'.png')).write_bytes(data[data.index(b'\x89PNG'):])

    run('shell', 'am', 'force-stop', 'org.mednafen.vulkan')
    run('shell', 'am', 'start', '-W', '--display', '0', '-n', 'org.mednafen.vulkan/.FrontendActivity')
    time.sleep(2)
    shot('english-main'); tap(1800, 60); shot('english-about')
    run('shell', 'input', '-d', '0', 'swipe', '1100', '770', '1100', '250', '500')
    time.sleep(.3); shot('english-about-lower'); tap(580, 930); shot('english-license-list')
    for name, y in [('mednafen-gpl2', 215), ('mednaffe-gpl3', 325),
                    ('cc-by-license', 660), ('overlay-attribution', 770)]:
        tap(700, y); shot(name); tap(1440, 930)
    tap(1440, 930); tap(1440, 930)
    print(json.dumps({'screenshots_captured': True, 'visual_review_required': True, 'display': 0}))


if __name__ == '__main__':
    main()
