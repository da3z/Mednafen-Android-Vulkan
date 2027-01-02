# GNU libiconv rather than bionic iconv: Mednafen also converts Shift-JIS.
set(ICONV_SOURCE "${DEPS_DIR}/libiconv-1.18")
set(ICONV_GENERATED "${CMAKE_BINARY_DIR}/deps/iconv/include")
file(MAKE_DIRECTORY "${ICONV_GENERATED}")
set(DLL_VARIABLE "")
set(EILSEQ 84)
set(ICONV_CONST "")
set(USE_MBSTATE_T 1)
set(BROKEN_WCHAR_H 0)
configure_file("${ICONV_SOURCE}/include/iconv.h.in" "${ICONV_GENERATED}/iconv.h" @ONLY)
configure_file("${ICONV_SOURCE}/libcharset/include/localcharset.h.in" "${ICONV_GENERATED}/localcharset.h" @ONLY)
file(WRITE "${ICONV_GENERATED}/config.h" [=[
#ifndef MEDNAFEN_ICONV_CONFIG_H
#define MEDNAFEN_ICONV_CONFIG_H
#define ENABLE_EXTRA 1
#define ENABLE_RELOCATABLE 0
#define ICONV_CONST
#define HAVE_GETC_UNLOCKED 1
#define HAVE_LANGINFO_CODESET 1
#define HAVE_MBRTOWC 1
#define HAVE_SETLOCALE 1
#define HAVE_STDDEF_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_VISIBILITY 1
#define HAVE_WCRTOMB 1
#define HAVE_WORKING_O_NOFOLLOW 1
#define WORDS_LITTLEENDIAN 1
#define INSTALLPREFIX "/"
#endif
]=])
add_library(mednafen_iconv STATIC "${ICONV_SOURCE}/lib/iconv.c"
  "${ICONV_SOURCE}/libcharset/lib/localcharset.c" "${ICONV_SOURCE}/lib/compat.c")
target_include_directories(mednafen_iconv PUBLIC "${ICONV_GENERATED}"
  PRIVATE "${ICONV_SOURCE}/lib" "${ICONV_SOURCE}/libcharset/lib")
target_compile_definitions(mednafen_iconv PRIVATE BUILDING_LIBICONV=1 BUILDING_LIBCHARSET=1)
target_compile_options(mednafen_iconv PRIVATE -Wno-implicit-fallthrough)
