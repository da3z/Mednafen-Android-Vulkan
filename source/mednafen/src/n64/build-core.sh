#!/usr/bin/env bash
set -euo pipefail
source_dir=$1
build_dir=$2
cc=$3
cxx=$4
ar=$5
host_os=$6
mkdir -p "$build_dir"
tar -xJf "$source_dir/parallel-n64.tar.xz" -C "$build_dir"
cat "$source_dir/audio-state.inc" >> "$build_dir/mupen64plus-core/src/plugin/audio_libretro/audio_backend_libretro.c"
python_cmd=${PYTHON:-$(command -v python3 || command -v python || true)}
test -n "$python_cmd" || { echo "Python 3 is required to legalize the RDP shader bank." >&2; exit 1; }
"$python_cmd" "$source_dir/legalize-rdp-bank.py" "$build_dir"
"$python_cmd" "$source_dir/restore-vi-clock.py" "$build_dir"
platform=unix
case "$host_os" in *mingw*) platform=win ;; esac
cd "$build_dir"
# Changing renderer/RSP changes preprocessor flags in shared translation units.
find . -name "*.o" -delete
# All N64 code is in this archive. No external core DLL or RetroArch needed.
# Keep IEEE floating point and hardware integer wrapping, including under GCC 16.
# STATIC_LINKING upstream assumes RetroArch supplies these common helpers.
# Mednafen owns no libretro runtime, so include them in our private archive.
cat > mednafen-static.mk <<'MAKEFILE'
SOURCES_C = libretro-common/file/config_file.c libretro-common/file/config_file_userdata.c \
 libretro-common/vfs/vfs_implementation.c libretro-common/compat/compat_strl.c \
 libretro-common/compat/compat_snprintf.c libretro-common/compat/compat_strcasestr.c \
 libretro-common/compat/compat_posix_string.c libretro-common/compat/fopen_utf8.c \
 libretro-common/encodings/encoding_utf.c libretro-common/features/features_cpu.c \
 libretro-common/streams/file_stream.c libretro-common/lists/string_list.c \
 libretro-common/string/stdstring.c libretro-common/string/rstrtod.c \
 libretro-common/file/file_path.c libretro-common/file/file_path_io.c \
 libretro-common/file/retro_dirent.c libretro-common/time/rtime.c
include Makefile
MAKEFILE
make -f mednafen-static.mk -j"${N64_JOBS:-8}" platform="$platform" CC="$cc" CXX="$cxx" AR="$ar" \
  TARGET=libparallel-n64.a STATIC_LINKING=1 WITH_DYNAREC= \
  HAVE_VKR_D3D=0 HAVE_OPENGL=0 HAVE_PARALLEL=1 HAVE_PARALLEL_RSP=1 HAVE_THR_AL=1 \
  CPUOPTS='-O2 -DNDEBUG -fno-fast-math -ffp-contract=off -fwrapv' \
  GIT_VERSION=' 8fde4dac03cdfbe9eac640e9fc3ed0e41987820f' all
