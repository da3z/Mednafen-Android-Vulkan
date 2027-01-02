# Mednafen Vulkan for Android

[![English](https://img.shields.io/badge/Language-English-0969da)](README.md)
[![Русский](https://img.shields.io/badge/Язык-Русский-555555)](README.ru.md)

An Android port of **Mednafen 1.32.1** with Vulkan rendering, a native frontend based on Mednaffe 0.9.3, and RetroArch Slang shader support.

**Nintendo 64 now works through the integrated ParaLLEl-N64 core.** Gameplay, sound, on-screen controls, THPS2 career saving/loading and two-player netplay were tested on Retroid Pocket Duo running Android 16. N64 netplay requires the matching Windows Vulkan/N64 fork; official Mednafen 1.32.1 has no N64 core. Compatibility depends on the game and device; see the [N64 validation report](artifacts/n64-current-validation.json).

The project aims to preserve netplay compatibility with **unmodified Mednafen 1.32.1 for Windows**. Vulkan is the default video driver. The game runs in landscape orientation with its aspect ratio preserved.

This is an unofficial port. BIOS files, games, and ready-to-use shader packs are not included in the APK or source distribution.

## Requirements

| Component | Requirement |
| --- | --- |
| Android | Android 9 / API 28 or newer, as configured by the build |
| CPU | ARM64 (`arm64-v8a`), with a 64-bit Android installation |
| Graphics | Vulkan 1.0; Vulkan 1.1 when using Slang shaders |
| Files | Your own game images and any BIOS files required by the selected core |

The current APK has been tested on physical **Android 12 and Android 16** devices. Android 9–11 and 13–15 have not been tested. The minimum API level does not guarantee compatibility with every device or graphics driver.

## Installation and first launch

1. Install `1.32.1.apk` from the project distribution.
2. Open **Mednafen Vulkan** and grant the file access requested by the application.
3. Add your BIOS files and games to the directories below.
4. Open **Game List**, refresh the list, select a game, and press **Launch**.

The application detects the device's shared storage location through the Android API and creates:

```text
Mednafen/
├── firmware/       BIOS files supplied by the user
├── roms/           Default game directory
├── shaders/        Optional Slang presets and their dependencies
└── mednafen.cfg    User configuration
```

A common location is `/storage/emulated/0/Mednafen`, but the path is detected rather than hardcoded. Additional game directories can be added using **Game folders…**. Keep CUE/BIN files together and preserve the relative paths inside CUE files.

The entire application interface is in English, including dialogs, in-game menus and offline license information. The app uses English widget labels regardless of the device language.

## Frontend and controls

- **Game List**, **Global Settings**, **Systems**, and **Logs** organize game launching and configuration.
- A black theme is selected by default. A light theme is available under **Global Settings → Appearance**.
- **Back** opens the in-game menu without pausing emulation, including during netplay.
- **Save state** and **Load state** each have an independent slot selector (0–9); both selections survive application restarts.
- **Configure controls** in that menu closes it and invokes Mednafen's **Alt+Shift+1** input setup for the first virtual port. Follow the on-screen prompts with your connected or built-in gamepad.
- Sound is enabled. Application volume and Android media volume are separate settings.

On Retroid Pocket Duo, the port was tested on the upper screen only; the second screen is not used.

### On-screen gamepad

Enable the on-screen gamepad in the **Back** menu and adjust its opacity with the visibility slider. It is **off by default**. Enabled state and opacity are saved separately for each core and survive application restarts.

Console-specific layouts use Clean Outline where available and Flat for the remaining supported consoles. N64 uses the Named N64 layout with an analog stick, D-pad and independent C buttons. RetroArch, menu, and Back buttons have been removed from the layouts. Apple II currently has no on-screen gamepad.

The PlayStation layout has a **Hide sticks / Show sticks** button. Analog axes require a DualShock virtual controller selected in the PSX settings. Hiding the sticks also hides L3/R3; the choice is saved.

## Slang shaders

Shader execution is provided by **librashader 0.12.0**. Shader packs must be installed by the user.

Copy the contents of a compatible RetroArch `shaders_slang` collection into `Mednafen/shaders`, preserving its directory structure. Presets may depend on other presets, `.slang` source files, includes, and LUT textures: copying a single `.slangp` file is usually insufficient.

For example:

```text
Mednafen/shaders/
└── crt/
    ├── crt-guest-advanced.slangp
    └── shaders/
        └── guest/
            └── advanced/
                └── …
```

Before launching a game, open **Systems → selected core → Vulkan / RetroArch Slang** and choose a `.slangp` preset. The selection is saved separately for each core. Choose **Disable** in the picker to remove it.

**Shaders can only be selected, enabled, or disabled before a game starts.** Changes during emulation are blocked. Rendering is applied after the core produces a frame; the OSD is drawn over the filtered image. Shader errors are available in **Logs**.

`crt-guest-advanced` has been tested on NES, PlayStation, and Saturn. This does not imply that every RetroArch preset or GPU is compatible.

## Nintendo 64 (preview)

Android N64 uses a longer default SDL audio period (1024 samples at 48 kHz) to tolerate scheduling delays. This adds about 16 ms to reported audio latency compared with the previous default; it does not speed up emulation or change emulated timing. An explicit `sound.period_time` overrides this default. Experimental Cxd4 NEON is disabled by default pending complete netplay validation.

The ARM64 build includes ParaLLEl-N64 from the supplied updated Windows N64 fork. The fixed profile uses **Cached Interpreter + ParaLLEl-RSP + ParaLLEl-RDP 1×**, full VI filtering and dithering, 8 MiB Expansion Pak, 5% stick deadzone, no overclock and four Memory Paks. ParaLLEl-RDP uses Vulkan; its native-resolution output also supports the frontend shader pipeline.

Android confines N64 execution to all available performance CPU cores selected at game startup (five on the tested Retroid, including its 2.6 and 2.2 GHz cores). CPU emulation remains sequential; the RSP and Vulkan renderer follow the upstream implementation. This local scheduling policy does not change the network profile or saved state. The Android UI permits only window scale and shader selection for N64.

N64 requires the matching Windows N64 fork with room ABI 3; official Mednafen 1.32.1 has no N64 core. The current APK passed MK4 netplay in both host roles with reconnects, and THPS2 two-player Trick Attack with flip inputs in both host roles. Independent states and synchronized input recordings matched. A THPS2 career was saved to Memory Pak and loaded after a game power cycle. See [current validation](artifacts/n64-current-validation.json) for build scope and limitations. Earlier performance and compatibility reports apply only to their recorded builds. The integration retains old battery save files and tries the previous profile identifiers when no current save exists; old snapshots should not be assumed compatible.

## Netplay

Use **Mednafen 1.32.1** on both peers, matching game images, and matching BIOS files where required. Configure the server, nickname, game key, and other netplay options in the frontend. Enable netplay in the launch dialog, or use the in-game network console.

The server used for interoperability tests is:

```text
Host: gs.emu-land.net
Port: 4046
```

For the original cores, the Windows reference client is the original, unmodified Mednafen 1.32.1 using OpenGL. No Windows modifications or Vulkan support are required. Compatibility changes are confined to this port.

Validation compares independent emulator states and recorded inputs, rather than relying only on a successful connection. An earlier frontend build passed NES and PSX netplay tests with Slang and Android audio enabled, both connection orders, reconnects, save/load operations, and the in-game menu open.

That earlier APK also passed a dedicated NES test on Retroid Pocket Duo (Android 16, upper display, Vulkan, audio enabled) with the netplay text dialog and Android keyboard kept open. Both connection orders and reconnects passed against original Windows Mednafen 1.32.1: four matching independent state pairs and 9,754 shared input records. In each keyboard probe, about 8.85 seconds of emulation advanced during about 8.84 seconds of real time. No APK change was needed. [Test results](artifacts/netplay/console-ime-retroid-final-v2/result.json).

| Physical device | Local checks | Netplay checks |
| --- | --- | --- |
| M2102J20SG, Android 12, Adreno 640 | NES / PSX / Saturn, with and without CRT Slang; frontend and touch controls | NES / PSX: 8 connections, 12,439 matching input records, 8 independent state comparisons |
| Retroid Pocket Duo, Android 16 | NES / PSX / Saturn, with and without CRT Slang; frontend and overlays | NES / PSX: both connection orders and reconnects |

Reports: [Android 12](artifacts/ANDROID12-VALIDATION-RU.md), [Slang and Android 16](artifacts/SHADERS-VALIDATION-RU.md). Reports are currently in Russian. Earlier full-core test reports retain their original APK hashes and should not be interpreted as fresh tests of the current APK.

## Building on Windows

Required host tools: **Python 3.12 or newer, CMake 3.22 or newer, Ninja, a JDK, and MSVC Build Tools**. Run the build in an **x64 Native Tools / Developer PowerShell** environment. Rust is installed locally by the librashader build script when needed.

The source distribution includes the required library sources under `tools/deps`. The bootstrap script downloads the Android tools and other dependencies into the project directory.

```powershell
python tools/bootstrap.py
& ./android/build-librashader.ps1 -Abi arm64-v8a
& ./android/build-native.ps1 -Abi arm64-v8a
& ./android/build-apk.ps1 -Abi arm64-v8a
```

Output: `artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk`. The distributed `1.32.1.apk` is a copy of that APK. The build uses a local debug signing key.

Main dependencies: NDK r27d, Android SDK 35 / Build Tools 35.0.0, SDL 2.32.10, FLAC 1.5.0, zlib 1.3.1, GNU libiconv 1.18, and librashader 0.12.0. Build scripts also support `x86_64` for development; the phone APK is ARM64.

For build internals and test commands, see [the technical guide](README-ANDROID-RU.md). Test scripts require separately supplied ROMs and BIOS files and an authorized Android device.

## Source layout

| Directory | Contents |
| --- | --- |
| `source/mednafen` | Mednafen cores, Vulkan backend, and Android integration |
| `android` | Frontend, SDL activity integration, resources, and build scripts |
| `mednaffe-0.9.3` | Mednaffe sources used as the frontend reference |
| `gamepads` | Original overlay configurations and images |
| `tools/deps` | Third-party library sources |
| `scripts` | Asset generation, validation, testing, and packaging |
| `artifacts` | Build outputs and validation reports |

To create a source archive and a combined source/APK ZIP in the project root:

```powershell
python scripts/package-android-source.py
python scripts/validate-source-package.py
python scripts/package-android-delivery.py
```

The distribution excludes ROMs, BIOS files, ready-to-use Slang presets, and shader test assets. Rendering implementation sources remain included so the application can be rebuilt.

## Credits and licenses

- [Mednafen](https://mednafen.github.io/) — emulator and cores, GNU GPLv2; see [COPYING](source/mednafen/COPYING) and the notices in individual files.
- [Mednaffe](https://github.com/AmatCoder/mednaffe) by AmatCoder — frontend reference, GPL-3.0-or-later; see [COPYING](mednaffe-0.9.3/COPYING).
- **Nintendo 64 support was added using ParaLLEl-N64**, integrated from the supplied Windows Vulkan/N64 fork. Credits belong to the [Libretro ParaLLEl-N64](https://git.libretro.com/libretro/parallel-n64), [Parallel Launcher fork](https://gitlab.com/parallel-launcher/parallel-n64), Mupen64Plus and component contributors. The included upstream source snapshot is commit `8fde4dac03cdfbe9eac640e9fc3ed0e41987820f`; see [integration and source notice](licenses/ParaLLEl-N64.txt).
  - Mupen64Plus-Core: **GNU GPLv2**, with additional notices for its bundled dependencies retained in `mupen64plus-core/LICENSES` inside the [complete upstream source archive](source/mednafen/src/n64/parallel-n64.tar.xz).
  - ParaLLEl-RSP by Hans-Kristian Arntzen: **MIT OR LGPLv3**; see [license notice](licenses/parallel-n64/mupen64plus-rsp-paraLLEl/LICENSE), [MIT](licenses/parallel-n64/mupen64plus-rsp-paraLLEl/LICENSE.MIT) and [LGPLv3](licenses/parallel-n64/mupen64plus-rsp-paraLLEl/LICENSE.LESSER). Its GNU Lightning dependency has its own **GPLv3 OR LGPLv3** licensing; see the [included license files](licenses/parallel-n64/mupen64plus-rsp-paraLLEl/lightning).
  - ParaLLEl-RDP by Themaister (Hans-Kristian Arntzen): **MIT**; see [LICENSE](licenses/parallel-n64/mupen64plus-video-paraLLEl/parallel-rdp/LICENSE).
  - Other components retained in the upstream sources keep their own licenses, including Cxd4 (**CC0-1.0**) and gles2n64 (**LGPLv3**). These notices do not imply that every bundled plugin is enabled in the fixed Android profile. Original copyright and license files are preserved; ParaLLEl-N64 is not covered by a single blanket license.
- [librashader](https://github.com/SnowflakePowered/librashader) — Slang runtime, MPL-2.0 OR GPL-3.0-only.
- [Libretro/RetroArch common-overlays](https://github.com/libretro/common-overlays) — gamepad overlays by the Libretro team and individual contributors, **CC-BY-4.0**; see [attribution and adaptations](gamepads/NOTICE.md) and [COPYING](gamepads/COPYING).
- SDL, FLAC, zlib, and GNU libiconv retain their respective licenses and copyright notices.

Component license texts are preserved in the source tree and included in the APK under `assets/licenses`. See the [Mednafen documentation](https://mednafen.github.io/documentation/) for BIOS requirements, core settings, and netplay commands.

## Development tools

All work on this port was carried out using **GPT 6.3 Astra** and **GPT 6.1 Sol**, as reported by the project maintainer. Upstream components retain their original authorship and licenses.

Public reports are sanitized: device identifiers and personal paths are removed, and unrelated system dumps are replaced with public excerpts. Historical test hashes and results are retained. The distributed APK updates the frontend to English, adds offline license information and the original Mednafen launcher icon. Native emulator libraries and pre-existing assets are unchanged. See [packaging verification](artifacts/apk-frontend-update.json) and [Retroid UI verification](artifacts/about-license-ui/result.json). These packaging and UI checks are separate from the dedicated NES console/keyboard netplay test described above. Open **Help → License texts** to read the bundled licenses offline.
