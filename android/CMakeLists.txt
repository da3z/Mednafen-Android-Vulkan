cmake_minimum_required(VERSION 3.22)
project(MednafenVulkanAndroid VERSION 1.32.1 LANGUAGES C CXX)

if(NOT ANDROID)
  message(FATAL_ERROR "Use the Android NDK CMake toolchain; see build-native.ps1")
endif()
if(NOT ANDROID_ABI MATCHES "^(arm64-v8a|x86_64)$")
  message(FATAL_ERROR "This initial port supports arm64-v8a and x86_64")
endif()

get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(MEDNAFEN_SOURCE_DIR "${PROJECT_ROOT}/source/mednafen" CACHE PATH "Modified Mednafen release source")
set(DEPS_DIR "${PROJECT_ROOT}/tools/deps" CACHE PATH "Dependency source root")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
add_subdirectory("${DEPS_DIR}/SDL2-2.32.10" "${CMAKE_BINARY_DIR}/deps/sdl")

set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_CXXLIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(WITH_OGG OFF CACHE BOOL "" FORCE)
set(WITH_AVX OFF CACHE BOOL "" FORCE)
set(WITH_AVX2 OFF CACHE BOOL "" FORCE)
set(WITH_AVX512 OFF CACHE BOOL "" FORCE)
set(INSTALL_MANPAGES OFF CACHE BOOL "" FORCE)
add_subdirectory("${DEPS_DIR}/flac-1.5.0" "${CMAKE_BINARY_DIR}/deps/flac")

set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${DEPS_DIR}/zlib-1.3.1" "${CMAKE_BINARY_DIR}/deps/zlib")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Iconv.cmake")

find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_sources.py"
  --source "${MEDNAFEN_SOURCE_DIR}" --abi "${ANDROID_ABI}" --output "${CMAKE_BINARY_DIR}/mednafen-sources.cmake"
  COMMAND_ERROR_IS_FATAL ANY)
include("${CMAKE_BINARY_DIR}/mednafen-sources.cmake")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prepare_n64.py"
  --source "${MEDNAFEN_SOURCE_DIR}/src/n64" --output "${CMAKE_BINARY_DIR}"
  COMMAND_ERROR_IS_FATAL ANY)
include("${CMAKE_BINARY_DIR}/n64-sources.cmake")
add_library(parallel_n64 STATIC ${N64_SOURCES})
set_property(TARGET parallel_n64 PROPERTY CXX_STANDARD 17)
target_include_directories(parallel_n64 PRIVATE ${N64_INCLUDES})
target_include_directories(parallel_n64 PRIVATE "${CMAKE_BINARY_DIR}/n64-core/libretro/glsym/nogl")
target_compile_definitions(parallel_n64 PRIVATE ${N64_DEFINES}
  __LIBRETRO__ INLINE=inline NO_ASM
  GIT_VERSION=" 8fde4dac03cdfbe9eac640e9fc3ed0e41987820f")
target_compile_options(parallel_n64 PRIVATE -O2 -fcommon -fno-fast-math
  -ffp-contract=off -fwrapv -fvisibility=hidden -Wno-error=implicit-function-declaration)

option(MEDNAFEN_N64_EXPERIMENTAL_NEON "Enable experimental Cxd4 integer NEON path" OFF)
if(ANDROID_ABI STREQUAL "arm64-v8a" AND MEDNAFEN_N64_EXPERIMENTAL_NEON)
  # The pinned Cxd4 has integer SSE2 implementations and its own SSE2->NEON
  # adapter. Enable these only for that translation unit. ARM64 guarantees
  # NEON; retain strict floating-point behavior throughout the core.
  set_property(SOURCE "${CMAKE_BINARY_DIR}/n64-core/mupen64plus-rsp-cxd4/rsp.c"
    APPEND PROPERTY COMPILE_OPTIONS
    -include "${CMAKE_BINARY_DIR}/n64-core/mupen64plus-rsp-cxd4/sse2neon/SSE2NEON.h"
    -DARCH_MIN_SSE2=1 -DSSE2NEON=1)
endif()

if(ANDROID_ABI STREQUAL "x86_64")
  set(ARCH_X86 1)
  set(ARCH_X86_64 1)
endif()
set(CONFIG_INCLUDE "${CMAKE_BINARY_DIR}/generated/include")
file(MAKE_DIRECTORY "${CONFIG_INCLUDE}")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/config.h.in" "${CONFIG_INCLUDE}/config.h")

