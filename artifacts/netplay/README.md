# Android / original Mednafen netplay verification

The runner is `scripts/test-android-netplay.py`. It is prepared for the debug APK
`org.mednafen.vulkan` and the untouched official Win64 1.32.1 executable in
`tools/official64`. It uses `gs.emu-land.net:4046` by default. The APK has been built and tested on Android 16/API 36 x86_64
(`emulator-5558`, the default serial). ARM64 is compiled but has no runtime proof.

Full suites currently passed: gb, gba, gg, md, nes, pce, pce_cd, pce_fast, pce_fast_cd, psx, sms, snes_faust, ss.
These 13/13 full suites match the current APK SHA-256 `3b06b75ec834f43932febef290dec4d8c8a905a3db30a0d1577d4314721ecac4`.
Historical APK passes pending repetition: нет.
Each full suite checks both entrant orders and rejoin (four sessions), with
independently captured matching running states. The inventory is
`latest-summary.json`; see `../ANDROID-VALIDATION-RU.md` for scope and limits.
Results cover supplied games on the physical Retroid Pocket Duo, Android 16
arm64-v8a, serial android16-device, upper display 0. Historical x86_64 runs
are excluded from this summary.

Example first full test, using only the user's local game and BIOS files:

```powershell
python -u scripts\test-android-netplay.py --apk artifacts\Mednafen-Vulkan-1.32.1-android-debug.apk --module nes --game 'roms\Mega Man (USA).nes' --server gs.emu-land.net --port 4046
```

Pass `--apk` to install the selected artifact before testing. Without this
option, the runner tests the already installed package. Default `--order both` checks each
peer as first entrant and joining peer. For diagnosing one order, use
`--order stock-first` or `--order android-first`. Each order contains a first
connection and a later rejoin.

The adapter imports the existing desktop `check-netplay.py` parser and validators:

- Checks official reference EXE and DLL SHA-256 values before starting; checks
  the EXE again at the end.
- Copies only supplied game and firmware files into the application sandbox
  with `run-as`, then verifies each SHA-256. Matching files are reused; even
  `--skip-push` requires their hashes to match. `assets.json` retains this proof.
- Launches separate fresh homes. Desktop uses the stock OpenGL driver. Android
  receives no video driver option in the arguments or initial config, so startup
  must select the new Vulkan default. It requires `Driver: Vulkan`, Vulkan device,
  and swapchain logs.
- Sends desktop input to the reference's own SDL window with the existing Win32
  helper. Android receives SDL key events or netplay console commands through
  its debug-only broadcast endpoint. The netplay protocol and emulator state
  serializers are not replaced by the test.
- Records real Mednafen movies on both clients before the guest joins. Requires
  byte-identical shared broadcast states and matching complete input records.
  Ignores only the existing validator's documented local timing/preview fields
  for independently timed F5 snapshots; shared states remain strict.
- Exercises sustained digital input from both peers, port swap, dupe, drop,
  take and take back. The validator requires the expected controller bits for
  multiple frames; idle peers cannot pass.
- Exercises independently saved F5 slots, stock-to-Android F7, Android-to-stock
  F7, reset, power cycle, ping, disconnect and reconnect.
- Independently captures matching running frames using offset F5 events, with a
  wider time range to accommodate ADB broadcast latency.

Outputs are retained under `artifacts/netplay/<timestamp>-<module>/`: JSON result,
ADB command history, desktop logs/movies/states, Android startup arguments,
stdout/stderr, logcat, movies and states. A failure records its traceback and
does not become a passing compatibility claim.
Each run/order has its own Android home. Logcat and crash buffers are cleared
before startup, and a new crash prevents a passing result.

Source/native `snes` has the original 1.32.1 network manual-state limitation, so
this full save/load suite uses `snes_faust`. Low-priority systems can be tested
when user-provided ROMs are available. CPU architecture coverage depends on the
actual connected device: the current emulator proves Android x86_64 only;
ARM64 interoperability requires an ARM64 Android runtime/device.

The matrix runner is `scripts/test-android-netplay-matrix.py`. Use only Android 16
for further work. The current APK coverage is listed above. A failed result must not be
treated as compatibility proof. Run `scripts/audit-netplay-evidence.py` on a
completed case directory to independently recheck its captured state files.
