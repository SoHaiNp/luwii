# Changelog

Every release of LuWii, newest first. Version numbers follow [Semantic Versioning](https://semver.org); while the version is 0.x, any release may change how things work. The format follows [Keep a Changelog](https://keepachangelog.com).

## [0.3.0] - unreleased

### For players

- **A folder per console for your games** (#113): `luwii/roms/gb/` for Game Boy and Game Boy Color, `luwii/roms/nes/` for the NES, made by LuWii (and in the zip), empty. `luwii/roms/` itself still works as before, for every console: nothing has to move, and LuWii never moves your games. A game in both is listed once.
- **Box art for your games, made on a computer** (#128): `tools/covers.py <card>` puts a cover for each game in `luwii/covers/<console>/`, found by the game's checksum (or its file name) and taken from a folder you give (`--from`, such as RetroArch's thumbnails) or downloaded from libretro-thumbnails. A `.png` of your own, named after the game's file, is used in its place. See [docs/covers.md](docs/covers.md).
- **The game list shows the covers** (#16): a carousel by default (the selected game's cover in the middle, two on each side; left and right one game, up and down ten), or grids of 4×2, 5×2 and 6×3 covers, or the list of names with the selected game's cover. A name under each cover or only the selected one's, a game without a cover shown with its name or the console's, the other covers dimmed or not: `list.layout`, `list.names`, `list.no_cover` and `list.highlight` in `luwii/settings.cfg`, by hand until the settings screen. A name too long scrolls.
- **A game's details** (#16): A on a game shows its cover, its name, its console, its file and whether it has a battery save and save states, with **Play**, **Last state** (from its newest save state, in one press) and **Back** (or B). When the game's in-game save changed after that state, Last state says so and asks before replacing it.
- **A console's games can stay where they are** (#113): `roms.nes=usb:/roms/nes` in `luwii/settings.cfg` (a whole path, the SD card's `sd:/` or a USB drive's `usb:/`) reads that console's games from there, in place of `luwii/roms/nes/`. A folder LuWii cannot read is said on its console's card. Written by hand for now, until the settings screen.

### For developers

- The release zip has a `luwii/roms/<console>/` folder per core (`tools/make-release.py --rom-folder`). The zips' index is kept per folder (`luwii/cache/zips-<console>.txt` for a console's folder). `core/settings` reads and writes `roms.<console>`; `core/game_list` keeps each name's folder; `core/console_list` can say a card's problem. Dolphin case `rom-folders`.
- The cover file (`.cmp`): a 32-byte `LWCV` header and a GX CMPR texture, specified in `docs/covers.md`; `tests/covers.py` in `make test`.
- Covers on the Wii (#16): `core/cover` (the `.cmp` header, a `.png` shrunk, a cover placed in a box; `test_cover`), `core/list_look` (the `list.*` settings), `core/game_list`'s layouts and `lw_game_list_slots`, `platform/wii/covers.c` (read and kept as GX textures) and `lw_wii_video_covers` (drawn under the list's screen, whose alpha shows them). `lw_osd_latin1` and `lw_osd_text_latin1` measure and draw text already in the font's Latin-1. Dolphin case `covers`; the `game-list` case's keys follow the carousel. `--list-layout NAME` shows a layout for one run (a test app per layout on the card).
- A game's details (#16, part 2): in `core/game_list` (`LW_LIST_DETAILS`, `lw_game_list_set_saves`, `lw_game_list_close_details`, `LW_LIST_CONTINUE`); `lw_savestate_find` reads a game's slots from the folder (a `.tmp` alone counts; `lw_savestate_open` starts on its newest; `test_savestate_find`); `platform/wii/list.c` finds the saves, a screen may take HOME (`struct screen`'s `home`), and `lw_wii_game_list` gives the slot to continue from, loaded by `play_game` before the first frame. Last state asks first when the battery save is newer than the state (`struct lw_list_saves` with both files' times, `lw_game_list_save_newer`), unless the battery save is the one inside the state (`lw_state_holds`); Save state hands the battery save's pending changes to the save writer first; `--test-menu-gap N`. Every Dolphin case's `--test-list` presses A twice now (the details, then Play); new case `details`.

## [0.2.0] - 2026-12-09

**The NES joins the Game Boy**, in one program: a screen of consoles, then a game. Also save states, the picture at each console's shape, and LuWii's own screen when it stops working. Tested on a real Wii (CRT over AV, Wii Remote and Classic Controller) and in Dolphin.

### For players

- **NES, Famicom and Famicom Disk System games** through the [FCEUmm](https://github.com/libretro/libretro-fceumm) core (#15), in LuWii itself (#115), each game in its console's emulator. The same HOME menu, battery saves and RetroAchievements; loose `.nes`, `.fds`, `.unf` and `.unif` files or inside a `.zip` (#107); Famicom Disk System games need the BIOS, `disksys.rom`, in `luwii/system/`, and a Classic or GameCube controller: L turns the disk over, R ejects or inserts it (not tried yet). A NES game runs 0.27% slow on a 60 Hz TV (60.10 frames a second on 59.94), with no frame skipped.
- **The picture keeps the shape the core gives** (#106): the NES at its 8:7 pixels fills the Wii's 640-pixel width, about what a real NES fills on a TV (640x448, it was 512x448 with bars), and the Game Boy is 528x432 instead of 480x432: the Wii's pixels are not square (10/11 as wide as tall), so a whole 3x left the Game Boy 9% too narrow on the TV. The height stays a whole multiple of the game's.
- **Battery saves have a folder per console and core** (#109): `luwii/saves/gb/gambatte/` for the Game Boy, `luwii/saves/nes/fceumm/` for the NES. A Game Boy and a NES game with the same name (Tetris 2) no longer share one save. Your Game Boy saves from 0.1.0 move there by themselves, each the first time its game starts (back up `luwii/saves/` first, as before any update).
- **Choose a console, then a game** (#115): LuWii opens on a screen with a card per console (Game Boy, NES), each with its number of games, on the console you played last. A picks it and opens its game list, which starts on that console's last game; HOME in the list goes back to the consoles, and HOME on the consoles back to the Homebrew Channel. A console with no games does not open, and says which files to put in `luwii/roms`. The last game is now kept per console (`luwii/last-game/gb.dat`, `luwii/last-game/nes.dat`) and the last console in `luwii/last-console.dat`; the Game Boy list starts on 0.1.0's last game until you pick another (`luwii/last-game.dat` is read, no longer written).
- **The game list shows a `.zip` only if LuWii can play the game inside** (#114), and only in its console's list.
- **Save states** (#103), in the HOME menu: **Save state** and **Load state**, 10 slots per game (left and right change the slot), each with a picture of its moment and the date it was saved. They are RetroArch's files (`luwii/states/<console>/<core>/<game>.state1` to `.state10`, and a `.png` each), with the achievements' progress inside: LuWii's states load in RetroArch with the same core, and RetroArch's load in LuWii if saved uncompressed (RetroArch's Savestate Compression off) by a version of the core that accepts them. Loading a state also brings back the game's save of that moment, as in RetroArch.
- A `.zip` with no game inside now says "There is no game for this emulator in the zip file." (it named the Game Boy; #101).
- **When LuWii stops working, it says so** (#39): instead of a red screen of numbers, a screen in LuWii's look says that it had to stop, that a report was saved on the SD card (`luwii/crash/1.txt`, then `2.txt`...) and how to send it; RESET on the Wii, or HOME, goes back to the Homebrew Channel. If the report could not be saved, the screen asks for a picture of it instead. The report holds what happened and where, and the log's last lines: never your password or your login token, but those lines name your RetroAchievements user and the games you played, so look at it before you post it.

### Known limits

- **Casual only**, as in 0.1.0: LuWii is not yet approved by RetroAchievements.
- **No encryption:** the password (once, at login) and the token travel over plain HTTP. Use a password you use nowhere else.
- **Only `.zip` archives:** `.7z` is not read.
- **Famicom Disk System games** have not been tried yet, and the **GameCube controller** only in Dolphin.
- **One player only:** every controller plays as player 1, so a NES game's player 2 cannot be played.
- **No Zapper:** light gun games (Duck Hunt) cannot be played.
- **The Wii Remote must be held sideways:** pointing it at the screen does nothing.
- If LuWii is left while the network is stuck (a server name that never resolves), the Wii may freeze on the way back to the Homebrew Channel: hold the power button (#125, not seen so far).

### For developers

- A libretro core that follows the conventions in `docs/cores.md` builds into LuWii with `make CORES="... <name>"`: what the build needs to know about it is in `cores/<name>.mk`, and `docs/cores.md` is the checklist for a new one (#101). Which files are games, and the "No game found" message, follow the cores' extensions.
- A benchmark bench (#18, `docs/benchmark.md`): `--bench N` times N frames of a game on the Wii without waiting for the TV (the core, the picture, the sound, the whole pass: average, median, p99, worst) and writes a report to `luwii/bench/`; `--bench-keys` presses buttons at fixed frames; `tools/bench-wii.sh` runs several games and builds over the network and `tools/bench-table.py` puts the reports in one table.
- `tools/send-wii.sh` passes its arguments to the program: the Homebrew Channel took the first one for the program's path (found with `--bench`, #18).
- The headless runner saves and loads a state at fixed frames (`--state-dir DIR --test-state S,L`), and the Wii program's `--test-menu` takes several scripts separated by `|`, one per time the menu opens (#103).
- **One program holds every core** (#115): `make` and `make wii` link Gambatte and FCEUmm together (`CORES` in the Makefile, default `gambatte fceumm`; `CORE=` is gone). `tools/build-core.sh` prefixes every name a core's libraries define with the core's (`gambatte_retro_run`), the Makefile generates the table of cores (`src/core/cores.h`), and the frontend keeps each core's state apart, initializes every core at the start and gives each game to the core that takes its extension. The programs are `luwii-headless`, `luwii-sdl2` and `luwii.dol`; `apps/luwii-fceumm` is gone, and `CORES=fceumm` builds a test program with one core (`luwii-fceumm`). `test_cores` plays GB, NES, GB, NES in one process. `tools/check-licenses.py` takes `--core` once per core; the program's `licenses/README.txt` is one, `dist/wii/licenses/README.txt`, and each core's `libretro-common` text has the core's name. The RetroAchievements User-Agent follows the game's core.
- `tests/nes.py` (`make test`) tests the NES core with a NES program of our own (picture, battery save, achievements through the memory map, zips), and `make test-dolphin` its Dolphin case (`CORE_DOLPHIN_TESTS` in `cores/<core>.mk`). CI builds, checks and tests both cores.
- The frontend answers `RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE` and `RETRO_ENVIRONMENT_GET_GAME_INFO_EXT` (#107): a core that needs a file path but takes some extensions in memory (FCEUmm) gets zipped games. A core that needs a file path for a zipped game is now refused with a plain error, instead of being given the zip's path.
- The User-Agent carries the core's whole version, spaces and parentheses made safe: `gambatte_libretro/v0.5.0-netlink-b14881d` (it stopped at the first space), `fceumm_libretro/SVN-fb919fb`.
- License texts per core: `dist/wii/licenses/*.txt` go into every program, `dist/wii/licenses/<core>/` into the programs that hold that core (`blipper-MIT.txt` and `libretro-common-gambatte.txt` in `gambatte/`). `tools/check-licenses.py` reads MAME's `license:` tags, no longer takes the FSF notice's own "GNU General Public License" for a second, unversioned license, and takes `file` lines in an allow-list (one file's class, decided by reading it; any license it reads in that file still counts).
- `core/picture.c` places the game's picture (#106): the core's `aspect_ratio` on the screen's pixel shape, unit tested (`test_picture`). `--test-scaler nearest|linear|sharp` on the Wii picks how columns of uneven width are drawn (nearest by default; the filters wait for the settings screen, #36); the Dolphin case `scalers` checks the filtered two. The SDL2 window's height is `--scale` times the game's, its width the core's shape.
- `core/console_list.c` draws the consoles screen (#115, unit tested against `tests/osd/consoles-*.ppm`, `test_console_list`); `cores/<core>.mk` gives each console's name and the line under it (`CORE_CONSOLE`, `CORE_CONSOLE_SUBTITLE`), carried in the table of cores. The Wii program's `--test-consoles KEYS` and `--test-consoles-shot FILE` drive it in tests, and the Dolphin case `consoles` walks consoles -> NES -> its game -> Quit game -> HOME -> consoles -> Game Boy.
- `cores/<core>.mk` names the core's console (`CORE_SYSTEM`) and whether the saves of v0.1.0 are its own (`CORE_ADOPTS_OLD_SAVES`, Gambatte only): the Wii program's saves folder is `luwii/saves/<CORE_SYSTEM>/<core>/`, and `lw_battery_adopt` (`core/battery.h`) moves the old saves there (#109).
- `lw_zip_kinds` (`core/zip.h`) gives from a zip's directory alone the extensions of the files inside, logging below info; `core/zip_index.h` keeps them in `luwii/cache/zips.txt` with each zip's size and time, so the Wii's game list opens a zip only when it is new or changed (#114: 706 zips listed in 0.33 s, 3.0 s the first time, 11.9 s before). The SD card is mounted with a 2 MB cache (libfat's 4 pages were 128 KB): opening 706 zips went from 11.8 s to 2.6 s. Reading a zip's end record tries its last 22 bytes first (no comment, the usual case: one small read instead of 64 KB).
- Crash reports (#39): the Wii program writes `luwii/crash/<n>.txt` and shows its own screen (`core/crash.c`, unit tested as `test_crash`); the PC programs write the same report to stderr on a fatal signal. `tools/symbolize.py REPORT ELF` turns its addresses into functions and lines, after checking the `.elf` is the report's build; CI keeps `luwii-<version>-wii-elf.zip` (the `.elf`, its licenses and its source) for every build, and the release adds it to the draft Release. `--test-crash` plants a null-pointer write (`tests/crash.py`, and the Dolphin case `crash`, which runs with Dolphin's MMU on, `LUWII_DOLPHIN_MMU=1`, and compares the screen through `--test-crash-shot`). The next start logs a report it has not seen yet.
- rcheevos' MD5 functions are renamed at compile time (`rc_md5_*`), as a core may bring its own with the same names (FCEUmm's `md5_finish`, #101).

## [0.1.0] - 2026-12-06

The first public release: **Game Boy and Game Boy Color on a Wii, with RetroAchievements** (casual only, see below). Tested on a real Wii (CRT over AV, Wii Remote and Classic Controller) and in Dolphin.

### For players

- **Games:** Game Boy and Game Boy Color, through the [Gambatte](https://github.com/libretro/gambatte-libretro) core, from `luwii/roms/` on the SD card (or a USB drive):
  - loose `.gb`, `.gbc` and `.dmg` files, or **inside a `.zip`** (#81);
  - a zip and a loose game with the same name (`Tetris.zip`, `Tetris.gb`) share one save, and RetroAchievements knows a game the same zipped or not.
- **A game list** when LuWii starts (#78). It opens on the last game played.
- **The HOME menu** in a game (#79): Resume, Achievements, Reset, Quit game (back to the list). The game is paused under it.
- **Battery saves** (`.srm`) and the **cartridge clock** (`.rtc`, Pokémon Gold and Silver) in `luwii/saves/` (#30):
  - written a moment after the game changes them, and on exit;
  - never left half-written by a power cut;
  - Reset keeps the clock running (#80).
- **RetroAchievements** (#59, #80, #92):
  - log in on the Wii itself with an on-screen keyboard (HOME → Achievements);
  - only the login token is kept on the card;
  - a popup for each unlock;
  - Achievements On or Off, remembered;
  - with no account, the Wii's network is never started;
  - if the network or the server does not answer, LuWii tries again by itself, waiting longer each time ("Login failed: trying again").
- **Controllers:**
  - the Wii Remote, held sideways;
  - the Classic Controller;
  - the GameCube controller (Start + Z held for HOME), tried in Dolphin only so far.
- **A health overlay:** frame rate, timings, memory and network. L + R, or A + B on the Wii Remote, held for a second (#13).
- **Logs:** `luwii/luwii.log` and the four before it, for reporting problems (#62, #73).

### Known limits

- **Casual only:** LuWii is not yet approved by RetroAchievements, so it plays in casual (softcore) mode only.
- **No encryption:** the Wii has no TLS. The password (once, at login) and the token travel over **plain HTTP**. Use a password you use nowhere else.
- **Only `.zip` archives:** `.7z` is not read.
- **Game Boy only** for now: other systems come in later releases.
- **The Wii Remote must be held sideways:** pointing it at the screen does nothing.

### For developers

- **The same frontend builds for Linux** (SDL2 window, headless test runner), with RetroAchievements (#29, #31, #43).
- **Tests:**
  - picture tests against dmg-acid2 and cgb-acid2;
  - battery saves;
  - a stand-in RetroAchievements server;
  - Dolphin cases;
  - all also run with AddressSanitizer and UndefinedBehaviorSanitizer (#34).
- **A license check** of everything linked into the Wii program, in CI (#54).
- **The release zip** is made by `make release`; CI builds it from a `v*` tag into a draft GitHub Release (#82).

[0.2.0]: https://github.com/SoHaiNp/luwii/releases/tag/v0.2.0
[0.1.0]: https://github.com/SoHaiNp/luwii/releases/tag/v0.1.0
