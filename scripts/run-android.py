#!/usr/bin/env python3
"""Launch the command-line Android host with exact argv supplied before startup."""
import argparse
import json
from pathlib import Path
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = 'org.mednafen.vulkan'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--adb', type=Path, default=ROOT/'tools/android-sdk/platform-tools/adb.exe')
    parser.add_argument('--serial', default='emulator-5558')
    parser.add_argument('--display', type=int, default=0, help='Android display for the game activity')
    parser.add_argument('--home', default=f'/data/user/0/{PACKAGE}/files/session')
    parser.add_argument('--install', action='store_true', help='Install the project APK before launch')
    parser.add_argument('--command', help='Send a debug command instead: quit, key <scancode> <0|1>, net /...')
    parser.add_argument('arguments', nargs=argparse.REMAINDER, help='Mednafen arguments after --')
    options = parser.parse_args()
    adb = [str(options.adb)] + (['-s', options.serial] if options.serial else [])

    def run(*args, data=None):
        return subprocess.run(adb+list(args), input=data, check=True)

    def shell(*args, data=None):
        return run('shell', shlex.join(str(arg) for arg in args), data=data)

    if options.command:
        shell('am', 'broadcast', '-a', PACKAGE+'.COMMAND', '-p', PACKAGE,
              '--es', 'command', options.command)
        return
    argv = options.arguments
    if argv[:1] == ['--']:
        argv = argv[1:]
    if not argv:
        parser.error('Supply Mednafen options and a game path after --')
    if options.install:
        run('install', '-r', str(ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk'))
    shell('am', 'force-stop', PACKAGE)
    private = options.home.startswith(f'/data/user/0/{PACKAGE}/')
    prefix = ['run-as', PACKAGE] if private else []
    shell(*prefix, 'mkdir', '-p', options.home)
    run('shell', '-T', shlex.join(prefix+['sh', '-c',
        'cat > '+shlex.quote(options.home+'/arguments.json')]),
        data=(json.dumps(argv, ensure_ascii=False)+'\n').encode('utf-8'))
    print('MEDNAFEN_HOME='+options.home, flush=True)
    print('argv='+json.dumps(argv, ensure_ascii=False), flush=True)
    shell('am', 'start', '-W', '--display', str(options.display), '-n', PACKAGE+'/.MednafenActivity', '--es', 'home', options.home)


if __name__ == '__main__':
    main()
