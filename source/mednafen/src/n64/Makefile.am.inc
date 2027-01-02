mednafen_SOURCES += n64/n64.cpp n64/netplay.h
mednafen_LDADD += n64-core/libparallel-n64.a
mednafen_DEPENDENCIES += n64-core/libparallel-n64.a
if WIN32
mednafen_LDADD += -lwinmm -lgdi32 -lws2_32
endif

EXTRA_DIST += n64/parallel-n64.tar.xz n64/libretro.h n64/build-core.sh n64/UPSTREAM.txt n64/audio-state.inc n64/libretro_vulkan.h n64/vulkan-bridge.inc n64/legalize-rdp-bank.py

EXTRA_DIST += n64/restore-vi-clock.py

n64-core/libparallel-n64.a: $(srcdir)/n64/parallel-n64.tar.xz $(srcdir)/n64/build-core.sh $(srcdir)/n64/audio-state.inc $(srcdir)/n64/legalize-rdp-bank.py $(srcdir)/n64/restore-vi-clock.py
	bash $(srcdir)/n64/build-core.sh "$(abs_srcdir)/n64" "$(abs_builddir)/n64-core" "$(CC)" "$(CXX)" "$(AR)" "$(host_os)"
