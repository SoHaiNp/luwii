# Adding a core

LuWii is one program with every core in it (#115): our frontend and the libretro cores of `CORES` in the Makefile (default `gambatte fceumm`: Game Boy and NES), linked statically (see [architecture.md](architecture.md)). `tools/build-core.sh` prefixes each core's names with the core's (`retro_run` becomes `fceumm_retro_run`), and the frontend calls each core through a table the Makefile generates (`src/core/cores.h`). Each game goes to the core that takes its extension. This page is the checklist for a new core.

## What the core must be

- **A libretro core in C or C++** with a libretro Makefile (usually `Makefile.libretro`) that builds a static library with `platform=wii` and with `platform=unix STATIC_LINKING=1`, takes `TARGET=` for the library's name, keeps its copy of libretro-common in `LIBRETRO_COMM_DIR`, and lists its objects in `OBJECTS` (libretro-common's are picked from there: without them the build stops at "no libretro-common objects found"). `tools/build-core.sh` relies on all five (the libretro convention; Gambatte and FCEUmm follow it).
- **A license that may be linked with libogc and the other cores into one `.dol`**, and that LuWii can ship as source. The program is GPL-2.0-only (Gambatte's), so a new core's license must allow that: GPL-2.0-or-later, as FCEUmm's, or a permissive one (MIT, BSD, zlib) is fine; GPL-3.0 and non-commercial licenses are not (see `THIRD_PARTY.md`). A core that cannot share the program would need a program of its own, which LuWii cannot start yet (M8). A license question stops the core until it is answered.
- **Extensions of its own.** A game goes to the first core of `CORES` that lists its extension (`retro_system_info.valid_extensions`): a second core for a console already in the program would get none of its games.
- **Pixels in a format the frontend draws:** XRGB8888, RGB565 or 0RGB1555 (all three are drawn on the Wii and on the PC).

## Steps

1. **The source, as a submodule** under `cores/<name>/`, at a fixed commit (`git submodule add <url> cores/<name>`).

2. **`cores/<name>.mk`**: what the build needs to know about the core. `make` refuses a core without one, and so does `tools/build-core.sh`. Copy `cores/gambatte.mk`:

   | Line | |
   |---|---|
   | `CORE_MAKEFILE` | the core's libretro Makefile, e.g. `Makefile.libretro` |
   | `CORE_TARGET` | its `TARGET_NAME`: the library it makes is `<CORE_TARGET>_libretro_<platform>.a` |
   | `CORE_LICENSE` | the core's license file, e.g. `COPYING` |
   | `CORE_LICENSE_AS` | the name it is shipped under in `licenses/`, e.g. `Gambatte-GPL-2.0.txt` |
   | `CORE_TESTS` | the tests of `make test` that run with this core (`tests/<name>.py`); may be empty |
   | `CORE_SYSTEM` | the console, one lowercase word (`gb`, `nes`): the Wii program keeps the core's battery saves in `luwii/saves/<CORE_SYSTEM>/<name>/` (#109). Cores of one console never share saves, since their files may differ |
   | `CORE_CONSOLE` | the console's name on the consoles screen (#115), in large letters on its card: `Game Boy`, `NES`. Plain words, no quotes; with two cards, at most 15 letters show (9 with three) |
   | `CORE_CONSOLE_SUBTITLE` | the line under it, the consoles its games are for: `Game Boy and Game Boy Color`, `NES and Famicom` |
   | `CORE_ADOPTS_OLD_SAVES` | `yes` only for Gambatte: the saves of v0.1.0, all in `luwii/saves/`, are its own, and move to its folder as each game starts. `no` for any new core |
   | `CORE_DOLPHIN_TESTS` | the tests of `make test-dolphin` (`tests/<name>.py --dol`): Gambatte's `dolphin`, FCEUmm's `nes`; may be empty |

   `tools/build-core.sh` reads `CORE_MAKEFILE` and `CORE_TARGET` with `sed`: keep those two as `NAME := value`, one word.

3. **Build it for the PC, alone first:** `make CORES=<name>` builds the core (out of tree, under `build/cores/<name>/`, its names prefixed) and `build/linux/luwii-<name>-headless` and `luwii-<name>-sdl2`, with that core only. Then run a game:

   ```sh
   build/linux/luwii-<name>-headless --frames 120 --hash-every 60 --dump frame.ppm game.ext
   ```

   The log's `loaded ... with <name>` line gives the size, the frame rate and the sample rate; the dump is the last frame. `build-core.sh` stops if a name of the core is left without the prefix, or if the core has no `retro_run`.

4. **Build it for the Wii, alone:** `tools/build.sh . wii CORES=<name>` makes `build/wii/luwii-<name>.dol` and `build/wii/apps/luwii-<name>/`, whose `meta.xml` says `LuWii (<name>)` in the Homebrew Channel. Run it in Dolphin (`tools/run-dolphin.sh build/wii/luwii-<name>.dol`; `LUWII_DOLPHIN_PROFILE` keeps it apart from the development profile), then on a real Wii (see [running.md](running.md)).

5. **Into the program:** add the core to `DEFAULT_CORES` in the Makefile. `make` and `tools/build.sh . wii` then build `luwii` with every core; the log's first lines name each (`core Gambatte ... (gb: gb|gbc|dmg)`), and the game list shows every core's games. `tests/unit/test_cores.c` checks GB and NES games in turn in one process; a new core's game belongs there too.

6. **Licenses:** write `dist/wii/licenses/<name>.allow` (start from `gambatte.allow`: which license classes the core's files may carry, and the archives the `.dol` links) and record the core's other parts (a resampler, a copy of a library) in `THIRD_PARTY.md`. `make check-licenses` (after the Wii build) must pass: it checks the program against every core's allow-list, and a license class passes only if every core's list allows it. Each `.allow` line is a license decision: say so in the pull request. A file whose notice the check cannot read (a bare "licensed under the GPL", a "copyright" that is a parameter's name) gets a `file` line with its class, once you have read the file; any other license the check reads in it, and a red flag, still fail. The license texts: the ones every program carries (ours, the system libraries') are `dist/wii/licenses/*.txt`, with the program's `README.txt` (what it is made of and under which license it is shipped: add the core and its parts there); the core's own go in `dist/wii/licenses/<name>/`, named so that no other core's text has the same name (as `libretro-common-<name>.txt`: they all go into one folder, and `make wii` stops if two share a name). `make wii` copies them into the app's `licenses/`, with the core's license file (`CORE_LICENSE`), and `make release` checks that each core's is there.

7. **Tests:** list in `CORE_TESTS` the core tests that apply, and add the core's own (a free test ROM, never a commercial game; see [testing.md](testing.md)). `make test` runs the unit tests and every core's tests, with the one program. `CORE_DOLPHIN_TESTS` names the ones `make test-dolphin` runs on the Wii program. Add the core to CI (`.github/workflows/build.yml`: a `tools/build-core.sh <name> wii` and `<name> linux` line).

## Before it ships

The build working is the start. For a core that goes to players:

- **License and upstream.** The core's license read in full and recorded in `THIRD_PARTY.md`, with the commit the submodule is pinned to. Before proposing any change to the core's project, read its CONTRIBUTING and AI policy (AGENTS.md, "Upstream etiquette"); a fix we need meanwhile goes in `cores/overrides/<name>/`.
- **The allow-list** (`dist/wii/licenses/<name>.allow`, step 6) and `make check-licenses` passing.
- **RetroAchievements.** The game is identified by its hash, and the console comes from the server's answer (`src/core/cheevos.c`). The achievements then read the console's memory through rcheevos' `rc_libretro`, from the core's memory map (`RETRO_ENVIRONMENT_SET_MEMORY_MAPS`) or its `retro_get_memory_data`. Check it with `--log-level ra=debug`: "memory for system N: … bytes in … regions" is right; "the core exposes no memory for system N" means no achievement can unlock. Then unlock one for real on a game of that console, and compare with RetroArch on the same game.
- **The User-Agent** names the core from `retro_system_info` (`LuWii/<v> (<platform>) <core>_libretro/<core version> rcheevos/<v>`, `src/core/cheevos.c`): check that the core's name and version come out readable.
- **Battery saves** use `RETRO_MEMORY_SAVE_RAM` (`.srm`) and `RETRO_MEMORY_RTC` (`.rtc`) when the core gives them (`src/core/battery.h`). Check with a game that saves: save, quit, start again; and a game of the same name zipped and loose shares the save.
- **Reference tests with a negative control:** a free test ROM whose expected picture or hash is known, run in `make test` (`CORE_TESTS`), and a changed reference that the test must catch (see [testing.md](testing.md)).
- **Benchmark numbers** on a real Wii ([benchmark.md](benchmark.md)), so a core is chosen on measurements.

## What follows the core by itself

- **Which files are games:** each console's game list takes the files with an extension its core gives (`retro_system_info.valid_extensions`) or a `.zip` holding one (`src/core/extensions.h`, #114), and its card on the consoles screen counts them; the first game of a test run takes every core's (`lw_frontend_extensions`). In a zip, the first file with one of those extensions is the game (picked in a list, one of that list's console), and it goes to the core that takes that extension.
- **Its card on the consoles screen** (#115): `CORE_CONSOLE` and `CORE_CONSOLE_SUBTITLE`, and the message when it has no games ("Put a .fds, .nes, .unf, .unif or .zip file in luwii/roms/nes."). Its last game is kept in `luwii/last-game/<CORE_SYSTEM>.dat`.
- **Its games' folder** (#113): `luwii/roms/<CORE_SYSTEM>/`, made at start and in the release zip (`make release` passes `--rom-folder <CORE_SYSTEM>` for each core), or `roms.<CORE_SYSTEM>` in `luwii/settings.cfg`; `luwii/roms/` itself is read too. See [Running](running.md#on-a-wii) ("Where the Wii looks for games").
- **The "no game" message** names the consoles' folders: "No game found: put games in luwii/roms/gb or luwii/roms/nes." (a program of one core: "put a .gb, .gbc, .dmg or .zip file in luwii/roms/gb.").
- **Its folders on the Wii:** `luwii/saves/<CORE_SYSTEM>/<name>/` and `luwii/states/<CORE_SYSTEM>/<name>/`, for each game the core plays.
- **The achievements:** rcheevos finds the console from the game's hash, and the User-Agent names the core (`<core>_libretro/<version>`).
- **The frame rate, the sound's rate and the picture's size**, from the core.
- **The picture's shape:** the core's `aspect_ratio` (0: square pixels), at its height a whole multiple of the frame's, on the screen's own pixel shape (the Wii's are 10/11 as wide as tall; #106, `src/core/picture.h`); followed when the core changes its geometry.

## What does not (yet)

- **The release zip carries only `apps/luwii`**, with every core: `make release` refuses a program of other `CORES` (those are for testing).
- **The Homebrew Channel description** (`dist/wii/meta.xml`) names the consoles and extensions by hand: add the core's. A program of other `CORES` gets its name and one line saying which cores it holds (the Makefile, `$(WII_APP)/meta.xml`).
- **One core per console in the menus:** the consoles screen has a card per core. Two cores of one console would show two cards with the same name; there is no way to pick a core for a console yet. The cards share one row, narrower with each console: with three, a name past 9 letters is cut (the launcher of M7, #16, replaces the screen).
- **A core that opens zips itself** cannot get one: LuWii opens every `.zip` and hands the core the game inside. A core that needs a file path (`need_fullpath`) cannot be given a zipped game ("a game in a zip cannot be given"), unless it asks for that extension's games in memory with `RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE` and reads them with `RETRO_ENVIRONMENT_GET_GAME_INFO_EXT`, as FCEUmm does (#107). That gives it the game's bytes, its folder, the zip's name (as RetroArch) and the game's own extension. At most 8 rules, each list under 64 characters: a longer set is refused whole, and the core loads as its `need_fullpath` says.
- **Games in a zip are at most 8 MB** (`LW_ZIP_GAME_MAX`, the largest Game Boy cartridge); a core with larger games needs it raised.
- **The controls were laid out for the Game Boy** (the NES has the same buttons): each controller is mapped once to libretro's joypad (`src/platform/wii/input.c`: the sideways Wii Remote's 2 and 1 are A and B; the Classic's and GameCube's X, Y, L and R pass on as they are), with no mapping per core. The health overlay is toggled with L + R (A + B on the Wii Remote), which a core that uses those buttons would also see. The player's guide in the Wiki describes the Game Boy's.

## Problems met

- **A frame rate a little off the TV's.** The pacing (`src/core/pace.h`) runs one core frame per refresh when the two are within 2%, the sound following. FCEUmm asks for 60.10 Hz, the Wii's 60 Hz modes give 59.94: the game and its sound run 0.27% slow, and no frame is skipped or shown twice. On a real Wii (Akumajou Densetsu, 2:19): 8360 frames in 139.47 s, 0 missed refreshes, 0 frames not shown, no sound dropped or refilled.

- **Duplicate symbols.** Everything is one static program, so a core's global names would meet ours, the libraries' and the other cores' (two cores share hundreds: the libretro API, libretro-common, option tables). FCEUmm's MD5 has a `md5_finish` (with `md5_starts` and `md5_update`), as rcheevos' (with `md5_init` and `md5_append`): the link stopped at "multiple definition of md5_finish" (#101). Since #115, `tools/build-core.sh` prefixes every name a core's libraries define (`objcopy --redefine-syms`), so a core meets no one; rcheevos' three are still renamed at compile time (`RC_DEFS`). A name a core only uses (the C library's, libstdc++'s) is not touched. Fix any other clash on our side, or with a file in `cores/overrides/<name>/` (copied over the core's own before its build), never in the submodule.
- **A core that leaks at each game.** Every core stays initialized for the whole run, and each game is a `retro_load_game` and `retro_unload_game`. Gambatte makes its audio resampler (about 10.8 KB) at each `retro_load_game` without freeing the last game's: each Game Boy game after the first leaks one. `tests/unit/test_cores.c`, which loads a GB game twice, has its own suppression for it (`tests/lsan-test-cores.supp`), never `tests/lsan.supp`.
- **Core files replaced.** `cores/overrides/<name>/` also holds our replacements for files whose license cannot ship, as Gambatte's GPL-3.0 `cc_resampler` (see `THIRD_PARTY.md`).
