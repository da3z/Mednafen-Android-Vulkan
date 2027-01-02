"""Collect completed real-server results; keep failures visible alongside passes."""
from pathlib import Path
import argparse
import json
import hashlib

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--serial', help='Restrict the entire summary to one Android device')
args = parser.parse_args()
apk = ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk'
current_apk = hashlib.sha256(apk.read_bytes()).hexdigest()
reports = {}
for path in (ROOT/'artifacts/netplay').rglob('result.json'):
    report = json.loads(path.read_text(encoding='utf8'))
    if 'module' not in report or 'finished' not in report:
        continue
    if args.serial and report.get('serial') != args.serial:
        continue
    case = report['module']
    if case in ('pce', 'pce_fast') and Path(report['game']).suffix.lower() in ('.cue', '.m3u'):
        case += '_cd'
    reports.setdefault(case, []).append((path, report))
rows = []
for case, candidates in sorted(reports.items()):
    current = [(p, r) for p, r in candidates if r.get('installed_apk_sha256') == current_apk]
    selected = current or candidates
    full = [(p, r) for p, r in selected if r.get('passed') and
            {o['order'] for o in r['orders']} == {'stock-first', 'android-first'}]
    path, report = max(full or selected, key=lambda pair: pair[1]['finished'])
    rows.append({'case': case, 'passed': bool(full), 'report': str(path.relative_to(ROOT)),
                 'shared_input_records': sum(c['shared_input_records'] for o in report['orders']
                                             for c in o['connections']),
                 'sessions': sum(len(o['connections']) for o in report['orders']),
                 'error': report.get('error'), 'runs': len(candidates),
                 'installed_apk_sha256': report.get('installed_apk_sha256'),
                 'serial': report.get('serial'), 'abi': report.get('abi'),
                 'model': report.get('model'), 'display': report.get('display'),
                 'matches_current_apk': report.get('installed_apk_sha256') == current_apk})
target = ROOT/'artifacts/netplay/latest-summary.json'
target.write_text(json.dumps(rows, indent=2)+'\n', encoding='utf8')
if args.serial:
    (target.parent/f'latest-summary-{args.serial}.json').write_text(
        json.dumps(rows, indent=2)+'\n', encoding='utf8')
for row in rows:
    print(f'{row["case"]:12} {"PASS" if row["passed"] else "UNCONFIRMED":12} '
          f'{"current APK" if row["matches_current_apk"] else "historical APK":14} '
          f'{row["sessions"]} sessions, {row["shared_input_records"]} records: {row["report"]}')
