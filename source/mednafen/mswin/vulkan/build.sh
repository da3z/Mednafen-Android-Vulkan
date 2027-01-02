#!/usr/bin/env bash
# Mednafen - Multi-system Emulator. GPL-2.0-or-later.
# Build in a fresh MSYS2 MINGW64 directory. Never overwrite a portable install.
set -euo pipefail
if [[ $# != 3 || ${MSYSTEM:-} != MINGW64 ]]; then
  echo "Usage (in MSYS2 MINGW64): bash $0 SDL2_DIR NEW_BUILD_DIR NEW_OUTPUT_DIR" >&2
  exit 1
fi
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../.." && pwd)
sdl=$(cd "$1" && pwd)
prefix=$sdl/x86_64-w64-mingw32
if [[ ! -x $prefix/bin/sdl2-config || ! -f $prefix/bin/SDL2.dll || ! -f $sdl/LICENSE.txt ]]; then
  echo 'Expected the extracted SDL2-devel MinGW archive.' >&2
  exit 1
fi
if [[ -e $2 || -e $3 ]]; then
  echo 'Use new directories for the build and the portable package.' >&2
  exit 1
fi
mkdir -- "$2"
build=$(cd "$2" && pwd)
(
  cd "$build"
  CPPFLAGS='-DUNICODE=1 -D_UNICODE=1' CFLAGS=-O2 CXXFLAGS=-O2 \
    LDFLAGS='-static-libgcc -static-libstdc++' \
    bash "$src/configure" --build=x86_64-w64-mingw32 --host=x86_64-w64-mingw32 \
      --with-sdl-prefix="$prefix" --disable-sdltest --enable-vulkan \
      --disable-alsa --disable-jack --disable-nls
  make -j"${JOBS:-4}" V=0
)
bash "$here/package.sh" "$build" "$sdl" "$3"
