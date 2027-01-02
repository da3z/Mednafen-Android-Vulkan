# Android 16 test runtime

Current test target: physical Retroid Pocket Duo, ADB `android16-device`.
Android16/API36, native arm64-v8a, SoC CQ7790S, Adreno722 Vulkan1.3.284.
Only upper logical display0, physical<CAPTURE_DISPLAY_ID>, landscape1920×1080.
Second display2 is unused. Aspect is preserved, landscape locked without sensor.
Runners require explicit `--serial android16-device --display 0`;
smoke additionally uses `--capture-display <CAPTURE_DISPLAY_ID>`.

Current evidence: `smoke/retroid-arm64-final/result.json`,
`netplay/retroid-arm64-final/result.json`; completed counts and APK hash
are in `ANDROID-VALIDATION-RU.md`.

## Historical emulator environment (not current ARM64 validation)

Previous test target: `emulator-5558`, AVD `MednafenVulkan36`.
The user limited further work to Android 16; earlier runtimes are out of scope.

- Android 16 / API 36, official AOSP default x86_64 image, revision 2.
- Image archive: `x86_64-36_r02.zip`.
- Official SHA-1: `829c076e8ff448a336097ae25a355b495ba36e2c`.
- Verified archive SHA-256: `e1b9d9fb665001ef27b16e57d8762a2d54aec6bff617e17506edb8676667b9da`.
- Google repository and installed image metadata: `tools/android-modern-system-image.json`.
- Project-local emulator 37.3.10, WHPX acceleration, SwiftShader Vulkan.
- Display 800x600; no emulator window; logs in `logs/android-modern-emulator.*.log`.
- Launch: `& ./scripts/start-modern-emulator.ps1 -Port 5558`.
- Test tools default to `emulator-5558`.

APK contains arm64-v8a and x86_64. The historical emulator evidence below
covers x86_64 only and is excluded from the current Retroid summary.

## ARM64 environment attempts

The official Android 16 ARM64 default image was installed locally and its
published SHA-1 verified: `62ad6714df790f89c8a8ad32552ffe20bb16fe87`.
`scripts/start-modern-arm64-emulator.ps1` retains the experimental launcher.
TCG `virt`/GICv3/CPU max attempts stopped around graphics HAL initialization;
the `ranchu` alternative reached init but repeatedly restarted Android services
and ADB remained offline. A serial-console probe did not produce a working
shell. The ARM64 emulator process was stopped. The APK was never launched
in this environment, so these attempts establish neither success nor a defect
in the ARM64 port. Another emulator or physical ARM64 Android 16 device is
needed for runtime and network compatibility validation.

Diagnostic logs: `logs/arm64-cpu-max-attempt1.stdout.log`,
`logs/arm64-cpu-max-attempt2.stdout.log`,
`logs/arm64-modern-emulator.stdout.log`,
`logs/arm64-modern-emulator.stderr.log`, `logs/arm64-shell-probe-2.txt`.

The historical APK smoke evidence is in `artifacts/smoke/20261231-162415`
(all 14 cases passing).
Each passing case created the Vulkan swapchain with no video driver option,
ran a supplied game, produced a screenshot and F5 save, and finished native main.
ROM/BIOS are not packaged in the APK.

Netplay uses the unchanged official Windows 1.32.1 OpenGL client and
`gs.emu-land.net:4046`. See each timestamped result in `artifacts/netplay`;
smoke success alone is not a netplay compatibility result.

Earlier Android 11 memory-mapping experiments are retained in
`artifacts/vulkan-memory-diagnostic.md` as historical diagnostics only.
