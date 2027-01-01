"""Recheck saved independent state evidence without starting either client."""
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
    directory = directory.resolve(strict=True)
    result = json.loads((directory/'result.json').read_text(encoding='utf8'))
    if 'module' not in result:
        return
    evidence = []
    for order in result.get('orders', []):
        for connection in order['connections']:
            phase = f"connection-{connection['attempt']}"
            root = directory/order['order']
            match = json.loads((root/(phase+'-independent-match.json')).read_text('utf8'))
            indices = match['matching_capture_indices'][0]
            paths = [sorted((root/peer/'independent-captures'/phase).glob('*.mc'))[index]
                     for peer, index in zip(('opengl', 'android'), indices)]
            states = [base.State(gzip.decompress(path.read_bytes())) for path in paths]
            assert states[0].same_game(states[1], result['module']), str(paths)
            evidence.append({'order': order['order'], 'phase': phase,
                             'paths': [str(p.relative_to(ROOT)) for p in paths],
                             'file_sha256': [hashlib.sha256(p.read_bytes()).hexdigest() for p in paths],
                             'state_body_sha256': [s.digest.hex() for s in states],
                             'core_sha256': states[0].core.hex(), 'passed': True})
    if result['passed']:
        assert len(evidence) == 4, f'Incomplete passing evidence: {directory}'
    target = directory/'independent-evidence-audit.json'
    target.write_text(json.dumps(evidence, indent=2)+'\n', encoding='utf8')
    print(f'{directory.name}: {len(evidence)} independently verified state pairs; result={result["passed"]}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directories', nargs='+', type=Path)
    args = parser.parse_args()
    for directory in args.directories:
        audit(directory)
