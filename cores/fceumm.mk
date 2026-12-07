# FCEUmm (NES, Famicom, Famicom Disk System): what the build needs to know
# about this core (#15; chosen over QuickNES on a real Wii, #102). The
# checklist for a core is docs/cores.md. Read by the Makefile (included) and
# by tools/build-core.sh (the CORE_MAKEFILE and CORE_TARGET lines only: keep
# them as "NAME := value", one word).

# The core's own libretro Makefile, and its TARGET_NAME (the library it
# makes is <CORE_TARGET>_libretro_<platform>.a).
CORE_MAKEFILE := Makefile.libretro
CORE_TARGET := fceumm

# The core's license, shipped in licenses/ next to the .dol under this name.
# The allow-list for tools/check-licenses.py is dist/wii/licenses/<core>.allow.
CORE_LICENSE := Copying
CORE_LICENSE_AS := FCEUmm-GPL-2.0.txt

# The Homebrew Channel folder: apps/<CORE_APP>. Only "luwii" goes into the
# release zip; this core's app is for testing, until the launcher (M7).
CORE_APP := luwii-fceumm

# The tests of `make test` that need this core (tests/<name>.py, run with
# the headless runner and the SDL2 program built with it).
CORE_TESTS := nes

# The tests of `make test-dolphin` (local, not CI): each runs the Wii program
# in Dolphin, as tests/<name>.py --dol.
CORE_DOLPHIN_TESTS := nes
