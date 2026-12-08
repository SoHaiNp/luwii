# Frontend builds.
#
#   make             Linux programs -> build/linux/luwii-headless-gambatte (no
#                    window, for tests) and build/linux/luwii-sdl2-gambatte
#                    (window, sound, keyboard and controller; needs libsdl2-dev)
#   make test        build them and run the automated tests (no network: the
#                    HTTP test talks to a server it starts on 127.0.0.1)
#   make wii         the Wii program -> build/wii/luwii-gambatte.dol, and the
#                    same as a Homebrew Channel app in build/wii/apps/luwii/
#                    with its licenses/ and luwii-source.tar.gz, the source
#                    it was built from, submodules included, which ship with
#                    it (GPL-2.0) (needs DEVKITPPC; from the host:
#                    tools/build.sh . wii)
#   make core-wii    only compile src/core with devkitPPC (a portability check)
#   make test-dolphin  run the Wii program in Dolphin (Flatpak) against the
#                    acid2 references, and the Wii HTTP client against the
#                    local test server; local only, not in CI
#                    (tests/dolphin.py, tests/http_live.py --wii)
#   make SANITIZE=1  the same programs (and `make SANITIZE=1 test`) with
#                    AddressSanitizer and UndefinedBehaviorSanitizer, the core
#                    included, in build/linux-san/: any memory error or
#                    undefined behaviour stops the program with a report
#   make check-licenses  check the licenses of everything linked into the Wii
#                    program, from its link map, against
#                    dist/wii/licenses/<core>.allow (after make wii; CI runs
#                    it); check-licenses-linux: the same for the Linux
#                    programs, warnings only (tools/check-licenses.py)
#   make clean       remove build/linux, build/linux-san and build/wii (not
#                    the core libraries)
#
# `make` also writes compile_commands.json (git-ignored) for editors: the
# flags of every C file of ours, Linux and Wii, so VS Code needs no profile
# switching. It is rewritten when the Makefile, the script, a source folder
# (a file added or removed) or the devkitPro copy of tools/setup-ide.sh
# changes; `make compile-commands` rewrites it always (e.g. after changing CC
# or LUWII_CFLAGS, or installing SDL2). Without Python 3 it is skipped with a
# warning: it never fails the build.
#
#   CORE=<name>      core to link (default: gambatte); each core has
#                    cores/<name>.mk (its build, license, app folder and
#                    tests; docs/cores.md)
#   LUWII_CFLAGS     extra compiler and linker flags (for sanitizers, use
#                    SANITIZE=1 instead: it keeps them out of build/linux)
#
# Changing SANITIZE's flags, LUWII_CFLAGS or rcheevos' RC_DEFS rebuilds the
# objects and the core (a stamp file in build/<platform>/ records them).
#
# The core library comes from tools/build-core.sh, which this Makefile runs
# when the library is missing or out of date (the flags, cores/overrides/,
# cores/<core>.mk or the submodule's commit changed).
#
# Needs GNU make 4.3 or newer (grouped targets, "&:").

