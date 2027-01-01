"""Remove device identifiers and unrelated system diagnostics before publication.

Changes reports, README examples and test references, never emulator binaries,
game states, recordings, third-party copyright notices or license files.
"""
from pathlib import Path
import argparse
import collections
import json
import re

ROOT = Path(__file__).resolve().parents[1]
TEXT = {'.md', '.py', '.ps1', '.txt', '.json', '.cfg', '.log', '.xml', '.ini', '.csv'}
USER_PATH = re.compile(r'''(?i)(?:[A-Z]:[\\/]+Users[\\/]+[^\\/\s"']+|<USER_HOME>/\s"']+)''')
PRIVATE_IP = re.compile(r'\b(?:192\.168\.\d{1,3}\.\d{1,3}|10\.\d{1,3}\.\d{1,3}\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})\b')
MAC = re.compile(r'(?i)\b(?:[0-9a-f]{2}:){5}[0-9a-f]{2}\b')
EMAIL = re.compile(r'\b[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b')
SECRET = re.compile(r'(?:github_pat_[A-Za-z0-9_]{20,}|gh[pousr]_[A-Za-z0-9]{20,}|sk-[A-Za-z0-9_-]{25,}|-----BEGIN (?:RSA |OPENSSH |EC )?PRIVATE KEY-----)')
NOTE = '[PUBLIC COPY: unrelated system diagnostics removed for privacy.]\n'
RAW = {'logcat.txt', 'activity-displays.txt', 'activity.txt', 'returned-activity.txt', 'audio-system.txt'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true', help='Apply redactions; otherwise report counts only')
    args = parser.parse_args()
    paths = sorted(set(p for folder in ('artifacts', 'scripts') for p in (ROOT/folder).rglob('*')
                       if p.is_file() and p.suffix.lower() in TEXT and '__pycache__' not in p.parts)
                   | set(ROOT.glob('README*.md')))
    devices = {}
    for p in paths:
        if p.suffix != '.json':
            continue
        text = p.read_text(encoding='utf8', errors='replace')
        for serial in re.findall(r'"serial"\s*:\s*"([^"\n]+)"', text):
            if re.fullmatch(r'[0-9a-fA-F]{8,}', serial):
                devices[serial] = ('android12-device' if re.search(r'"android_api"\s*:\s*"31"', text)
                                   or 'android12' in str(p).lower() else 'android16-device')
    display_ids = set()
    for p in paths:
        if p.suffix == '.py' or p.name.startswith('README'):
            text = p.read_text(encoding='utf8', errors='replace')
            display_ids.update(re.findall(r'(?:--capture-display\s+|[\'"]-d[\'"]\s*,\s*[\'"])(\d{12,})', text))
    changed = collections.Counter()
    field_redactions = collections.Counter()
    errors = []
    root_forms = {str(ROOT), ROOT.as_posix(), json.dumps(str(ROOT))[1:-1]}
    rename_map = {}
    for p in paths:
        name = p.name
        for serial, label in devices.items():
            name = name.replace(serial, label)
        if name != p.name:
            rename_map[p] = p.with_name(name)
    for p in paths:
        original = p.read_text(encoding='utf8', errors='replace')
        text = original
        in_reports = p.is_relative_to(ROOT/'artifacts')
        if in_reports and p.name in RAW and text.strip():
            text = NOTE
        elif in_reports and p.name == 'android-properties.txt':
            keys = {'ro.build.version.sdk', 'ro.build.version.release', 'ro.product.cpu.abi', 'ro.product.model'}
            text = NOTE + ''.join(line+'\n' for line in text.splitlines()
                                  if (m := re.match(r'\[([^]]+)\]:', line)) and m.group(1) in keys)
        elif in_reports and 'audio-flinger' in p.name and NOTE.strip() not in text:
            clients = re.findall(r'^\s*(\d+)\s+(\d+)\s+org\.mednafen\.vulkan\s*$', text, re.M)
            lines = text.splitlines()
            selected = [line for line in lines if 'org.mednafen.vulkan' in line or
                        any(re.search(r'\byes\s+'+pid+r'/\s*'+uid+r'\b', line) for pid, uid in clients)]
            text = NOTE + '\n'.join(selected) + '\n'
        for old, new in rename_map.items():
            text = text.replace(old.name, new.name)
        for serial, label in devices.items():
            text = text.replace(serial, label)
        for value in display_ids:
            text = text.replace(value, '<CAPTURE_DISPLAY_ID>')
        text, n = USER_PATH.subn('<USER_HOME>', text)
        field_redactions['user_paths'] += n
        if in_reports:
            for form in sorted(root_forms, key=len, reverse=True):
                for sep in ('\\\\', '\\', '/'):
                    text = text.replace(form+sep, '')
                text = text.replace(form, '<PROJECT_ROOT>')
            for pattern, label, key in ((PRIVATE_IP, '<PRIVATE_IP>', 'private_addresses'),
                                        (MAC, '<MAC_ADDRESS>', 'mac_addresses'),
                                        (EMAIL, '<EMAIL>', 'email_addresses')):
                text, n = pattern.subn(label, text)
                field_redactions[key] += n
            text = re.sub(r'(?im)^(netplay\.(?:password|gamekey)\s+)\S.*$', r'\1<REDACTED>', text)
        if SECRET.search(text):
            errors.append(p.relative_to(ROOT).as_posix())
        if text != original:
            # Ensure redaction did not break JSON or executable Python syntax.
            if p.suffix == '.json':
                json.loads(text)
            if p.suffix == '.py':
                compile(text, str(p), 'exec')
            changed['reports' if in_reports else 'docs_and_scripts'] += 1
            if args.apply:
                p.write_text(text, encoding='utf8')
    if errors:
        raise RuntimeError('Potential secret requires manual removal in: '+', '.join(errors))
    if args.apply:
        for old, new in rename_map.items():
            if new.exists():
                raise RuntimeError('Refusing to replace existing file: '+str(new.relative_to(ROOT)))
            old.rename(new)
    report = {'applied':args.apply, 'files_scanned':len(paths), 'files_changed':dict(changed),
              'device_identifiers_replaced':len(devices), 'display_identifiers_replaced':len(display_ids),
              'files_renamed':len(rename_map), 'field_redactions':dict(field_redactions),
              'secret_patterns_remaining':len(errors),
              'notes':['System dumps reduced to public excerpts; full raw system logs are no longer retained.',
                       'Results and APK/state/movie hashes are unchanged; report text and paths are sanitized.',
                       'Author credits and third-party license notices are outside the redaction scope.']}
    if args.apply:
        (ROOT/'artifacts/PUBLICATION-PRIVACY-AUDIT.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
    print(json.dumps(report,indent=2))


if __name__ == '__main__':
    main()
