"""Independently revalidate closed movies, commands, routing and manual loads."""
import argparse
import gzip
import hashlib
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('netplay', ROOT/'source/mednafen/mswin/vulkan/check-netplay.py')
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)


def audit(directory):
    result = json.loads((directory/'result.json').read_text('utf8'))
    assert result['passed'], f'Not a passing full run: {directory}'
    assert {o['order'] for o in result['orders']} == {'stock-first', 'android-first'}
    evidence = []
    for order in result['orders']:
        root = directory/order['order']
        assert len(order['connections']) == 2
        for connection in order['connections']:
            attempt = connection['attempt']
            movies = [root/peer/f'connection-{attempt}.mcm' for peer in ('opengl', 'android')]
            saves = []
            if connection['manual_save_load']:
                for peer in ('opengl', 'android'):
                    candidates = list((root/peer/'mcs').glob('*.mc0'))
                    assert len(candidates) == 1, str(root/peer)
                    saves.append(base.State(gzip.decompress(candidates[0].read_bytes())))
            rows = base.check_recordings(*(base.read_movie(p) for p in movies), saves, result['module'])
            assert rows == connection['shared_input_records']
            evidence.append({'order': order['order'], 'attempt': attempt,
                             'shared_input_records': rows,
                             'movie_sha256': [hashlib.sha256(p.read_bytes()).hexdigest() for p in movies],
                             'passed': True})
    assert len(evidence) == 4
    (directory/'movie-evidence-audit.json').write_text(json.dumps(evidence, indent=2)+'\n', encoding='utf8')
    print(f'{directory}: 4 closed movie pairs verified, {sum(e["shared_input_records"] for e in evidence)} records')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directories', nargs='+', type=Path)
    args = parser.parse_args()
    for directory in args.directories:
        audit(directory)
