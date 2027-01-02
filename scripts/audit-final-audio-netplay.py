"""Audit the final real-device audio/netplay matrix and retain repeat provenance."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return json.loads(path.read_text(encoding='utf-8'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('matrix', type=Path)
    parser.add_argument('--replace', nargs='*', type=Path, default=[])
    args = parser.parse_args()
    matrix = args.matrix.resolve()
    initial = read(matrix/'result.json')
    selected = {t['case']: Path(t['report']) for t in initial['tests']}
    for directory in args.replace:
        assert directory.name in selected, directory
        selected[directory.name] = directory.resolve()/'result.json'
    expected = {'nes', 'snes_faust', 'gb', 'gba', 'md', 'sms', 'gg',
                'pce', 'pce_fast', 'pce_cd', 'pce_fast_cd', 'psx', 'ss'}
    assert set(selected) == expected
    apk = ROOT/'artifacts/1.32.1.apk'
    apk_sha = hashlib.sha256(apk.read_bytes()).hexdigest()
    directories = [str(p.parent) for p in selected.values()]
    for script in ('audit-netplay-evidence.py', 'audit-netplay-movies.py'):
        subprocess.run([sys.executable, str(ROOT/'scripts'/script), *directories], check=True)
    tests = []
    for case, path in selected.items():
        result = read(path)
        assert result['passed'] and result['installed_apk_sha256'] == apk_sha, path
        assert result['abi'] == 'arm64-v8a' and result['android_api'] == '36'
        assert bool(result['serial']) and result['display'] == 0
        assert result['server'] == 'gs.emu-land.net' and result['port'] == 4046
        assert result['reference_sha256'] == '4ac5560a1f0f23de7e86cb8d3550ad06ec327242f7622852da09cafbf3a15bdf'
        assert {o['order'] for o in result['orders']} == {'stock-first', 'android-first'}
        audio_samples = []
        records = 0
        for order in result['orders']:
            assert len(order['connections']) == 2 and order['audio']['android_volume'] == 100
            assert order['audio']['android_enabled'] and order['audio']['desktop_volume'] == 0
            root = path.parent/order['order']
            cfg = (root/'android/mednafen.cfg').read_text(encoding='utf8')
            assert re.search(r'^sound 1$', cfg, re.M) and re.search(r'^sound.volume 100$', cfg, re.M)
            for connection in order['connections']:
                attempt = connection['attempt']
                assert connection['android_menu_open']
                records += connection['shared_input_records']
                for suffix in ('overlay', 'overlay-final'):
                    status = (root/f'connection-{attempt}-{suffix}.log').read_text(encoding='utf8')
                    assert 'result=1' in status and 'open:1;SDL:RESUMED' in status
                dump = root/f'connection-{attempt}-audio-flinger.txt'
                text = dump.read_text(encoding='utf8', errors='replace')
                clients = re.findall(r'^\s*(\d+)\s+(\d+)\s+org\.mednafen\.vulkan$', text, re.M)
                tracks = [line.strip() for line in text.splitlines()
                          if any(re.search(r'\byes\s+'+pid+r'/\s*'+uid+r'\b', line)
                                 for pid, uid in clients)]
                assert tracks, f'No active application audio track: {dump}'
                audio_samples.append({'path': str(dump.relative_to(ROOT)), 'active_tracks': tracks})
        tests.append({'case': case, 'passed': True, 'sessions': 4, 'shared_input_records': records,
                      'report': str(path.relative_to(ROOT)), 'audio_samples': audio_samples})
    report = {'passed': True, 'apk_sha256': apk_sha, 'cases': len(tests), 'sessions': 4*len(tests),
              'shared_input_records': sum(t['shared_input_records'] for t in tests),
              'android_sound_volume': 100, 'system_volume_index': 4, 'system_volume_max': 15,
              'desktop_sound_volume': 0,
              'initial_matrix': str((matrix/'result.json').relative_to(ROOT)),
              'initial_failures_retained': [t for t in initial['tests'] if not t['passed']],
              'tests': tests,
              'not_tested_no_game_images': ['pcfx', 'vb', 'lynx', 'ngp', 'wswan', 'apple2']}
    (matrix/'final-audit.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    print(json.dumps({k:v for k,v in report.items() if k not in ('tests', 'initial_failures_retained')}, indent=2))


if __name__ == '__main__':
    main()
