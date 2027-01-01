"""Check public text privacy, syntax, English UI and preserved component licenses."""
from pathlib import Path
import collections
import hashlib
import json
import re
import runpy
import tarfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    sanitizer = runpy.run_path(str(ROOT/'scripts/sanitize-public-reports.py'))
    paths = set(ROOT.glob('README*.md')) | {
        p for folder in ('scripts', 'artifacts') for p in (ROOT/folder).rglob('*')
        if p.is_file() and p.suffix.lower() in sanitizer['TEXT'] and '__pycache__' not in p.parts}
    patterns = {name: sanitizer[key] for name, key in (
        ('private_ip', 'PRIVATE_IP'), ('mac', 'MAC'), ('email', 'EMAIL'), ('secret', 'SECRET'))}
    patterns['user_home'] = re.compile(r'(?i)[a-z]:[\\/]+Users[\\/]+[^\\/\s"\x27]+')
    patterns['raw_serial_field'] = re.compile(r'"serial"\s*:\s*"[0-9a-fA-F]{8,}"')
    findings = collections.Counter()
    parsed = compiled = 0
    for path in paths:
        text = path.read_text('utf8', errors='replace')
        for name, pattern in patterns.items():
            findings[name] += len(pattern.findall(text))
        if path.suffix == '.json':
            json.loads(text); parsed += 1
        if path.suffix == '.py':
            compile(text, str(path), 'exec'); compiled += 1
    assert not any(findings.values()), dict(findings)
    ui = list((ROOT/'android/src').rglob('*.java')) + list((ROOT/'android/assets').rglob('*.json'))
    assert not any(re.search('[\u0400-\u04ff]', p.read_text('utf8')) for p in ui)
    original_tar = ROOT/'mednafen-1.32.1.tar.xz'
    original_verified = False
    if original_tar.exists():
        with tarfile.open(original_tar) as archive:
            license_names = [n for n in archive.getnames() if n.endswith('/COPYING')]
            assert len(license_names) == 1
            assert archive.extractfile(license_names[0]).read() == (ROOT/'source/mednafen/COPYING').read_bytes()
            original_verified = True
    assert 'Version 3, 29 June 2007' in (ROOT/'mednaffe-0.9.3/COPYING').read_text('utf8')
    assert 'Attribution 4.0 International' in (ROOT/'gamepads/COPYING').read_text('utf8')
    with zipfile.ZipFile(ROOT/'artifacts/1.32.1.apk') as apk:
        assert apk.testzip() is None
        for name, path in [('Mednafen-COPYING', 'source/mednafen/COPYING'),
                           ('Mednaffe-COPYING', 'mednaffe-0.9.3/COPYING'),
                           ('common-overlays-COPYING', 'gamepads/COPYING'),
                           ('common-overlays-NOTICE.md', 'gamepads/NOTICE.md')]:
            assert apk.read('assets/licenses/'+name) == (ROOT/path).read_bytes()
    report = {'passed': True, 'public_text_files_scanned': len(paths),
              'remaining_sensitive_pattern_matches': dict(findings),
              'json_parsed': parsed, 'python_compiled': compiled,
              'english_ui_files_checked': len(ui), 'mednafen_original_copying_byte_identical': original_verified,
              'component_licenses_in_apk': True,
              'apk_sha256': hashlib.sha256((ROOT/'artifacts/1.32.1.apk').read_bytes()).hexdigest(),
              'scope': 'README files, test scripts and text reports. Public upstream author/license notices are preserved.'}
    (ROOT/'artifacts/publication-verification.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
