# Frontend builds. The Wii backend (a .dol) arrives with #11; for now the
# Wii target only compiles src/core, to keep it portable.
#
#   make             Linux headless runner -> build/linux/luwii-headless-gambatte
#   make test        build it and run the automated tests (tests/acid2.py)
#   make core-wii    compile src/core with devkitPPC (needs DEVKITPPC; from
#                    the host: tools/build.sh . core-wii)
#   make clean       remove build/linux and build/wii (not the core libraries)
#
#   CORE=<name>      core to link (default: gambatte)
#   LUWII_CFLAGS     extra compiler and linker flags (e.g. sanitizers)
#
# The core library comes from tools/build-core.sh, which this Makefile runs
# when the library is missing. After updating a core, run it again by hand.
#
# Needs GNU make 4.3 or newer (grouped targets, "&:").

CORE ?= gambatte

WARNINGS := -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
            -Wmissing-prototypes -Wformat=2
CFLAGS   := -std=c99 -O2 -g $(WARNINGS) $(LUWII_CFLAGS)
CPPFLAGS := -Isrc -Ithird_party -MMD -MP

CORE_SRC     := $(wildcard src/core/*.c)
HEADLESS_SRC := src/platform/headless/main.c

# ---- Linux ---------------------------------------------------------------

LINUX_BIN := build/linux/luwii-headless-$(CORE)
LINUX_LIB := build/lib/linux/lib$(CORE)_libretro.a
LINUX_COMMON_LIB := build/lib/linux/lib$(CORE)_libretro_common.a
LINUX_OBJ := $(patsubst %.c,build/linux/obj/%.o,$(CORE_SRC) $(HEADLESS_SRC))

.PHONY: all test core-wii clean
all: $(LINUX_BIN)

# Linked with the C++ driver: the cores are C++ (libstdc++).
$(LINUX_BIN): $(LINUX_OBJ) $(LINUX_LIB) $(LINUX_COMMON_LIB)
	$(CXX) $(LUWII_CFLAGS) -o $@ $(LINUX_OBJ) $(LINUX_LIB) $(LINUX_COMMON_LIB) -lm

build/linux/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# Both libraries come from one run of the script.
$(LINUX_LIB) $(LINUX_COMMON_LIB) &:
	tools/build-core.sh $(CORE) linux

test: $(LINUX_BIN)
	python3 tests/acid2.py --runner $(LINUX_BIN)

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
	rm -rf build/linux build/wii

-include $(LINUX_OBJ:.o=.d) $(WII_OBJ:.o=.d)
