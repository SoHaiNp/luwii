# Adding a core

LuWii builds one program per core (`CORE=<name>`, default `gambatte`): our frontend and one libretro core, linked statically (see [architecture.md](architecture.md)). This page is the checklist for a new one. FCEUmm (NES, #15) is the second core built this way; its app, `apps/luwii-fceumm`, is for testing until the launcher (M7).

## What the core must be

- **A libretro core in C or C++** with a libretro Makefile (usually `Makefile.libretro`) that builds a static library with `platform=wii` and with `platform=unix STATIC_LINKING=1`, takes `TARGET=` for the library's name, keeps its copy of libretro-common in `LIBRETRO_COMM_DIR`, and lists its objects in `OBJECTS` (libretro-common's are picked from there: without them the build stops at "no libretro-common objects found"). `tools/build-core.sh` relies on all five (the libretro convention; Gambatte and FCEUmm follow it).
- **A license that may be linked with libogc into one `.dol`**, and that LuWii can ship as source (GPL-2.0, as Gambatte's, is fine; see `THIRD_PARTY.md`). A license question stops the core until it is answered.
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
   | `CORE_APP` | the Homebrew Channel folder, `apps/<CORE_APP>`; `luwii-<name>` for a new core (below) |
   | `CORE_TESTS` | the tests of `make test` that run with this core (`tests/<name>.py`); may be empty |
   | `CORE_SYSTEM` | the console, one lowercase word (`gb`, `nes`): the Wii program keeps the core's battery saves in `luwii/saves/<CORE_SYSTEM>/<name>/` (#109). Cores of one console never share saves, since their files may differ |
   | `CORE_ADOPTS_OLD_SAVES` | `yes` only for Gambatte: the saves of v0.1.0, all in `luwii/saves/`, are its own, and move to its folder as each game starts. `no` for any new core |
   | `CORE_DOLPHIN_TESTS` | the tests of `make test-dolphin` (`tests/<name>.py --dol`): Gambatte's `dolphin`, FCEUmm's `nes`; may be empty |

   `tools/build-core.sh` reads `CORE_MAKEFILE` and `CORE_TARGET` with `sed`: keep those two as `NAME := value`, one word.

3. **Build it for the PC:** `make CORE=<name>` builds the core (out of tree, under `build/cores/<name>/`) and `build/linux/luwii-headless-<name>` and `luwii-sdl2-<name>`. Then run a game:

   ```sh
   build/linux/luwii-headless-<name> --frames 120 --hash-every 60 --dump frame.ppm game.ext
   ```

   The log's `loaded` line gives the size, the frame rate and the sample rate; the dump is the last frame.

4. **Build it for the Wii:** `tools/build.sh . wii CORE=<name>` makes `build/wii/luwii-<name>.dol` and `build/wii/apps/<CORE_APP>/`, whose `meta.xml` says `LuWii (<name>)` in the Homebrew Channel. Run it in Dolphin (`tools/run-dolphin.sh build/wii/luwii-<name>.dol`; `LUWII_DOLPHIN_PROFILE` keeps it apart from the development profile), then on a real Wii (see [running.md](running.md)).

5. **Licenses:** write `dist/wii/licenses/<name>.allow` (start from `gambatte.allow`: which license classes the core's files may carry, and the archives the `.dol` links) and record the core's other parts (a resampler, a copy of a library) in `THIRD_PARTY.md`. `make check-licenses CORE=<name>` (after the Wii build) must pass. Each `.allow` line is a license decision: say so in the pull request. A file whose notice the check cannot read (a bare "licensed under the GPL", a "copyright" that is a parameter's name) gets a `file` line with its class, once you have read the file; any other license the check reads in it, and a red flag, still fail. The license texts: the ones every program carries (ours, the system libraries') are `dist/wii/licenses/*.txt`; the core's own go in `dist/wii/licenses/<name>/`: a `README.txt` saying what the program is made of and under which license it is shipped, and the texts of the core's parts (see `fceumm/`). `make wii` copies both into the app's `licenses/`, with the core's license file (`CORE_LICENSE`).

6. **Tests:** list in `CORE_TESTS` the core tests that apply, and add the core's own (a free test ROM, never a commercial game; see [testing.md](testing.md)). With `make test CORE=<name>`, the unit tests run as always and the core tests run with this core's programs. `CORE_DOLPHIN_TESTS` names the ones `make test-dolphin CORE=<name>` runs on the Wii program. Add the core to CI (`.github/workflows/build.yml`: its Wii program and license check, `make CORE=<name> test`, the same with `SANITIZE=1`).

## Before it ships

The build working is the start. For a core that goes to players:

- **License and upstream.** The core's license read in full and recorded in `THIRD_PARTY.md`, with the commit the submodule is pinned to. Before proposing any change to the core's project, read its CONTRIBUTING and AI policy (AGENTS.md, "Upstream etiquette"); a fix we need meanwhile goes in `cores/overrides/<name>/`.
- **The allow-list** (`dist/wii/licenses/<name>.allow`, step 5) and `make check-licenses CORE=<name>` passing.
- **RetroAchievements.** The game is identified by its hash, and the console comes from the server's answer (`src/core/cheevos.c`). The achievements then read the console's memory through rcheevos' `rc_libretro`, from the core's memory map (`RETRO_ENVIRONMENT_SET_MEMORY_MAPS`) or its `retro_get_memory_data`. Check it with `--log-level ra=debug`: "memory for system N: … bytes in … regions" is right; "the core exposes no memory for system N" means no achievement can unlock. Then unlock one for real on a game of that console, and compare with RetroArch on the same game.
- **The User-Agent** names the core from `retro_system_info` (`LuWii/<v> (<platform>) <core>_libretro/<core version> rcheevos/<v>`, `src/core/cheevos.c`): check that the core's name and version come out readable.
- **Battery saves** use `RETRO_MEMORY_SAVE_RAM` (`.srm`) and `RETRO_MEMORY_RTC` (`.rtc`) when the core gives them (`src/core/battery.h`). Check with a game that saves: save, quit, start again; and a game of the same name zipped and loose shares the save.
- **Reference tests with a negative control:** a free test ROM whose expected picture or hash is known, run in `make test` (`CORE_TESTS`), and a changed reference that the test must catch (see [testing.md](testing.md)).
- **Benchmark numbers** on a real Wii ([benchmark.md](benchmark.md)), so a core is chosen on measurements.

## What follows the core by itself

- **Which files are games:** the game list and the first game of a test run take the files with an extension the core gives (`retro_system_info.valid_extensions`) or `.zip` (`src/core/extensions.h`); in a zip, the first file with one of the core's extensions is the game.
- **The "no game" message** names them: "No game found: put a .fds, .nes, .unf, .unif or .zip file in luwii/roms."
- **The achievements:** rcheevos finds the console from the game's hash, and the User-Agent names the core (`<core>_libretro/<version>`).
- **The frame rate, the sound's rate and the picture's size**, from the core.
- **The picture's shape:** the core's `aspect_ratio` (0: square pixels), at its height a whole multiple of the frame's, on the screen's own pixel shape (the Wii's are 10/11 as wide as tall; #106, `src/core/picture.h`); followed when the core changes its geometry.

## What does not (yet)

- **The release zip carries only `apps/luwii`** (the Gambatte program): `make release` refuses another `CORE_APP`. Another core's app is for testing until the launcher (M7) starts the per-core programs.
- **The Homebrew Channel description** (`dist/wii/meta.xml`) is the release's, the Game Boy's: another core's app gets its name and one line saying which core it runs (the Makefile, `$(WII_APP)/meta.xml`).
- **A core that opens zips itself** cannot get one: LuWii opens every `.zip` and hands the core the game inside. A core that needs a file path (`need_fullpath`) cannot be given a zipped game ("a game in a zip cannot be given"), unless it asks for that extension's games in memory with `RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE` and reads them with `RETRO_ENVIRONMENT_GET_GAME_INFO_EXT`, as FCEUmm does (#107). That gives it the game's bytes, its folder, the zip's name (as RetroArch) and the game's own extension. At most 8 rules, each list under 64 characters: a longer set is refused whole, and the core loads as its `need_fullpath` says.
- **Games in a zip are at most 8 MB** (`LW_ZIP_GAME_MAX`, the largest Game Boy cartridge); a core with larger games needs it raised.
- **The controls were laid out for the Game Boy** (the NES has the same buttons): each controller is mapped once to libretro's joypad (`src/platform/wii/input.c`: the sideways Wii Remote's 2 and 1 are A and B; the Classic's and GameCube's X, Y, L and R pass on as they are), with no mapping per core. The health overlay is toggled with L + R (A + B on the Wii Remote), which a core that uses those buttons would also see. The player's guide in the Wiki describes the Game Boy's.

## Problems met

- **A frame rate a little off the TV's.** The pacing (`src/core/pace.h`) runs one core frame per refresh when the two are within 2%, the sound following. FCEUmm asks for 60.10 Hz, the Wii's 60 Hz modes give 59.94: the game and its sound run 0.27% slow, and no frame is skipped or shown twice. On a real Wii (Akumajou Densetsu, 2:19): 8360 frames in 139.47 s, 0 missed refreshes, 0 frames not shown, no sound dropped or refilled.

- **Duplicate symbols.** Everything is one static program, so a core's global names meet ours and the libraries'. FCEUmm's MD5 has a `md5_finish` (with `md5_starts` and `md5_update`), as rcheevos' (with `md5_init` and `md5_append`): the link stopped at "multiple definition of md5_finish". The Makefile renames rcheevos' three at compile time (`RC_DEFS`), so no core can meet them. Fix a clash on our side, or with a file in `cores/overrides/<name>/` (copied over the core's own before its build), never in the submodule.
- **Core files replaced.** `cores/overrides/<name>/` also holds our replacements for files whose license cannot ship, as Gambatte's GPL-3.0 `cc_resampler` (see `THIRD_PARTY.md`).
