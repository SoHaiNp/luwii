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

# The tests of `make test` that need this core (tests/<name>.py, run with
# the headless runner and the SDL2 program built with it).
CORE_TESTS := nes

# The tests of `make test-dolphin` (local, not CI): each runs the Wii program
# in Dolphin, as tests/<name>.py --dol.
CORE_DOLPHIN_TESTS := nes

# The console on the consoles screen (#115): its name, in large letters on
# its card, and the line under it, the consoles its games are for. Plain
# words, no quotes; the name fits a card in 15 letters.
CORE_CONSOLE := NES
CORE_CONSOLE_SUBTITLE := NES and Famicom

# The console, one short lowercase word: the Wii program keeps this core's
# battery saves in luwii/saves/<CORE_SYSTEM>/<core> (#109), so games of
# different consoles never share one, nor cores of one console whose files
# might differ.
CORE_SYSTEM := nes

# No: the saves of v0.1.0 in luwii/saves are the Game Boy's (see
# cores/gambatte.mk).
CORE_ADOPTS_OLD_SAVES := no
