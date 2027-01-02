#!/usr/bin/env python3
"""Run the pinned Angrylion worker, VI and state regression tests on ARM64."""
import argparse
import importlib.util
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parent.parent
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--serial', required=True)
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
spec = importlib.util.spec_from_file_location('netplay', ROOT/'scripts/test-android-netplay.py')
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)
a.adb = ROOT/'tools/android-sdk/platform-tools/adb.exe'
a.package = 'org.mednafen.vulkan'
adb = r.Adb(a)
a.output.mkdir(parents=True, exist_ok=False)
build = ROOT/'build/android/arm64-v8a'
core = build/'n64-core'
manifest = json.loads((ROOT/'android/cmake/n64-manifest.json').read_text())
cc = ROOT/'tools/android-sdk/ndk/27.3.13750724/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
results = []
for name in ('angrylion_workers_test', 'angrylion_vi_workers_test', 'angrylion_state_test'):
    binary = a.output/name
    cmd = [str(cc), '--target=aarch64-linux-android28', '-O2', '-fno-fast-math',
           '-ffp-contract=off', '-fwrapv', '-o', str(binary),
           str(core/'tools'/f'{name}.c'), str(build/'libparallel_n64.a'), '-lm', '-llog']
    for include in manifest['includes']:
        cmd += ['-I', str(core/include)]
    cmd += ['-I', str(core/'mupen64plus-video-angrylion')]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (a.output/f'{name}-build.log').write_bytes(proc.stdout)
    if proc.returncode:
        raise RuntimeError(f'{name} build failed; see build log')
    remote = '/data/local/tmp/mednafen-'+name
    adb.run('push', str(binary), remote)
    adb.shell('chmod', '755', remote)
    output = adb.shell(remote).decode(errors='replace')
    (a.output/f'{name}.txt').write_text(output)
    results.append({'test': name, 'passed': True, 'output': output})
    print(output.strip(), flush=True)
(a.output/'result.json').write_text(json.dumps({'passed': True, 'tests': results}, indent=2))
