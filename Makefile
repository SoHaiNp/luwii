# Frontend builds. The Wii backend (a .dol) arrives with #11; for now the
# Wii target only compiles src/core, to keep it portable.
#
#   make             Linux programs -> build/linux/luwii-headless-gambatte (no
#                    window, for tests) and build/linux/luwii-sdl2-gambatte
#                    (window, sound, keyboard and controller; needs libsdl2-dev)
#   make test        build them and run the automated tests
#   make core-wii    compile src/core with devkitPPC (needs DEVKITPPC; from
#                    the host: tools/build.sh . core-wii)
#   make SANITIZE=1  the same programs (and `make SANITIZE=1 test`) with
#                    AddressSanitizer and UndefinedBehaviorSanitizer, the core
#                    included, in build/linux-san/: any memory error or
#                    undefined behaviour stops the program with a report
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
#   CORE=<name>      core to link (default: gambatte)
#   LUWII_CFLAGS     extra compiler and linker flags (e.g. sanitizers)
#
# The core library comes from tools/build-core.sh, which this Makefile runs
# when the library is missing. After updating a core, run it again by hand.
#
# Needs GNU make 4.3 or newer (grouped targets, "&:").

CORE ?= gambatte

# Sanitizer builds go to their own folders, so they never mix with the normal
# objects. The flags must match SAN_FLAGS in tools/build-core.sh (linux-san).
ifeq ($(SANITIZE),1)
PLATFORM  := linux-san
SAN_FLAGS := -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
# Stop at the first error, with stack traces; tests/lsan.supp lists leaks in
# system libraries (not ours) that LeakSanitizer reports at exit.
export ASAN_OPTIONS  := halt_on_error=1:detect_leaks=1
export UBSAN_OPTIONS := halt_on_error=1:print_stacktrace=1
export LSAN_OPTIONS  := suppressions=$(CURDIR)/tests/lsan.supp:print_suppressions=0
else
PLATFORM  := linux
SAN_FLAGS :=
endif
OUT        := build/$(PLATFORM)
LINK_FLAGS := $(SAN_FLAGS) $(LUWII_CFLAGS)

WARNINGS := -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
            -Wmissing-prototypes -Wformat=2
CFLAGS   := -std=c99 -O2 -g $(WARNINGS) $(SAN_FLAGS) $(LUWII_CFLAGS)
CPPFLAGS := -Isrc -Ithird_party -MMD -MP

CORE_SRC     := $(wildcard src/core/*.c)
CLI_SRC      := src/platform/common/cli.c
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

# SDL2 headers as system headers (-isystem): their warnings are not ours.
SDL2_CFLAGS := $(patsubst -I%,-isystem %,$(shell pkg-config --cflags sdl2 2>/dev/null))
SDL2_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null)

UNIT_TESTS := $(OUT)/test_audio_ring

.PHONY: all test core-wii clean compile-commands
# The editor database describes the normal build only.
all: $(LINUX_BIN) $(SDL2_BIN) $(if $(SAN_FLAGS),,compile_commands.json)

# Linked with the C++ driver: the cores are C++ (libstdc++).
$(LINUX_BIN): $(LINUX_OBJ) $(CORE_LIBS)
	$(CXX) $(LINK_FLAGS) -o $@ $(LINUX_OBJ) $(CORE_LIBS) -lm

$(SDL2_BIN): $(SDL2_OBJ) $(CORE_LIBS)
	$(CXX) $(LINK_FLAGS) -o $@ $(SDL2_OBJ) $(CORE_LIBS) $(SDL2_LIBS) -lm

$(OUT)/obj/src/platform/sdl2/%.o: CPPFLAGS += $(SDL2_CFLAGS)
$(OUT)/obj/src/platform/sdl2/%.o: | sdl2-check

.PHONY: sdl2-check
sdl2-check:
	@pkg-config --exists sdl2 || { echo "SDL2 not found: install libsdl2-dev (Debian, Ubuntu, Pop!_OS)" >&2; exit 1; }

$(OUT)/test_audio_ring: $(OUT)/obj/tests/unit/test_audio_ring.o $(OUT)/obj/src/core/audio_ring.o
	$(CC) $(LINK_FLAGS) -o $@ $^

$(OUT)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# Both libraries come from one run of the script.
$(LINUX_LIB) $(LINUX_COMMON_LIB) &:
	tools/build-core.sh $(CORE) $(PLATFORM)

# The SDL2 check runs with SDL's dummy video and audio drivers: no window
# opens and no sound plays; the picture goes through SDL's software renderer
# and is read back from the window.
test: $(LINUX_BIN) $(SDL2_BIN) $(UNIT_TESTS)
	@for t in $(UNIT_TESTS); do $$t || exit 1; done
	python3 tests/acid2.py --runner $(LINUX_BIN) --sdl2 $(SDL2_BIN)

# ---- Editor support ----------------------------------------------------------

# Folders as prerequisites: their time changes when a file is added or removed.
SRC_DIRS := $(shell find src tests/unit spikes -type d -not -path '*/build*' 2>/dev/null)
# The devkitPro copy's stamp: the Wii entries appear (or change) with it.
IDE_STAMP := $(wildcard $(or $(LUWII_DEVKITPRO),$(HOME)/.local/share/luwii/devkitpro)/.image-id)
COMPILE_DB_CMD = python3 tools/compile-commands.py --out compile_commands.json \
                 $(LINUX_BIN) $(SDL2_BIN) $(UNIT_TESTS) \
                 || echo "warning: compile_commands.json not written (needs Python 3)" >&2

compile_commands.json: Makefile tools/compile-commands.py $(SRC_DIRS) $(IDE_STAMP)
	@$(COMPILE_DB_CMD)

compile-commands:
	@$(COMPILE_DB_CMD)

# ---- Wii (compile check of the platform-independent code) -----------------

WII_CC    := $(DEVKITPPC)/bin/powerpc-eabi-gcc
WII_FLAGS := -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float
WII_OBJ   := $(patsubst %.c,build/wii/obj/%.o,$(CORE_SRC))

core-wii: $(WII_OBJ)

build/wii/obj/%.o: %.c
	@test -n "$(DEVKITPPC)" || { echo "DEVKITPPC is not set (use: tools/build.sh . core-wii)" >&2; exit 1; }
	@mkdir -p $(dir $@)
	$(WII_CC) $(WII_FLAGS) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -rf build/linux build/linux-san build/wii

-include $(sort $(LINUX_OBJ:.o=.d) $(SDL2_OBJ:.o=.d) $(WII_OBJ:.o=.d)) \
         $(OUT)/obj/tests/unit/test_audio_ring.d
