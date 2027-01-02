#!/usr/bin/env python3
"""Run the real original/Android interoperability suite for supplied priority games."""
import argparse
from datetime import datetime
import importlib.util
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('android_smoke', ROOT/'scripts/test-android-smoke.py')
smoke = importlib.util.module_from_spec(spec)
spec.loader.exec_module(smoke)
CASES = {key: value for key, value in smoke.CASES.items() if key != 'snes'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', default='emulator-5558')
    parser.add_argument('--display', type=int, default=0, help='Android display for the game activity')
    parser.add_argument('--server', default='gs.emu-land.net')
    parser.add_argument('--port', type=int, default=4046)
    parser.add_argument('--cases', nargs='+', choices=list(CASES), default=list(CASES))
    parser.add_argument('--order', choices=['both', 'stock-first', 'android-first'], default='both')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--exercise-menu', action='store_true')
    parser.add_argument('--shader', help='Android-only Slang preset path')
    parser.add_argument('--skip-push', action='store_true')
    args = parser.parse_args()
    output = (args.output or ROOT/'artifacts/netplay'/
              (datetime.now().strftime('%Y%m%d-%H%M%S')+'-matrix')).resolve()
    output.mkdir(parents=True, exist_ok=False)
    summary = {'serial': args.serial, 'display': args.display, 'server': args.server, 'port': args.port,
               'passed': False, 'tests': [], 'sound_enabled': True, 'sound_volume': 100,
               'desktop_sound_volume': 0, 'exercise_menu': args.exercise_menu, 'android_slang_preset': args.shader}
    for case in args.cases:
        module, game = CASES[case]
        destination = output/case
        command = [sys.executable, '-u', str(ROOT/'scripts/test-android-netplay.py'),
                   '--serial', args.serial, '--display', str(args.display), '--server', args.server, '--port', str(args.port),
                   '--module', module, '--game', str(ROOT/'roms'/game),
                   '--order', args.order, '--output', str(destination)]
        if args.exercise_menu:
            command.append('--exercise-menu')
        if args.shader:
            command.extend(['--shader',args.shader])
        if args.skip_push:
            command.append('--skip-push')
        print('COMMAND:', subprocess.list2cmdline(command), flush=True)
        with (output/(case+'.log')).open('wb') as log:
            result = subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        report_path = destination/'result.json'
        report = json.loads(report_path.read_text('utf8')) if report_path.is_file() else {}
        entry = {'case': case, 'returncode': result.returncode,
                 'passed': result.returncode == 0 and report.get('passed') is True,
                 'report': str(report_path), 'error': report.get('error')}
        summary['tests'].append(entry)
        summary['passed'] = len(summary['tests']) == len(args.cases) and all(
            item['passed'] for item in summary['tests'])
        (output/'result.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2)+'\n',
                                         encoding='utf8')
        print(('PASS: ' if entry['passed'] else 'FAIL: ')+case, entry['error'] or '', flush=True)
    return 0 if summary['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