CORE ?= gambatte
# What the build needs to know about the core (#101): CORE_MAKEFILE,
# CORE_TARGET, CORE_LICENSE, CORE_LICENSE_AS, CORE_APP, CORE_TESTS,
# CORE_DOLPHIN_TESTS, CORE_SYSTEM, CORE_ADOPTS_OLD_SAVES.
CORE_CONF := cores/$(CORE).mk
ifeq ($(wildcard $(CORE_CONF)),)
$(error no $(CORE_CONF): every core needs one (see docs/cores.md))
endif
include $(CORE_CONF)
ifneq ($(words $(CORE_SYSTEM))$(shell printf '%s' "$(subst ",,$(subst ',,$(CORE_SYSTEM)))" | grep -xE '[a-z0-9]+'),1$(CORE_SYSTEM))
$(error $(CORE_CONF): CORE_SYSTEM must be one lowercase word (the console), not "$(CORE_SYSTEM)")
endif
ifneq ($(words $(CORE_ADOPTS_OLD_SAVES))$(filter $(CORE_ADOPTS_OLD_SAVES),yes no),1$(strip $(CORE_ADOPTS_OLD_SAVES)))
$(error $(CORE_CONF): CORE_ADOPTS_OLD_SAVES must be yes or no, not "$(CORE_ADOPTS_OLD_SAVES)")
endif

# Sanitizer builds go to their own folders, so they never mix with the normal
# objects. tools/build-core.sh gets the same flags through LUWII_SAN_FLAGS.
# float-cast-overflow is not part of GCC's "undefined" group.
ifeq ($(SANITIZE),1)
PLATFORM  := linux-san
SAN_FLAGS := -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all \
             -fno-omit-frame-pointer
export LUWII_SAN_FLAGS := $(SAN_FLAGS)
# Stop at the first error, with stack traces; tests/lsan.supp lists leaks in
# system libraries (not ours) that LeakSanitizer reports at exit. Options the
# user already set come first; ours come last, so they win.
export ASAN_OPTIONS  := $(if $(ASAN_OPTIONS),$(ASAN_OPTIONS):)halt_on_error=1:detect_leaks=1
export UBSAN_OPTIONS := $(if $(UBSAN_OPTIONS),$(UBSAN_OPTIONS):)halt_on_error=1:print_stacktrace=1
export LSAN_OPTIONS  := $(if $(LSAN_OPTIONS),$(LSAN_OPTIONS):)suppressions=$(CURDIR)/tests/lsan.supp:print_suppressions=0
else ifeq ($(SANITIZE),)
PLATFORM  := linux
SAN_FLAGS :=
else
$(error SANITIZE must be 1 or unset, not "$(SANITIZE)")
endif
OUT        := build/$(PLATFORM)
LINK_FLAGS := $(SAN_FLAGS) $(LUWII_CFLAGS)
TEST_OUT   := build/test-output$(if $(SAN_FLAGS),-san)

# Rebuild when the flags change: the stamp (written below, after RC_DEFS)
# is rewritten only when they differ.
FLAGS_STAMP := $(OUT)/.flags

WARNINGS := -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
            -Wmissing-prototypes -Wformat=2
BASE_CFLAGS := -std=c99 -O2 -g $(WARNINGS) $(LUWII_CFLAGS)
CFLAGS      := $(BASE_CFLAGS) $(SAN_FLAGS)
CPPFLAGS := -Isrc -Ithird_party -MMD -MP

CORE_SRC     := $(wildcard src/core/*.c)
CLI_SRC      := src/platform/common/cli.c src/platform/common/ra_account.c \
                src/platform/common/http_posix.c
HEADLESS_SRC := src/platform/headless/main.c $(CLI_SRC)
SDL2_SRC     := $(wildcard src/platform/sdl2/*.c) $(CLI_SRC)

# ---- Linux ---------------------------------------------------------------

LINUX_BIN := $(OUT)/luwii-headless-$(CORE)
SDL2_BIN  := $(OUT)/luwii-sdl2-$(CORE)
LINUX_LIB := build/lib/$(PLATFORM)/lib$(CORE)_libretro.a
LINUX_COMMON_LIB := build/lib/$(PLATFORM)/lib$(CORE)_libretro_common.a
LINUX_OBJ := $(patsubst %.c,$(OUT)/obj/%.o,$(CORE_SRC) $(HEADLESS_SRC))
SDL2_OBJ  := $(patsubst %.c,$(OUT)/obj/%.o,$(CORE_SRC) $(SDL2_SRC))
CORE_LIBS := $(LINUX_LIB) $(LINUX_COMMON_LIB)

# rcheevos (third_party/rcheevos, pinned release): built with its own
# flags (gnu99 for strdup and strcasecmp; no project warnings), without
# the disc, encrypted and zip hashers that no core here needs. With its
# lock (pthreads on Linux, LWP on the Wii): a game's set is built on a
# thread of its own (#87).
#
# rcheevos' MD5 (rhash/md5.c) has the common names md5_init, md5_append and
# md5_finish; cores bring their own MD5 with some of the same names and other
# arguments (FCEUmm's md5_finish, #101). In one static binary that is a
# duplicate symbol at best, and at worst a core's call bound to rcheevos'
# function. Renamed here, at compile time (the vendored code stays as it
# is): no core can meet them.
RC_DIR    := third_party/rcheevos
RC_DEFS   := -DRC_CLIENT_SUPPORTS_HASH -DRC_HASH_NO_DISC -DRC_HASH_NO_ENCRYPTED \
             -DRC_HASH_NO_ZIP \
             -Dmd5_init=rc_md5_init -Dmd5_append=rc_md5_append -Dmd5_finish=rc_md5_finish

# RC_DEFS are in the stamp too: rcheevos' objects depend on it only, and a
# change there (#101's MD5 names) left them built with the old ones.
FLAGS_NOW := $(strip $(SAN_FLAGS) $(LUWII_CFLAGS) $(RC_DEFS))
FLAGS_OLD := $(if $(wildcard $(FLAGS_STAMP)),[$(strip $(file < $(FLAGS_STAMP)))],missing)
ifneq ([$(FLAGS_NOW)],$(FLAGS_OLD))
$(shell mkdir -p $(OUT))
$(file > $(FLAGS_STAMP),$(FLAGS_NOW))
endif
RC_INC    := -isystem $(RC_DIR)/include -isystem $(RC_DIR)/src -isystem third_party/libretro
RC_SRC    := $(wildcard $(RC_DIR)/src/*.c $(RC_DIR)/src/rapi/*.c $(RC_DIR)/src/rcheevos/*.c) \
             $(RC_DIR)/src/rhash/hash.c $(RC_DIR)/src/rhash/hash_rom.c $(RC_DIR)/src/rhash/md5.c
RC_OBJ    := $(patsubst %.c,$(OUT)/obj/%.o,$(RC_SRC))
RC_CFLAGS := -std=gnu99 -O2 -g -w $(LUWII_CFLAGS) $(SAN_FLAGS)

# SDL2 headers as system headers (-isystem): their warnings are not ours.
SDL2_CFLAGS := $(patsubst -I%,-isystem %,$(shell pkg-config --cflags sdl2 2>/dev/null))
SDL2_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null)

UNIT_TESTS := $(OUT)/test_audio_ring $(OUT)/test_log $(OUT)/test_http $(OUT)/test_http_client \
              $(OUT)/test_pace $(OUT)/test_tile $(OUT)/test_args $(OUT)/test_cc_resampler \
              $(OUT)/test_net_resolve $(OUT)/test_cheevos_account $(OUT)/test_log_rotate \
              $(OUT)/test_missed $(OUT)/test_dropout $(OUT)/test_health $(OUT)/test_battery \
              $(OUT)/test_settings $(OUT)/test_zip $(OUT)/test_extensions \
              $(OUT)/test_bench $(OUT)/test_picture $(OUT)/test_game_file \
              $(OUT)/test_zip_index $(OUT)/test_state_file

# Files of ours that tools/build-core.sh copies over the core's own (see
# cores/overrides/), and the submodule's checked-out commit: the core is
# rebuilt when either changes.
CORE_OVERRIDES := $(shell find cores/overrides/$(CORE) -type f 2>/dev/null)
CORE_HEAD      := $(wildcard .git/modules/cores/$(CORE)/HEAD)
HTTP_LIVE  := $(OUT)/test_http_live
HTTP_CORE_OBJ := $(patsubst %.c,$(OUT)/obj/%.o,src/core/http.c src/core/http_client.c \
                   src/core/http_queue.c src/core/log.c)

.PHONY: all test core-wii wii wii-licenses wii-source release test-dolphin clean compile-commands \
        check-licenses check-licenses-linux
# The editor database describes the normal build only.
all: $(LINUX_BIN) $(SDL2_BIN) $(if $(SAN_FLAGS),,compile_commands.json)

# Linked with the C++ driver: the cores are C++ (libstdc++). The link maps
# are for tools/check-licenses.py.
$(LINUX_BIN): $(LINUX_OBJ) $(RC_OBJ) $(CORE_LIBS)
	$(CXX) $(LINK_FLAGS) -pthread -Wl,-Map,$@.map -o $@ $(LINUX_OBJ) $(RC_OBJ) $(CORE_LIBS) -lz -lm

$(SDL2_BIN): $(SDL2_OBJ) $(RC_OBJ) $(CORE_LIBS)
	$(CXX) $(LINK_FLAGS) -pthread -Wl,-Map,$@.map -o $@ $(SDL2_OBJ) $(RC_OBJ) $(CORE_LIBS) $(SDL2_LIBS) -lz -lm

# Only the achievements module sees rcheevos' headers.
$(OUT)/obj/src/core/cheevos.o build/wii/obj/src/core/cheevos.o: CPPFLAGS += $(RC_DEFS) $(RC_INC)

$(OUT)/obj/$(RC_DIR)/%.o: $(RC_DIR)/%.c $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(RC_DEFS) -I$(RC_DIR)/include -isystem third_party/libretro -MMD -MP $(RC_CFLAGS) -c $< -o $@

$(OUT)/obj/src/platform/sdl2/%.o: CPPFLAGS += $(SDL2_CFLAGS)
$(OUT)/obj/src/platform/sdl2/%.o: | sdl2-check

.PHONY: sdl2-check
sdl2-check:
	@pkg-config --exists sdl2 || { echo "SDL2 not found: install libsdl2-dev (Debian, Ubuntu, Pop!_OS)" >&2; exit 1; }

$(OUT)/test_audio_ring: $(OUT)/obj/tests/unit/test_audio_ring.o $(OUT)/obj/src/core/audio_ring.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_log: $(OUT)/obj/tests/unit/test_log.o $(OUT)/obj/src/core/log.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_osd: $(OUT)/obj/tests/unit/test_osd.o $(OUT)/obj/src/core/osd.o $(OUT)/obj/src/core/font_8x16.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_game_list: $(OUT)/obj/tests/unit/test_game_list.o $(OUT)/obj/src/core/game_list.o \
  $(OUT)/obj/src/core/extensions.o $(OUT)/obj/src/core/nav.o $(OUT)/obj/src/core/osd.o $(OUT)/obj/src/core/font_8x16.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_menu: $(OUT)/obj/tests/unit/test_menu.o $(OUT)/obj/src/core/menu.o \
  $(OUT)/obj/src/core/ui.o $(OUT)/obj/src/core/keyboard.o \
  $(OUT)/obj/src/core/nav.o $(OUT)/obj/src/core/test_keys.o $(OUT)/obj/src/core/osd.o \
  $(OUT)/obj/src/core/font_8x16.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_picture: $(OUT)/obj/tests/unit/test_picture.o $(OUT)/obj/src/core/picture.o
	$(CC) $(LINK_FLAGS) -o $@ $^ -lm

$(OUT)/test_pace: $(OUT)/obj/tests/unit/test_pace.o $(OUT)/obj/src/core/pace.o
	$(CC) $(LINK_FLAGS) -o $@ $^ -lm

$(OUT)/test_missed: $(OUT)/obj/tests/unit/test_missed.o $(OUT)/obj/src/core/missed.o \
  $(OUT)/obj/src/core/log.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_health: $(OUT)/obj/tests/unit/test_health.o $(OUT)/obj/src/core/health.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_battery: $(OUT)/obj/tests/unit/test_battery.o $(OUT)/obj/src/core/battery.o \
  $(OUT)/obj/src/core/save_file.o $(OUT)/obj/src/core/log.o $(OUT)/obj/src/core/osd.o \
  $(OUT)/obj/src/core/font_8x16.o
	$(CC) $(LINK_FLAGS) -Wl,--wrap=rename -o $@ $^

$(OUT)/test_dropout: $(OUT)/obj/tests/unit/test_dropout.o $(OUT)/obj/src/core/dropout.o \
  $(OUT)/obj/src/core/log.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_cheevos_account: $(OUT)/obj/tests/unit/test_cheevos_account.o \
  $(OUT)/obj/src/core/cheevos_account.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_settings: $(OUT)/obj/tests/unit/test_settings.o $(OUT)/obj/src/core/settings.o
	$(CC) $(LINK_FLAGS) -o $@ $^

# zlib: the system's on Linux (zlib1g-dev), devkitPro's ppc-zlib on the Wii.
$(OUT)/test_zip: $(OUT)/obj/tests/unit/test_zip.o $(OUT)/obj/src/core/zip.o \
  $(OUT)/obj/src/core/extensions.o $(OUT)/obj/src/core/log.o
	$(CC) $(LINK_FLAGS) -o $@ $^ -lz

$(OUT)/test_state_file: $(OUT)/obj/tests/unit/test_state_file.o \
  $(OUT)/obj/src/core/state_file.o $(OUT)/obj/src/core/png.o
	$(CC) $(LINK_FLAGS) -o $@ $^ -lz

$(OUT)/test_zip_index: $(OUT)/obj/tests/unit/test_zip_index.o $(OUT)/obj/src/core/zip_index.o
	$(CC) $(LINK_FLAGS) -o $@ $^

# lw_cli_is_game_file (#114) on files in a temporary folder.
$(OUT)/test_game_file: $(OUT)/obj/tests/unit/test_game_file.o \
  $(OUT)/obj/src/platform/common/cli.o $(OUT)/obj/src/core/zip.o \
  $(OUT)/obj/src/core/extensions.o $(OUT)/obj/src/core/log.o
	$(CC) $(LINK_FLAGS) -o $@ $^ -lz

$(OUT)/test_extensions: $(OUT)/obj/tests/unit/test_extensions.o $(OUT)/obj/src/core/extensions.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_bench: $(OUT)/obj/tests/unit/test_bench.o $(OUT)/obj/src/core/bench.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_net_resolve: $(OUT)/obj/tests/unit/test_net_resolve.o $(OUT)/obj/src/core/net_resolve.o \
  $(OUT)/obj/src/core/log.o
	$(CC) $(LINK_FLAGS) -o $@ $^

# Our replacement for Gambatte's GPL-3.0 cc_resampler.c (THIRD_PARTY.md).
CC_RESAMPLER := cores/overrides/gambatte/libgambatte/libretro/cc_resampler.c
$(OUT)/obj/tests/unit/test_cc_resampler.o $(OUT)/obj/$(CC_RESAMPLER:.c=.o): \
  CPPFLAGS += -Icores/overrides/gambatte/libgambatte/libretro
$(OUT)/test_cc_resampler: $(OUT)/obj/tests/unit/test_cc_resampler.o $(OUT)/obj/$(CC_RESAMPLER:.c=.o)
	$(CC) $(LINK_FLAGS) -o $@ $^

# Pure C parts of the Wii backend, tested on Linux.
$(OUT)/test_tile: $(OUT)/obj/tests/unit/test_tile.o $(OUT)/obj/src/platform/wii/tile.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_args: $(OUT)/obj/tests/unit/test_args.o $(OUT)/obj/src/platform/wii/args.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_log_rotate: $(OUT)/obj/tests/unit/test_log_rotate.o $(OUT)/obj/src/platform/wii/log_rotate.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_http: $(OUT)/obj/tests/unit/test_http.o $(OUT)/obj/src/core/http.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/test_http_client: $(OUT)/obj/tests/unit/test_http_client.o $(HTTP_CORE_OBJ)
	$(CC) $(LINK_FLAGS) -o $@ $^

# Real sockets and a worker thread (POSIX), driven by tests/http_live.py.
$(HTTP_LIVE): $(OUT)/obj/tests/http_live.o $(OUT)/obj/src/platform/common/http_posix.o $(HTTP_CORE_OBJ)
	$(CC) $(LINK_FLAGS) -pthread -o $@ $^

$(OUT)/obj/src/platform/common/http_posix.o $(OUT)/obj/src/platform/common/ra_account.o \
$(OUT)/obj/tests/http_live.o: CFLAGS += -pthread

$(OUT)/obj/%.o: %.c $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# Both libraries come from one run of the script.
$(LINUX_LIB) $(LINUX_COMMON_LIB) &: $(FLAGS_STAMP) $(CORE_OVERRIDES) $(CORE_HEAD) $(CORE_CONF)
	tools/build-core.sh $(CORE) $(PLATFORM)

# The tests that need the core (CORE_TESTS in cores/<core>.mk), each with
# the programs built with it. Their output folders are kept as they were.
CORE_TEST_OUT_acid2 := $(TEST_OUT)
CORE_TEST_OUT_cheevos_live := $(TEST_OUT)/cheevos
CORE_TEST = python3 tests/$(1).py --runner $(LINUX_BIN) --sdl2 $(SDL2_BIN) \
            --out $(or $(CORE_TEST_OUT_$(1)),$(TEST_OUT)/$(1))

# The SDL2 check runs with SDL's dummy video and audio drivers: no window
# opens and no sound plays; the picture goes through SDL's software renderer
# and is read back from the window. Images go to build/test-output (or
# build/test-output-san), so the two kinds of run do not overwrite each other.
test: $(LINUX_BIN) $(SDL2_BIN) $(UNIT_TESTS) $(OUT)/test_osd $(OUT)/test_game_list $(OUT)/test_menu $(HTTP_LIVE)
	@for t in $(UNIT_TESTS); do $$t || exit 1; done
	@mkdir -p $(TEST_OUT)/osd && $(OUT)/test_osd tests/osd $(TEST_OUT)/osd
	@$(OUT)/test_game_list tests/osd $(TEST_OUT)/osd
	@$(OUT)/test_menu tests/osd $(TEST_OUT)/osd
	python3 tests/http_live.py --bin $(HTTP_LIVE) --out $(TEST_OUT)/http
	$(foreach t,$(CORE_TESTS),$(call CORE_TEST,$(t)) && )true
	python3 tests/check_licenses.py --out $(TEST_OUT)/licenses
	python3 tests/release.py --out $(TEST_OUT)/release

# The licenses of everything linked into the Linux programs (#54), from their
# link maps: warnings only, as they are not distributed, and the PC's own
# libraries are not checked (--sources-only).
check-licenses-linux: $(LINUX_BIN) $(SDL2_BIN)
	python3 tools/check-licenses.py --map $(LINUX_BIN).map --core $(CORE) --sources-only --warn-only
	python3 tools/check-licenses.py --map $(SDL2_BIN).map --core $(CORE) --sources-only --warn-only

# ---- Editor support ----------------------------------------------------------

# Folders as prerequisites: their time changes when a file is added or removed.
SRC_DIRS := $(shell find src tests/unit spikes -type d -not -path '*/build*' 2>/dev/null)
# The devkitPro copy's stamp: the Wii entries appear (or change) with it.
IDE_STAMP := $(wildcard $(or $(LUWII_DEVKITPRO),$(HOME)/.local/share/luwii/devkitpro)/.image-id)
COMPILE_DB_CMD = python3 tools/compile-commands.py --out compile_commands.json \
                 $(LINUX_BIN) $(SDL2_BIN) $(UNIT_TESTS) $(HTTP_LIVE) \
                 || echo "warning: compile_commands.json not written (needs Python 3)" >&2

# It describes the normal build only.
NO_SAN_DB = $(if $(SAN_FLAGS),$(error compile_commands.json describes the normal build: run without SANITIZE))

compile_commands.json: Makefile tools/compile-commands.py $(SRC_DIRS) $(IDE_STAMP)
	@$(NO_SAN_DB)$(COMPILE_DB_CMD)

compile-commands:
	@$(NO_SAN_DB)$(COMPILE_DB_CMD)

# ---- Wii --------------------------------------------------------------------

WII_CC    := $(DEVKITPPC)/bin/powerpc-eabi-gcc
WII_CXX   := $(DEVKITPPC)/bin/powerpc-eabi-g++
WII_AR    := $(DEVKITPPC)/bin/powerpc-eabi-ar
WII_FLAGS := -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float
# As FLAGS_STAMP, for the Wii objects: without it, changing RC_DEFS (#87
# dropped RC_NO_THREADS) left rcheevos built with the old flags.
WII_FLAGS_STAMP := build/wii/.flags
WII_FLAGS_NOW   := $(strip $(WII_FLAGS) $(RC_DEFS) $(CPPFLAGS) $(BASE_CFLAGS))
WII_FLAGS_OLD   := $(if $(wildcard $(WII_FLAGS_STAMP)),[$(strip $(file < $(WII_FLAGS_STAMP)))],missing)
ifneq ([$(WII_FLAGS_NOW)],$(WII_FLAGS_OLD))
$(shell mkdir -p build/wii)
$(file > $(WII_FLAGS_STAMP),$(WII_FLAGS_NOW))
endif
WII_OBJ   := $(patsubst %.c,build/wii/obj/%.o,$(CORE_SRC))
WII_RC_OBJ := $(patsubst %.c,build/wii/obj/%.o,$(RC_SRC))
# The platform: src/platform/wii (the network, net.c, included) and the
# argument helpers (cli.c).
WII_NET_SRC  := src/platform/wii/net.c
WII_PLAT_SRC := $(wildcard src/platform/wii/*.c) src/platform/common/cli.c
WII_PLAT_OBJ := $(patsubst %.c,build/wii/obj/%.o,$(WII_PLAT_SRC))
WII_NET_OBJ  := $(patsubst %.c,build/wii/obj/%.o,$(WII_NET_SRC))
# tests/http_live.c for the Wii, run in Dolphin by tests/http_live.py --wii.
WII_HTTP_TEST := build/wii/test_http_live.dol
# src/core as a library: only the modules the program uses are linked.
WII_CORE_A := build/wii/libluwii_core.a
WII_LIB    := build/lib/wii/lib$(CORE)_libretro.a
WII_COMMON_LIB := build/lib/wii/lib$(CORE)_libretro_common.a
WII_ELF    := build/wii/luwii-$(CORE).elf
WII_DOL    := build/wii/luwii-$(CORE).dol
WII_APP    := build/wii/apps/$(CORE_APP)
# zlib (games in .zip files, #81) from devkitPro's portlibs (ppc-zlib).
WII_PORTLIBS := $(DEVKITPRO)/portlibs/ppc
WII_SYSLIBS := -L$(WII_PORTLIBS)/lib -lz -L$(DEVKITPRO)/libogc/lib/wii -laesnd -lfat -lwiiuse \
               -lbte -logc -lm

core-wii: $(WII_OBJ) $(WII_RC_OBJ)

wii: $(WII_DOL) $(WII_APP)/boot.dol $(WII_APP)/meta.xml $(WII_APP)/icon.png wii-licenses wii-source \
     $(WII_HTTP_TEST)

# Everything shipped with the .dol must carry these (see licenses/README.txt
# and THIRD_PARTY.md, #50): the texts shared by every core's program
# (dist/wii/licenses/*.txt: ours, the system libraries') and the core's own
# (dist/wii/licenses/<core>/: its README.txt and its parts', #15). SOURCE.txt names the commit, the submodules and
# the toolchain it was built from; it also goes into the source archive,
# where tools/build-core.sh reads the core's version without git.
# (Our own .git, not that of a folder this one was unpacked into.)
IN_GIT := $(if $(wildcard .git),yes)
wii-licenses:
	rm -rf $(WII_APP)/licenses && mkdir -p $(WII_APP)/licenses
	cp dist/wii/licenses/*.txt dist/wii/licenses/$(CORE)/*.txt $(WII_APP)/licenses/
	cp LICENSE $(WII_APP)/licenses/LuWii-MIT.txt
	cp cores/$(CORE)/$(CORE_LICENSE) $(WII_APP)/licenses/$(CORE_LICENSE_AS)
	cp $(RC_DIR)/LICENSE $(WII_APP)/licenses/rcheevos-MIT.txt
ifeq ($(IN_GIT),yes)
	{ echo "Built from https://github.com/SoHaiNp/luwii"; \
	  echo "commit $$(git rev-parse HEAD)$$(s=$$(git status --porcelain 2>&1) && test -z "$$s" || \
	    echo ' (with uncommitted changes or untracked files)')"; \
	  echo "submodules:"; git submodule status --recursive; \
	  echo "toolchain: $$($(WII_CC) --version | head -1); libogc $$(sed -n \
	    's/.*_V_STRING[^"]*"\([^"]*\)".*/\1/p' $(DEVKITPRO)/libogc/include/ogc/libversion.h); zlib $$(sed -n \
	    's/^#define ZLIB_VERSION "\([^"]*\)".*/\1/p' $(WII_PORTLIBS)/include/zlib.h)"; \
	} > $(WII_APP)/licenses/SOURCE.txt
	@test -z "$$(git status --porcelain)" || \
	  echo "warning: uncommitted changes (archived as they are now) or untracked files (not archived)" >&2
else
	@if [ -f SOURCE.txt ]; then cp SOURCE.txt $(WII_APP)/licenses/SOURCE.txt; \
	else echo "Built outside git: source unknown" > $(WII_APP)/licenses/SOURCE.txt; fi
endif

# The exact source: every tracked file, submodules included, and SOURCE.txt,
# next to the .dol (GPL-2.0 section 3). Outside git (e.g. built from this
# archive) there is nothing to list: it is skipped.
wii-source: wii-licenses
ifeq ($(IN_GIT),yes)
	git ls-files --recurse-submodules -z | \
	  tar --null -T - --transform 's,^,luwii-source/,' -czf $(WII_APP)/luwii-source.tar.gz \
	    -C $(WII_APP)/licenses SOURCE.txt
else
	@echo "not a git checkout: no source archive made" >&2
endif

# Everything linked into the .dol against dist/wii/licenses/$(CORE).allow
# (#54): a file whose notice names a license not allowed there, or a system
# archive without its text in dist/wii/licenses/, fails. Reads the map the
# link writes (make wii first: an out-of-date .elf is relinked, which needs
# devkitPPC). Needs Python 3 only; without a map it exits with status 2.
check-licenses: $(WII_ELF)
	python3 tools/check-licenses.py --map $(WII_ELF).map --core $(CORE)

build/wii/obj/src/platform/wii/%.o build/wii/obj/tests/%.o: CPPFLAGS += -isystem $(DEVKITPRO)/libogc/include
build/wii/obj/src/core/zip.o: CPPFLAGS += -isystem $(WII_PORTLIBS)/include
build/wii/obj/src/core/png.o: CPPFLAGS += -isystem $(WII_PORTLIBS)/include
# main.c: crc32 for --bench's game (#18).
build/wii/obj/src/platform/wii/main.o: CPPFLAGS += -isystem $(WII_PORTLIBS)/include

$(WII_CORE_A): $(WII_OBJ)
	rm -f $@ && $(WII_AR) rcs $@ $^

$(WII_LIB) $(WII_COMMON_LIB) &: $(CORE_OVERRIDES) $(CORE_HEAD) $(CORE_CONF)
	tools/build-core.sh $(CORE) wii

# The commit the program is built from (lw_build_id, platform/wii/wii.h), for
# --bench's reports, and the core's saves folder (lw_core_saves,
# lw_core_adopts_old_saves: #109). Rewritten only when it changes (a new
# commit, another CORE), so only its object is
# rebuilt; compiled by the rule of every Wii object (its .d file names it for
# check-licenses).
WII_BUILD_ID_C := build/wii/gen/build_id.c
WII_BUILD_ID_O := build/wii/obj/$(WII_BUILD_ID_C:.c=.o)
$(WII_BUILD_ID_C): FORCE
	@mkdir -p $(dir $@)
	@id=$$(git describe --always --dirty --abbrev=12 2>/dev/null || echo unknown); \
	printf '%s\n' '/* SPDX-License-Identifier: MIT */' \
	  '/* Made by the Makefile: the commit of this build (LuWii, LICENSE). */' \
	  "const char lw_build_id[] = \"$$id\";" \
	  'const char lw_core_saves[] = "$(CORE_SYSTEM)/$(CORE)";' \
	  'const int lw_core_adopts_old_saves = $(if $(filter yes,$(CORE_ADOPTS_OLD_SAVES)),1,0);' > $@.new; \
	if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

FORCE:
.PHONY: FORCE

# Linked with the C++ driver: the core is C++.
$(WII_ELF): $(WII_PLAT_OBJ) $(WII_BUILD_ID_O) $(WII_CORE_A) $(WII_RC_OBJ) $(WII_LIB) $(WII_COMMON_LIB)
	$(WII_CXX) $(WII_FLAGS) -Wl,-Map,$@.map -o $@ $(WII_PLAT_OBJ) $(WII_BUILD_ID_O) $(WII_CORE_A) \
	  $(WII_RC_OBJ) $(WII_LIB) $(WII_COMMON_LIB) $(WII_SYSLIBS)

$(WII_DOL): $(WII_ELF)
	$(DEVKITPRO)/tools/bin/elf2dol $< $@

$(WII_HTTP_TEST:.dol=.elf): build/wii/obj/tests/http_live.o $(WII_NET_OBJ) $(WII_CORE_A)
	$(WII_CC) $(WII_FLAGS) -Wl,-Map,$@.map -o $@ $^ -L$(DEVKITPRO)/libogc/lib/wii -lfat -logc -lm

$(WII_HTTP_TEST): $(WII_HTTP_TEST:.dol=.elf)
	$(DEVKITPRO)/tools/bin/elf2dol $< $@

$(WII_APP)/boot.dol: $(WII_DOL)
	@mkdir -p $(dir $@)
	cp $< $@

# Another core's app (for testing) says which core it is in the Homebrew
# Channel, and its description no longer speaks of the Game Boy.
$(WII_APP)/meta.xml: dist/wii/meta.xml $(CORE_CONF) Makefile
	@mkdir -p $(dir $@)
ifeq ($(CORE_APP),luwii)
	cp $< $@
else
	sed -e 's|<name>LuWii</name>|<name>LuWii ($(CORE))</name>|' \
	    -e 's|^This version plays .*|This test build runs the $(CORE) core: its games go in luwii/roms on the SD card or a USB drive, loose or inside a .zip, with battery saves.|' \
	    $< > $@
	@grep -q 'This test build runs the $(CORE) core' $@ || { echo "meta.xml: the description was not replaced" >&2; exit 1; }
endif

# The Homebrew Channel's icon (128x48, drawn in the Spleen font and the HOME
# menu's colours; tests/release.py checks its size).
$(WII_APP)/icon.png: dist/wii/icon.png
	@mkdir -p $(dir $@)
	cp $< $@

# The release zip (#82): unpacked at the root of an SD card, it gives
# apps/luwii/ (the app above) and an empty luwii/roms/ for the games.
# tools/make-release.py checks the app first (every file there, meta.xml's
# version the program's, the icon's size, a commit in SOURCE.txt); CI's
# release workflow (and the PR CI) add RELEASE=1, which also requires a clean
# build. A failing `git status` counts as not clean.
VERSION := $(shell sed -n 's/^\#define LW_VERSION "\(.*\)"/\1/p' src/core/version.h)
RELEASE_ZIP := build/release/luwii-$(VERSION)-wii.zip

release: wii check-licenses
	@test "$(CORE_APP)" = luwii || { \
	  echo "the release zip carries apps/luwii only: $(CORE)'s app ($(CORE_APP))" \
	       "is for testing, until the launcher (M7)" >&2; exit 1; }
	python3 tools/make-release.py --app $(WII_APP) --version $(VERSION) --out $(RELEASE_ZIP) \
	  $(if $(filter 1,$(RELEASE)),--release)

# Local only: needs the Dolphin Flatpak and builds the Wii program through
# Docker (tools/build.sh), so it is not part of `make test`.
test-dolphin: $(LINUX_BIN)
	tools/build.sh . wii CORE=$(CORE)
	$(foreach t,$(CORE_DOLPHIN_TESTS),python3 tests/$(t).py --dol $(WII_DOL) --runner $(LINUX_BIN) \
	  --out $(TEST_OUT)/$(if $(filter dolphin,$(t)),dolphin,dolphin-$(t)) && )true
	python3 tests/http_live.py --wii $(WII_HTTP_TEST) --out $(TEST_OUT)/http-wii

build/wii/obj/$(RC_DIR)/%.o: $(RC_DIR)/%.c $(WII_FLAGS_STAMP)
	@test -n "$(DEVKITPPC)" || { echo "DEVKITPPC is not set (use: tools/build.sh . core-wii)" >&2; exit 1; }
	@mkdir -p $(dir $@)
	$(WII_CC) $(WII_FLAGS) $(RC_DEFS) -I$(RC_DIR)/include -isystem third_party/libretro \
	  -isystem $(DEVKITPRO)/libogc/include -MMD -MP -std=gnu99 -O2 -g -w -c $< -o $@

build/wii/obj/%.o: %.c $(WII_FLAGS_STAMP)
	@test -n "$(DEVKITPPC)" || { echo "DEVKITPPC is not set (use: tools/build.sh . core-wii)" >&2; exit 1; }
	@mkdir -p $(dir $@)
	$(WII_CC) $(WII_FLAGS) $(CPPFLAGS) $(BASE_CFLAGS) -c $< -o $@

clean:
	rm -rf build/linux build/linux-san build/wii

-include $(sort $(LINUX_OBJ:.o=.d) $(SDL2_OBJ:.o=.d) $(WII_OBJ:.o=.d) $(WII_PLAT_OBJ:.o=.d) \
                $(HTTP_CORE_OBJ:.o=.d) \
                $(RC_OBJ:.o=.d) $(WII_RC_OBJ:.o=.d)) \
         $(wildcard $(OUT)/obj/tests/*.d $(OUT)/obj/tests/unit/*.d \
                    $(OUT)/obj/src/platform/common/http_posix.d $(OUT)/obj/src/platform/wii/*.d \
                    build/wii/obj/tests/*.d $(WII_NET_OBJ:.o=.d))
