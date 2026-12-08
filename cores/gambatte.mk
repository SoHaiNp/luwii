# Gambatte (Game Boy, Game Boy Color): what the build needs to know about
# this core (#101). Every core under cores/ has one of these; the checklist
# for a new core is docs/cores.md. Read by the Makefile (included) and by
# tools/build-core.sh (the CORE_MAKEFILE and CORE_TARGET lines only: keep
# them as "NAME := value", one word).

# The core's own libretro Makefile, and its TARGET_NAME (the library it
# makes is <CORE_TARGET>_libretro_<platform>.a).
CORE_MAKEFILE := Makefile.libretro
CORE_TARGET := gambatte

# The core's license, shipped in licenses/ next to the .dol under this name.
# The allow-list for tools/check-licenses.py is dist/wii/licenses/<core>.allow.
CORE_LICENSE := COPYING
CORE_LICENSE_AS := Gambatte-GPL-2.0.txt

# The tests of `make test` that need this core (tests/<name>.py, run with
# the headless runner and the SDL2 program built with it).
CORE_TESTS := cheevos_live acid2 battery

# The tests of `make test-dolphin` (local, not CI): each runs the Wii program
# in Dolphin, as tests/<name>.py --dol.
CORE_DOLPHIN_TESTS := dolphin

# The console on the consoles screen (#115): its name, in large letters on
# its card, and the line under it, the consoles its games are for. Plain
# words, no quotes; the name fits a card in 15 letters.
CORE_CONSOLE := Game Boy
CORE_CONSOLE_SUBTITLE := Game Boy and Game Boy Color

# The console, one short lowercase word: the Wii program keeps this core's
# battery saves in luwii/saves/<CORE_SYSTEM>/<core> (#109), so games of
# different consoles never share one, nor cores of one console whose files
# might differ.
CORE_SYSTEM := gb

# yes: v0.1.0 (Game Boy only) kept every save in luwii/saves; this core
# moves a game's saves from there to its folder when the game starts. Only
# for the core whose saves those were: another would take a Game Boy
# game's save of the same name.
CORE_ADOPTS_OLD_SAVES := yes
