#!/usr/bin/env python3
"""Compare supplied archives and track engine changes made by the Android port.

This checks source provenance and protocol declarations, not runtime netplay
compatibility. SHA-256 is used only as a file identity checksum.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import tarfile
import zipfile


def digest(data):
    return hashlib.sha256(data).hexdigest()


def archive_files(path):
    if path.suffix == '.zip':
        with zipfile.ZipFile(path) as archive:
            return {name.removeprefix('mednafen/'): archive.read(name)
                    for name in archive.namelist()
                    if name.startswith('mednafen/') and not name.endswith('/')}
    with tarfile.open(path) as archive:
        return {item.name.removeprefix('mednafen/'): archive.extractfile(item).read()
                for item in archive.getmembers() if item.isfile()}


def declarations(files):
    cpp = files['src/netplay.cpp'].decode('utf-8')
    hdr = files['src/netplay.h'].decode('utf-8')
    login = re.search(r'struct login_data_t\s*\{(.*?)\};', cpp, re.S).group(1)
    login = re.sub(r'//[^\n]*', '', login)
    login = re.sub(r'\s+', ' ', login).strip()
    commands = dict(re.findall(r'^#define\s+(MDFNNPCMD_\w+)\s+(\S+)', hdr, re.M))
    return {
        'login_declaration': login,
        'protocol_version': re.search(r'ld->protocol_version\s*=\s*(\d+)', cpp).group(1),
        'emulator_id': re.search(r'const char \*emu_id\s*=\s*([^;]+)', cpp).group(1),
        'commands': commands,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    project = args.project.resolve()
    original_path = project / 'mednafen-1.32.1.tar.xz'
    vulkan_path = project / 'Mednafen-Vulkan-1.32.1-netplay-source.zip'
    original = archive_files(original_path)
    vulkan = archive_files(vulkan_path)
    source = project / 'source/mednafen'
    changed = sorted(name for name in original.keys() & vulkan.keys()
                     if original[name] != vulkan[name])
    added = sorted(vulkan.keys() - original.keys())
    removed = sorted(original.keys() - vulkan.keys())
    port_changes = []
    for name, baseline in sorted(vulkan.items()):
        if not name.startswith('src/') or name.startswith('src/drivers/'):
            continue
        target = source / name
        if not target.is_file():
            port_changes.append({'path': name, 'status': 'missing'})
        elif target.read_bytes() != baseline:
            port_changes.append({'path': name, 'archive_sha256': digest(baseline),
                                 'port_sha256': digest(target.read_bytes())})
    orig_decl, vk_decl = declarations(original), declarations(vulkan)
    current = dict(vulkan)
    for name in ('src/netplay.cpp', 'src/netplay.h'):
        current[name] = (source / name).read_bytes()
    current_decl = declarations(current)
    report = {
        'scope': 'Static provenance and declaration audit only; no runtime compatibility claim.',
        'original_archive_sha256': digest(original_path.read_bytes()),
        'vulkan_archive_sha256': digest(vulkan_path.read_bytes()),
        'supplied_vulkan_changed_files': changed,
        'supplied_vulkan_added_files': added,
        'supplied_vulkan_removed_files': removed,
        'original_vs_supplied_protocol_declarations_identical': orig_decl == vk_decl,
        'supplied_vs_android_protocol_declarations_identical': vk_decl == current_decl,
        'protocol': current_decl,
        'android_engine_changes_from_supplied_archive': port_changes,
    }
    output = args.output or project / 'artifacts/netplay-source-audit.json'
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    print(f'Original versus supplied Vulkan: {len(changed)} changed, {len(added)} added, {len(removed)} removed files')
    print(f'Protocol declarations unchanged from original: {orig_decl == current_decl}')
    print(f'Android engine changes from supplied Vulkan: {len(port_changes)}')
    for item in port_changes:
        print(' ', item['path'])
    print(output)
    if orig_decl != current_decl:
        raise SystemExit('Protocol declarations changed; review before interoperability testing.')


if __name__ == '__main__':
    main()
