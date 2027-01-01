#!/usr/bin/env bash
# Assemble a portable directory from an MSYS2 MINGW64 build and the official
# SDL2-devel MinGW archive. Use a fresh destination to preserve user data.
set -euo pipefail
if [[ $# != 3 || ${MSYSTEM:-} != MINGW64 ]]; then
  echo "Usage (in MSYS2 MINGW64): bash $0 BUILD_DIR SDL2_DIR NEW_OUTPUT_DIR" >&2
  exit 1
fi
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../.." && pwd)
build=$1
sdl=$2
out=$3
grep -qx '#define HAVE_VULKAN 1' "$build/include/config.h" || { echo 'Vulkan is not enabled.' >&2; exit 1; }
test -f "$build/src/mednafen.exe"
test -f "$sdl/x86_64-w64-mingw32/bin/SDL2.dll"
mkdir "$out"
mkdir "$out/Documentation" "$out/licenses" "$out/firmware"
strip -o "$out/mednafen-vulkan.exe" "$build/src/mednafen.exe"
windres -I "$src/src/drivers" -i "$here/launcher.rc" -O coff -o "$build/vulkan-launcher.o"
gcc -std=c11 -Wall -Wextra -Os -municode -mwindows -static-libgcc -s \
    "$here/launcher.c" "$build/vulkan-launcher.o" -o "$out/Vulkan.exe" -lcomdlg32
cp "$sdl/x86_64-w64-mingw32/bin/SDL2.dll" "$out/"
cp "$MINGW_PREFIX/bin/"{libFLAC,libiconv-2,libogg-0,libwinpthread-1,libz-1}.dll "$out/"
cp "$src/"{COPYING,AUTHORS,ChangeLog} "$here/README-RU.txt" "$out/"
cp "$src/Documentation/"*.{html,css,png,txt} "$out/Documentation/"
cp "$sdl/LICENSE.txt" "$out/licenses/SDL2.txt"
cp -R "$MINGW_PREFIX/share/licenses/"{flac,libiconv,libogg,libwinpthread,zlib,libgcc,libstdc++,crt,headers,vulkan-headers} "$out/licenses/"
printf '%s\n' 'video.driver vulkan' 'video.vkdevice -1' 'video.vkvsync 1' 'video.vkformat auto' \
    'netplay.host gs.emu-land.net' 'netplay.port 4046' > "$out/mednafen.cfg"
