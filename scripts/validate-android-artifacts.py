"""Validate packaged ELF libraries and the installed APK without launching games."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def elf(data, machine, expected_exports):
    assert data[:6] == b'\x7fELF\x02\x01', 'Expected little-endian ELF64'
    assert struct.unpack_from('<H', data, 18)[0] == machine, 'Wrong ELF machine'
    phoff, shoff = struct.unpack_from('<QQ', data, 32)
    phsize, phnum, shsize, shnum = struct.unpack_from('<HHHH', data, 54)
    alignments = [struct.unpack_from('<Q', data, phoff+i*phsize+48)[0]
                  for i in range(phnum) if struct.unpack_from('<I', data, phoff+i*phsize)[0] == 1]
    assert alignments and min(alignments) >= 16384, 'ELF LOAD alignment below 16 KiB'
    sections = [struct.unpack_from('<IIQQQQIIQQ', data, shoff+i*shsize) for i in range(shnum)]
    needed, exports = [], set()
    for section in sections:
        kind, offset, size, link, entry = section[1], section[4], section[5], section[6], section[9]
        if kind not in (6, 11):
            continue
        strings = sections[link]
        def name(index):
            start = strings[4] + index
            return data[start:data.index(0, start)].decode('utf8')
        for pos in range(offset, offset+size, entry):
            if kind == 6:
                tag, value = struct.unpack_from('<qQ', data, pos)
                if tag == 1:
                    needed.append(name(value))
            else:
                index, info, visibility, defined = struct.unpack_from('<IBBH', data, pos)
                if defined and info >> 4 in (1, 2):
                    exports.add(name(index))
    assert set(expected_exports) <= exports, 'Missing native exports'
    assert all('/' not in item and ':' not in item for item in needed), 'Nonportable ELF dependency path'
    return {'bytes': len(data), 'sha256': sha(data), 'load_alignments': alignments,
            'needed': needed, 'exports_verified': expected_exports}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', default='emulator-5558')
    args = parser.parse_args()
    apk = ROOT/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk'
    digest = sha(apk.read_bytes())
    result = {'ndk': '27.3.13750724', 'api': 28, 'sdl_hidapi': True,
              'apk_sha256': digest, 'abis': {}}
    with zipfile.ZipFile(apk) as archive:
        assert archive.testzip() is None, 'APK CRC failure'
        packaged_abis = {name.split('/')[1] for name in archive.namelist() if name.startswith('lib/')}
        assert 'arm64-v8a' in packaged_abis
        for abi in sorted(packaged_abis):
            machine = {'arm64-v8a':183,'x86_64':62}[abi]
            result['abis'][abi] = {}
            for library in ('libmain.so', 'libSDL2.so', 'libc++_shared.so', 'liblibrashader_capi.so'):
                data = archive.read(f'lib/{abi}/{library}')
                assert data == (ROOT/'android/app/src/main/jniLibs'/abi/library).read_bytes(), 'Stale APK library'
                required = (['SDL_main', 'Java_org_mednafen_vulkan_MednafenActivity_nativeCommand',
                             'Java_org_mednafen_vulkan_MednafenActivity_nativeGamepadInfo',
                             'Java_org_mednafen_vulkan_MednafenActivity_nativeTouch']
                            if library == 'libmain.so' else
                            ['Java_org_libsdl_app_HIDDeviceManager_HIDDeviceRegisterCallback',
                             'Java_org_libsdl_app_HIDDeviceManager_HIDDeviceReleaseCallback']
                            if library == 'libSDL2.so' else
                            ['libra_preset_create', 'libra_vk_filter_chain_create', 'libra_vk_filter_chain_frame']
                            if library == 'liblibrashader_capi.so' else [])
                result['abis'][abi][library] = elf(data, machine, required)
    (ROOT/'artifacts/native-validation.json').write_text(json.dumps(result, indent=2)+'\n')
    prefix = [str(ROOT/'tools/android-sdk/platform-tools/adb.exe'), '-s', args.serial, 'shell']
    def shell(*command):
        return subprocess.check_output(prefix+list(command), timeout=30).decode().strip()
    installed = shell('pm', 'path', 'org.mednafen.vulkan').removeprefix('package:')
    installed_sha = shell('sha256sum', installed).split()[0]
    assert installed_sha == digest, 'Installed APK differs from artifact'
    installed_audit = {'serial': args.serial, 'installed_apk': installed,
                       'installed_sha256': installed_sha, 'artifact_sha256': digest,
                       'android_api': shell('getprop', 'ro.build.version.sdk'), 'passed': True}
    (ROOT/'artifacts/installed-apk-audit.json').write_text(json.dumps(installed_audit, indent=2)+'\n')
    apk.with_suffix('.apk.sha256').write_text(f'{digest}  {apk.name}\n', encoding='ascii')
    print(f'PASS: {sorted(packaged_abis)}, packaged libraries, 16 KiB ELF LOAD alignment, native exports, installed APK {digest}')


if __name__ == '__main__':
    main()