# The archives omit the POSIX include/mednafen -> ../src symlink.  A junction
# keeps headers live under Windows without requiring symlink privileges.
function(android_header_link name target)
 if(NOT EXISTS "${CONFIG_INCLUDE}/${name}")
  if(CMAKE_HOST_WIN32)
    file(TO_NATIVE_PATH "${CONFIG_INCLUDE}/${name}" include_link)
    file(TO_NATIVE_PATH "${target}" include_target)
    execute_process(COMMAND cmd /d /c mklink /J "${include_link}" "${include_target}" COMMAND_ERROR_IS_FATAL ANY)
  else()
    file(CREATE_LINK "${target}" "${CONFIG_INCLUDE}/${name}" SYMBOLIC)
  endif()
 endif()
endfunction()
android_header_link(mednafen "${MEDNAFEN_SOURCE_DIR}/src")
android_header_link(trio "${MEDNAFEN_SOURCE_DIR}/src/trio")
android_header_link(zstd "${MEDNAFEN_SOURCE_DIR}/src/zstd")
android_header_link(minilzo "${MEDNAFEN_SOURCE_DIR}/include/minilzo_internal")

add_library(main SHARED
  "${CMAKE_CURRENT_SOURCE_DIR}/native-bridge.cpp"
  ${mednafen_SOURCES} ${libmdfnsdl_a_SOURCES} ${libsexyal_a_SOURCES}
  ${libsnes_a_SOURCES} ${libss_a_SOURCES} ${libssfplay_a_SOURCES} ${libngp_a_SOURCES}
  ${libtrio_a_SOURCES} ${libmpcdec_a_SOURCES} ${libvorbisidec_a_SOURCES}
  ${libmdfnquicklz_a_SOURCES} ${libzstd_a_SOURCES})
target_include_directories(main PRIVATE
  "${CMAKE_BINARY_DIR}/n64-core/mupen64plus-video-paraLLEl/parallel-rdp/vulkan-headers/include"
  "${CONFIG_INCLUDE}" "${MEDNAFEN_SOURCE_DIR}/include"
  "${MEDNAFEN_SOURCE_DIR}/include/minilzo_internal"
  "${MEDNAFEN_SOURCE_DIR}/include/trio_internal"
  "${MEDNAFEN_SOURCE_DIR}/include/zstd_internal"
  "${MEDNAFEN_SOURCE_DIR}/src/snes/src/lib"
  "${MEDNAFEN_SOURCE_DIR}/src/tremor"
  "${DEPS_DIR}/zlib-1.3.1" "${CMAKE_BINARY_DIR}/deps/zlib")
target_compile_definitions(main PRIVATE HAVE_CONFIG_H=1 NOMINMAX=1
  MDFN_DISABLE_PICPIE_ERRWARN=1 ZSTD_NO_TRACE=1 ZSTD_HAVE_WEAK_SYMBOLS=0
  LOCALEDIR="." MDFN_ANDROID=1)
target_compile_options(main PRIVATE -fsigned-char -fwrapv -fno-fast-math
  "-iquote${MEDNAFEN_SOURCE_DIR}/src"
  -fno-unsafe-math-optimizations -fomit-frame-pointer
  $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>
  -Wno-deprecated-declarations -Wno-register -Wno-c++11-narrowing
  -Wno-constant-conversion -Wno-unused-command-line-argument)
set_source_files_properties(${libmdfnquicklz_a_SOURCES} PROPERTIES COMPILE_OPTIONS "-fno-strict-aliasing")
file(GLOB ngp_sources "${MEDNAFEN_SOURCE_DIR}/src/ngp/*.cpp")
set_source_files_properties(${ngp_sources} PROPERTIES COMPILE_OPTIONS "-fno-strict-aliasing")
set_source_files_properties(${libss_a_SOURCES} ${libsnes_a_SOURCES} PROPERTIES COMPILE_OPTIONS "-fno-stack-protector")
target_link_libraries(main PRIVATE parallel_n64 SDL2::SDL2 FLAC zlibstatic mednafen_iconv log android dl m)
set(SLANG_ROOT "${DEPS_DIR}/librashader-0.12.0")
add_library(librashader SHARED IMPORTED)
set_target_properties(librashader PROPERTIES IMPORTED_NO_SONAME TRUE IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/app/src/main/jniLibs/${ANDROID_ABI}/liblibrashader_capi.so")
target_include_directories(main PRIVATE "${SLANG_ROOT}/include")
target_compile_definitions(main PRIVATE MDFN_LIBRASHADER=1)
target_link_libraries(main PRIVATE librashader)
target_link_options(main PRIVATE -Wl,--no-undefined -Wl,-z,max-page-size=16384)
target_link_options(SDL2 PRIVATE -Wl,-z,max-page-size=16384)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set_target_properties(main SDL2 PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
