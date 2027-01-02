AUTOMAKE_OPTIONS = subdir-objects
DEFS = -DLOCALEDIR=\"$(localedir)\" @DEFS@  @SDL_CFLAGS@
DEFAULT_INCLUDES = -I$(top_builddir)/include -I$(top_srcdir)/include -I$(top_builddir)/intl

noinst_LIBRARIES	=	libmdfnsdl.a

libmdfnsdl_a_SOURCES = main.cpp args.cpp help.cpp ers.cpp sound.cpp netplay.cpp

libmdfnsdl_a_SOURCES += input.cpp mouse.cpp keyboard.cpp
libmdfnsdl_a_SOURCES += Joystick.cpp Joystick_SDL.cpp

if HAVE_LINUX_JOYSTICK
libmdfnsdl_a_SOURCES += Joystick_Linux.cpp
endif

if WIN32
libmdfnsdl_a_SOURCES += Joystick_XInput.cpp
libmdfnsdl_a_SOURCES += Joystick_DX5.cpp
endif

libmdfnsdl_a_SOURCES += TextEntry.cpp console.cpp cheat.cpp fps.cpp video-state.cpp remote.cpp rmdui.cpp

libmdfnsdl_a_SOURCES += opengl.cpp shader.cpp nongl.cpp nnx.cpp video.cpp

if WANT_FANCY_SCALERS
libmdfnsdl_a_SOURCES += hqxx-common.cpp hq2x.cpp hq3x.cpp hq4x.cpp scale2x.c scale3x.c scalebit.c 2xSaI.cpp
endif

if WANT_DEBUGGER
libmdfnsdl_a_SOURCES += debugger.cpp gfxdebugger.cpp memdebugger.cpp logdebugger.cpp prompt.cpp
endif

if HAVE_VULKAN
libmdfnsdl_a_SOURCES += vulkan.cpp

# Opt in after building Mednafen: requires a display and a Vulkan device.
if HAVE_EXTERNAL_TRIO
vk_test_trio = $(TRIO_LIBS)
else
vk_test_trio = ../libtrio.a
endif
.PHONY: check-vulkan
check-vulkan: vulkan.$(OBJEXT)
	$(CXXCOMPILE) $(AM_LDFLAGS) $(LDFLAGS) -o vulkan_test$(EXEEXT) $(srcdir)/vulkan_test.cpp \
		vulkan.$(OBJEXT) ../error.$(OBJEXT) ../video/surface.$(OBJEXT) ../video/convert.$(OBJEXT) \
		$(vk_test_trio) $(SDL_LIBS) $(LIBINTL) $(LIBICONV) $(LIBS)
	./vulkan_test$(EXEEXT)
endif

CLEANFILES = vulkan_test$(EXEEXT)
EXTRA_DIST = blitter.h vulkan.h vulkan_shaders.inc vulkan.vert vulkan.frag vulkan_shaders.py vulkan_test.cpp
