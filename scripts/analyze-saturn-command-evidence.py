"""Inventory actual reset/power events in Saturn movies for the current APK."""
import hashlib
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('base', ROOT/'source/mednafen/mswin/vulkan/check-netplay.py')
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)
apk_sha = hashlib.sha256((ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk').read_bytes()).hexdigest()
rows = []
for path in sorted((ROOT/'artifacts/netplay').rglob('result.json')):
    result = json.loads(path.read_text('utf8'))
    if (result.get('module') != 'ss' or 'finished' not in result or
            result.get('installed_apk_sha256') != apk_sha):
        continue
    movies = []
    for movie in sorted(path.parent.glob('*/android/connection-1.mcm')):
        data = movie.read_bytes()
        state = base.State(data)
        pos, frames, events = state.end, 0, []
        while pos < len(data):
            cmd = data[pos]
            pos += 1
            if cmd == 0x80:
                assert data[pos:pos+8] == b'MDFNSVST'
                pos += base.u32(data, pos+20) & 0x7fffffff
            elif cmd in (1, 2):
                events.append({'command': cmd, 'frame': frames})
            else:
                assert cmd == 0, (movie, cmd)
                pos += state.width
                frames += 1
        assert pos == len(data)
        ack = movie.parent/'command-acknowledgements.json'
        movies.append({'path': str(movie.relative_to(ROOT)),
                       'sha256': hashlib.sha256(data).hexdigest(),
                       'input_frames': frames, 'events': events,
                       'acknowledgements': json.loads(ack.read_text('utf8')) if ack.is_file() else []})
    rows.append({'report': str(path.relative_to(ROOT)), 'passed': result['passed'],
                 'error': result.get('error'), 'movies': movies})
out = {'apk_sha256': apk_sha, 'runs': rows,
       'interpretation': 'Movie events prove execution, ADB success only proves event enqueue. Historical failures lack runtime queue telemetry; their exact internal scheduling cannot be recovered.'}
(ROOT/'artifacts/saturn-command-evidence.json').write_text(json.dumps(out, indent=2)+'\n', encoding='utf8')
print(f'Saturn evidence: {len(rows)} completed runs, {sum(len(r["movies"]) for r in rows)} first-connection movies')
