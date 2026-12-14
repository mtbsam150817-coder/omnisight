# ReconX — Linux / POSIX build (Windows uses build.bat).
#
#   make                      build ./reconx
#   make install DESTDIR=… PREFIX=/usr
#   make WEBP=1               decode WebP pictures with libwebp
#
# Needs a C++17 compiler, libcurl and OpenSSL (libcrypto) with their headers, and pkg-config.

PREFIX     ?= /usr/local
BINDIR     ?= $(PREFIX)/bin
DATADIR    ?= $(PREFIX)/share/reconx
DOCDIR     ?= $(PREFIX)/share/doc/reconx
APPDIR     ?= $(PREFIX)/share/applications
ICONDIR    ?= $(PREFIX)/share/icons/hicolor/256x256/apps

CXX        ?= g++
PKG_CONFIG ?= pkg-config
CXXFLAGS   ?= -O2 -pipe
LDFLAGS    ?=
WEBP       ?= 0
# From the newest release tag (v3.2.0 → 3.2.0) when built from a git checkout.
VERSION    ?= $(patsubst v%,%,$(shell git describe --tags --abbrev=0 2>/dev/null))

DEPS       := libcurl libcrypto
ifeq ($(WEBP),1)
DEPS       += libwebp
WEBP_DEF   := -DOMNI_HAVE_WEBP
endif

PKG_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(DEPS))
PKG_LIBS   := $(shell $(PKG_CONFIG) --libs $(DEPS))

ifneq ($(VERSION),)
VERSION_DEF := -DOMNISIGHT_VERSION='"$(VERSION)"'
endif
OMNI_CXXFLAGS := -std=c++17 -Isrc -Ibuild -DOMNISIGHT_DATADIR='"$(DATADIR)"' $(VERSION_DEF) $(WEBP_DEF) $(PKG_CFLAGS) -pthread
OMNI_LIBS     := $(PKG_LIBS) -pthread

MODULES := common http anim lookup modules tools livemap satview wireview case board ticker extra library bot report update gui main recon osint5 trace vault intel platform_posix
OBJS    := $(MODULES:%=build/%.o) build/sqlite3.o build/resources.o

# Rebuild when the flags change (say `make` then `make install PREFIX=/usr`): the data path is compiled in.
FLAGS_NOW := $(CXX) $(OMNI_CXXFLAGS) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(OMNI_LIBS)
FLAGS_OLD := $(if $(wildcard build/flags.txt),$(file < build/flags.txt))
ifneq ($(FLAGS_NOW),$(FLAGS_OLD))
$(shell mkdir -p build)
$(file > build/flags.txt,$(FLAGS_NOW))
endif

all: reconx

reconx: $(OBJS) build/flags.txt
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(OMNI_LIBS)

# SQLite (public domain amalgamation) with full-text search, for the ReconX and Intel databases.
SQLITE_FLAGS := -DSQLITE_ENABLE_FTS5 -DSQLITE_THREADSAFE=1 -DSQLITE_DQS=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0
CC         ?= cc
build/sqlite3.o: src/vendor/sqlite3.c build/flags.txt | build
	$(CC) $(CFLAGS) -O2 $(SQLITE_FLAGS) -c $< -o $@

build/%.o: src/%.cpp $(wildcard src/*.hpp) build/flags.txt | build
	$(CXX) $(OMNI_CXXFLAGS) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

# The live map's base map and the tool installer travel inside the program, as on Windows.
build/resources.S: src/worldmap.bin install.sh | build
	@printf '%s\n' \
	  '	.section .rodata' \
	  '	.global omni_res_worldmap' '	.global omni_res_worldmap_end' \
	  '	.global omni_res_install' '	.global omni_res_install_end' \
	  '	.balign 16' \
	  'omni_res_worldmap:' '	.incbin "$(abspath src/worldmap.bin)"' 'omni_res_worldmap_end:' \
	  '	.balign 16' \
	  'omni_res_install:' '	.incbin "$(abspath install.sh)"' 'omni_res_install_end:' \
	  '	.section .note.GNU-stack,"",@progbits' > $@

build/resources.o: build/resources.S build/flags.txt
	$(CXX) $(CXXFLAGS) -c $< -o $@

build:
	@mkdir -p build

install: reconx
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(DATADIR)/data $(DESTDIR)$(DOCDIR) $(DESTDIR)$(APPDIR) $(DESTDIR)$(ICONDIR)
	install -m 0755 reconx $(DESTDIR)$(BINDIR)/reconx
	cp -R data/sherlock data/maigret data/consensus $(DESTDIR)$(DATADIR)/data/
	install -m 0644 data/tools.json data/source_README.md $(DESTDIR)$(DATADIR)/data/
	if [ -f data/reconx-intel.db ]; then install -m 0644 data/reconx-intel.db $(DESTDIR)$(DATADIR)/data/; fi
	install -m 0755 install.sh $(DESTDIR)$(DATADIR)/install.sh
	install -m 0644 README.md $(DESTDIR)$(DOCDIR)/
	install -m 0644 linux/reconx.desktop $(DESTDIR)$(APPDIR)/reconx.desktop
	install -m 0644 linux/reconx.png $(DESTDIR)$(ICONDIR)/reconx.png

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/reconx $(DESTDIR)$(APPDIR)/reconx.desktop $(DESTDIR)$(ICONDIR)/reconx.png
	rm -rf $(DESTDIR)$(DATADIR) $(DESTDIR)$(DOCDIR)

clean:
	rm -rf build reconx omnisight

.PHONY: all install uninstall clean
