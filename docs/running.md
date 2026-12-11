# Running

Three places run the same frontend: Linux (SDL2, the fastest to test on), Dolphin, and a real Wii. Players install from a release instead: see the [Wiki](https://github.com/SoHaiNp/luwii/wiki).

## On Linux

With a ROM of your own in the git-ignored `roms/` folder:

```sh
build/linux/luwii-sdl2 roms/<game>.gb
```

`--help` lists every option. The ones used most:

| Option | |
|---|---|
| `--scale N` | the window's height, in whole multiples of the game's (1 to 10, default 4; its width follows the core's aspect ratio; the window can be resized) |
| `--fullscreen` | start in full screen (F11 toggles) |
| `--save-dir DIR` | battery saves there (default: next to the ROM) |
| `--system-dir DIR` | the BIOS folder (default: none) |
| `--option KEY=VAL` | a core option; an unknown name or value is an error |
| `--no-audio`, `--audio-latency MS` | sound off; the audio queue target (16 to 250 ms, default 64) |
| `--no-achievements`, `--ra-login USER`, `--ra-account FILE`, `--ra-host URL` | see [RetroAchievements](#retroachievements-on-linux) |
| `--log-level SPEC`, `--core-debug` | see [Log levels](building.md#log-levels) |

| Keys | RetroPad | | Keys | |
|---|---|---|---|---|
| arrows | D-pad | | F11 | full screen |
| X / Z | A / B | | Esc | quit |
| S / A | X / Y (turbo A / B in Gambatte) | | | |
| Enter / Right Shift or Backspace | Start / Select | | | |
| Q / W | L / R | | | |

These are RetroArch's default keys (plus Backspace as a second Select), by physical position: the same on US and ABNT2 keyboards. The first game controller found also works, mapped by button position on every pad, Nintendo layouts included: bottom button = B, right = A.

**Pacing.**
- The picture keeps the shape the core gives (#106): its height a whole multiple of the game's, its width the core's aspect ratio. The Game Boy's square pixels stay whole blocks; the NES's 8:7 pixels are 1.14 times as wide as tall, so their columns are of uneven width (nearest-neighbour, no filter).
- The emulation follows the audio clock: it waits whenever more than the latency target of sound is queued. A timer at 105% of the game's frame rate keeps it from running fast when the core makes little sound.
- If the audio device stops taking sound for 250 ms, playback restarts; after three such stalls the sound is turned off. With `--no-audio`, or without a usable audio device, the timer alone paces the game.
- There is no vsync for now, so an occasional torn frame is possible.

**Games in a `.zip`** open as they are, on the PC and on the Wii.
- LuWii reads the first file inside with an extension the core takes (Gambatte: `.gb`, `.gbc`, `.dmg`); a readme before it does not matter.
- Its battery save is named after the zip (`<game>.srm`, as RetroArch names it), so a game zipped or not shares the same save. RetroAchievements knows it by the game inside, as the loose ROM.
- A zip that is damaged, holds no game, or holds a game over 8 MiB is refused with a message saying which. `.7z` is not read.
- On the Wii, a console's game list shows a zip only if it holds a game of that console (#114, #115), and its card on the consoles screen counts it: a SNES game's zip is left out of both lists, and a zip holding a Game Boy and a NES game is in both (picked in one, it opens that list's game). Only the zip's directory is read (no game is decompressed), and only once: a file per folder keeps the extensions of the files in each zip, with the zip's size and time, and a zip the same size and time is not opened again (`luwii/cache/zips.txt` for `luwii/roms`, `luwii/cache/zips-<console>.txt` for a console's folder, wherever it is: #113). In a console's folder, a zip with none of that console's games inside is left out. The file is rebuilt if it is deleted or damaged. The log says how long reading each folder took, how many zips were known and how many read, and names the zips left out (the first 10). A zip that cannot be read stays in the list (in every console's, counted on each card), so that opening it says why, and so does one whose files have names too long to read. The size and time come with the folder's listing, so a list of known zips opens no file. The SD card is mounted with a 2 MB cache (libfat's own is 128 KB), so that opening many zips the first time does not read the folder again for each: on a USB drive, which keeps libfat's cache, building the file is slower. Measured on a Wii with 706 zips on the SD card: 3.0 s the first time, 0.33 s after (11.9 s before the index and the larger cache).

**The headless runner** (`build/linux/luwii-headless`) runs a game without a window, for tests: see [Testing](testing.md#the-headless-runner-by-hand). It talks to RetroAchievements only with `--achievements`, saves only with `--save-dir DIR`, and writes save states only with `--state-dir DIR` (`--test-state`, see [Save states](#save-states)).

## Battery saves

A game whose cartridge has a battery keeps its progress in `<game>.srm`, and a cartridge with a clock (Pokémon Gold and Silver, for example) its time in `<game>.rtc`, named after the ROM as in RetroArch.

- **When they are written:**
  - loaded at start;
  - written 2 to 3 s after the game stops changing them, and every 30 s at the latest while it keeps changing them;
  - written once more on exit.

  The game can be turned off a few seconds after saving in it.
- **Never half a file:** a write goes to `<game>.srm.tmp`, synced, then takes the old one's place. A write cut short is sorted out at the next start.
- **A save of the wrong size is never written over:**
  - it is renamed to `<game>.srm.kept` (or `.rtc.kept`), then `.kept2`, up to `.kept9`; after that it is left where it is and the game is not saved;
  - the game starts afresh, with a note on screen.

  One that cannot be read is left alone, and that game is not saved that time.
- **A failed write** is tried again 30 s later, with a note on screen (at most one every 5 minutes). If the card failed in the middle of one, the save left in `<game>.srm.tmp` is put back before the next write.
- **Moving between machines:** the `.srm` is the same file as RetroArch's and moves between the PC and the Wii. The `.rtc` holds the clock in the machine's own byte order, so it stays on its machine.

On the Wii, saves are written by a thread of their own, so the game never waits for the card.

## Save states

On the Wii, the HOME menu's **Save state** and **Load state** (#103) keep the game's whole moment, in **10 slots per game**: left and right on either item change the slot, and the box beside them shows the slot's picture of that moment and when it was saved ("Empty" if none). The menu opens on the slot used last (when a game starts, the one saved last).

- **Save state** overwrites the slot without asking, as RetroArch does. The game stays paused while the save writer's thread writes it, and the menu says "Saving...", then "Saved to slot N" (it keeps reading the controllers meanwhile: a Wii Remote's reports would pile up and be dropped otherwise). **Load state** goes back to the game from the state, with a note on screen; an empty slot says so and stays in the menu.
- **Files:** `luwii/states/<console>/<core>/<game>.state1` to `.state10` and each one's picture, `<game>.stateN.png` (the game's frame, at its own size), as RetroArch names them; written as battery saves are (never half a file), in this order: the slot's old picture deleted, the state, the new picture. Whenever the writes stop, a slot's picture is its state's moment, or it has none. RetroArch's slot 0 (`<game>.state`, no number, its default) is not one of LuWii's: to carry a state over, save it in RetroArch's slots 1 to 10.
- **RetroArch's format** (`RASTATE`): the core's state and the achievements' progress (hit counts...) in one file, uncompressed, so a state moves between LuWii and RetroArch with the same core and version. RetroArch's older states (the core's bytes alone) load too, with the achievements' progress started over; its compressed ones (`savestate_file_compression`) are refused with a message. A state another core or core version refuses leaves the game as it was.
- **The achievements' progress** (hit counts, measured values) comes back with the state. An achievement already earned stays earned: loading an older state does not take it back.
- **A loaded state brings back the save RAM of its moment too:** the battery save then writes it, as if the game had saved (as in RetroArch). An in-game save made after the state is lost when the state is loaded.
- **Hardcore** (not yet in LuWii): Load state will be refused there, Save state allowed (RetroAchievements' rule); the code already checks it.
- The PC programs have no menu: the headless runner's `--state-dir DIR --test-state S,L` saves slot 1 after frame S and loads it after frame L, for the tests.

## RetroAchievements on Linux

This is an **unofficial, unapproved** client. Until RetroAchievements approves it, the server treats it as an unknown client: login and **casual (softcore)** unlocks only, no hardcore. The client identifies itself with its own User-Agent, never with another emulator's: `LuWii/<version> (<platform>) <core>_libretro/<core version> rcheevos/<version>`, for example `LuWii/0.1.0 (Linux) gambatte_libretro/v0.5.0-netlink-b14881d rcheevos/...`. Development uses test accounts.

Log in once. The password is asked for in the terminal (not shown, never stored), and only the token is kept, in `$XDG_CONFIG_HOME/luwii/retroachievements.cfg` (by default `~/.config/luwii/`; `--ra-account FILE` picks another; mode 0600; delete it to log out):

```sh
build/linux/luwii-sdl2 --ra-login YourTestAccount
build/linux/luwii-sdl2 roms/game.gb          # achievements on (casual) when logged in
build/linux/luwii-sdl2 --no-achievements roms/game.gb
```

**Use only a test account.** The connection is plain HTTP, as on the Wii (no TLS there). The password (once, at `--ra-login`) and then the token travel unencrypted, readable by anyone on the network path. TLS on Linux is not planned (#44, closed: the Linux build is a development tool).

**Popups.** In the SDL2 window, a popup at the bottom left shows each unlock, the login result and problems (offline, an unknown game) for 4 s each, one after the other; unlocks go first. Unlocks also show in the log (`[ra  ] I Unlocked: ...`).

**Retries:**
- an unlock that fails to send is retried;
- a login with the stored token that gets no answer is retried 60 s later, the pause doubling up to 5 min, for the whole session (a token the server refuses is not retried);
- the game's achievements, when their request gets no answer, are asked for 3 more times, 15, 30 and 60 s later.

On exit the program waits up to 5 s for requests still in flight (an unlock above all). `--log-level ra=debug,http=debug` shows every step, with the token redacted.

## In Dolphin

Flatpak `org.DolphinEmu.dolphin-emu`. Put a game in the virtual SD card's `luwii/roms/gb/` folder (or `luwii/roms/nes/`, or `luwii/roms/`), then:

```sh
mkdir -p ~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-dev/sd/luwii/roms/gb
cp roms/<game>.gb ~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-dev/sd/luwii/roms/gb/
tools/build.sh . wii
tools/run-dolphin.sh build/wii/luwii.dol 600     # at most 10 minutes (default 60 s)
tools/run-dolphin.sh spikes/m0-hello/m0-hello.dol 40
LUWII_GDB_PORT=2345 tools/run-dolphin.sh build/wii/luwii.dol 600   # wait for gdb
```

- **Its own profile.** The script uses a Dolphin profile of its own (`LUWII_DOLPHIN_PROFILE` picks another folder) and a virtual SD card backed by a folder. It prints the program's log (OSREPORT) when Dolphin closes.
- **What it reads back is what it drew.** Its graphics settings are the console's: native resolution, the TV framebuffer in the console's memory.
- **GDB.** `LUWII_GDB_PORT` switches Dolphin to the interpreter, because the JIT ignores breakpoints.
- **Limits.** Dolphin uses the host's network stack, so network bugs specific to the Wii do not reproduce there. It does not emulate the CPU data cache by default.

## On a Wii

With the Homebrew Channel open (needs Docker: `wiiload` comes from the devkitPPC image):

```sh
WII_IP=<wii-ip> tools/send-wii.sh build/wii/luwii.dol [arguments...]
```

The program's log then says it was started from `wiiload:luwii.dol` (the script sends that first: the Homebrew Channel takes wiiload's first word for the program's path).

Or copy `build/wii/apps/luwii/` to `apps/luwii/` on the SD card: it shows up in the Homebrew Channel. The player's side (installing, controls, the menus, files on the card) is in the [Wiki](https://github.com/SoHaiNp/luwii/wiki).

**Arguments.** They go in `luwii/args.txt` or come from the loader (`meta.xml`, wiiload).
- **Syntax of `args.txt`:** words separated by spaces or lines, `"quotes"` for names with spaces, `#` comments.
- **What it takes:** a ROM path (it starts directly, without the consoles screen and the list), `--option KEY=VALUE`, `--log-level`, `--core-debug`, `--no-achievements`, `--ra-host URL`, `--overlay`.
- **Tests:** the `--test-*` options are for the Dolphin test; see [Testing](testing.md#the-dolphin-test).
- **Measuring:** `--bench N` and `--bench-keys`, what a core costs per frame; see [Benchmark](benchmark.md).

**Where the Wii looks for games** (#113): each console in its own folder, then the old one.
- `luwii/roms/<console>/`, the console being its core's `CORE_SYSTEM` (`luwii/roms/gb/`, `luwii/roms/nes/`, as the saves' folders): only that console's games are read there. LuWii makes these folders at start (and the release zip has them), empty.
- `luwii/roms/`, the one folder of 0.1 and 0.2, is still read for every console: a loose file goes to the console whose extensions it has, a zip to each console it holds a game of (below). LuWii never moves a player's games.
- A name in both is listed once (case ignored, as FAT does), from the console's folder (the log names the first 10 left in `luwii/roms`, `listed from luwii/roms/gb`). A file of another console in a console's folder is left out (counted in the log).
- `roms.<console>=<folder>` in `luwii/settings.cfg` puts a console's games elsewhere, in place of `luwii/roms/<console>/`: a whole path, device included (`roms.nes=usb:/roms/nes`, `roms.gb=sd:/vbagx/roms`), blanks around the `=` and a trailing `/` dropped, an empty value back to the default. A `roms.` line that cannot be taken (a path over 255 bytes, a bad name) and one naming no console of the program (`roms.gbc`) are warned about in the log. A collection already somewhere else is used where it is; `luwii/roms/<console>/` is then neither read nor made. A folder set that cannot be read is named in the log and on its console's card ("Cannot read usb:/roms/nes", "Check roms.nes in luwii/settings.cfg."), shown whenever the card is selected (and the screen starts on it when no card has games); its games in `luwii/roms` still count. A program of one core, which has no consoles screen, says it on its "No game found" screen. Written by hand for now (the settings screen is #36): when a setting changes on the Wii (achievements on or off), the file is written again with every key LuWii knows, these included, and nothing else (comments go).
- The last game of each console is kept by its file name (`luwii/last-game/<console>.dat`), whichever folder it is in.

**How the game list looks** (#16): each game with its cover (`luwii/covers/<console>/`, [Covers](covers.md)), in one of the layouts the maintainer chose from a preview. Set in `luwii/settings.cfg` until the settings screen (#129), and always written back with the rest:
- `list.layout=carousel` (the default: the selected cover in the middle, 168×240, two smaller on each side; left and right one game, up and down ten), `grid4` (4×2 covers), `grid5` (5×2), `grid6` (6×3; in the grids up and down are a row), or `list` (the names, and the selected game's cover on the right; up and down one game, left and right a page).
- `list.names=each` (a name under each cover; default) or `selected` (only the selected game's: under the carousel's middle cover, or on a line under a grid).
- `list.no_cover=name` (a game without a cover: a box with its name; default) or `console` (the console's name).
- `list.highlight=dim` (the selected cover in a gold frame, the others dimmed; default) or `frame` (the frame only).
- Blanks around the `=` and the value are allowed; an unknown value is skipped (the default, or the line before, stays). The log says the layout taken (`game list: shown as carousel`).
- `--list-layout NAME` (in `args.txt`, a test app's `meta.xml` or by wiiload) shows another layout for one run, without changing `settings.cfg` (`the game list as grid6 for this run` in the log): to try them all on a Wii.
- The selected name scrolls when it is too long (1 s still, 40 pixels a second to its end, 1 s still, and again); the others are cut with "...".

**A game's details** (#16, part 2): A on a game opens them, in the look the maintainer chose from a preview: its cover on the left (168×240, or the box with its name), its name in letters twice the size (three lines at most), its console, its file name, `Save` (`yes` when `luwii/saves/<console>/<core>/` holds its `.srm`, or `luwii/saves/` for a core that takes v0.1.0's saves) and `States` (its slots in `luwii/states/<console>/<core>/`: `slots 1, 3`, `all 10 slots`, `none`), then the buttons:
- **Play** starts the game, as A did before;
- **Last state** starts it from its newest save state (by the file's time, the slot Load state starts on), loaded before the game's first frame; dimmed, and doing nothing, when it has none. The achievements' set loads after it, so they start from that moment. A state that cannot be loaded is said on screen and the game starts from its beginning (`last state: ...` in the log). Loading a state also puts back the battery save of that moment (written over the `.srm` within seconds); so when the battery save on the card was written after that state and is not the one inside it (both files read then, only when the times say newer: Gambatte and FCEUmm keep the save RAM byte for byte in their states, so a battery save written by a state loaded since is found there and asks nothing; another core's is never found, and Last state asks), the line under the buttons says so (`Slot 3. Your in-game save is newer: it would be replaced.`) and Last state asks first (the maintainer's choice, instead of a backup of the save): "REPLACE YOUR IN-GAME SAVE?", the two files' dates (the console's clock) and **Cancel** (selected) and **Replace**; B and HOME cancel too, back to the details. Save state in the HOME menu hands the battery save's pending changes to the save writer first, so they usually reach the card before the state (one that lands after it holds the state's save, and asks nothing);
- **Back** goes back to the list, as B does, and HOME there.

Left and right move between the buttons; the line under them says what the selected one does. The log names each game opened (`game list: details of <file>: battery save yes, save states 0x005 (newest slot 3)`, with `; the battery save is newer than that state` when Last state will ask, `..., but the one inside it` when it will not) and the question (`game list: Last state asks first ...`, `... confirmed: the battery save will be replaced`, `... not asked: back to the details`, with `by HOME` when HOME cancelled it).

**Controllers.** The buttons players see are in the Wiki's [Controls](https://github.com/SoHaiNp/luwii/wiki/Controls). For cores: the Classic's x / y / L / R / ZL / ZR and the GameCube's X / Y / L / R are the RetroPad's X / Y / L / R (/ L2 / R2); the GameCube's Z is Select.

**Exit and the network.** On exit the Wii waits up to 5 s for requests in flight (only with the network up) and 3 s for the network to stop (15 s more if it is still aborting the bring-up), then leaves a stuck network behind and goes on closing. `--log-level ra=debug,net=debug,http=debug` shows the login, each name lookup and connection, and every request, redacted.

**The health overlay.** It shows, top left:
- FPS and missed refreshes;
- how long the game, the picture and the whole pass take;
- free memory, the network and the controller's link.

It starts on with `--overlay`, and is turned on or off in game by holding L + R (Classic or GameCube controller) or A + B (Wii Remote) for a second. The same numbers go to the log every 5 minutes either way.

**The log.**
- **Where:** `luwii/luwii.log`. The four runs before it stay as `luwii.1.log` (the last) to `luwii.4.log`, so a test session on the console can be read afterwards.
- **What it records:**
  - where the program was started from (which Homebrew Channel app) and with which arguments;
  - each controller connected or disconnected (any port, the Wii Remote's expansion too), and why Wii Remote 1 disconnected (idle for 5 minutes, its power button, the batteries, the signal lost);
  - each moment a controller could not be read, even a fraction of a second, each time its Bluetooth link was slow (100 ms or more), and its battery level;
  - player 1's controllers that were used, with their presses;
  - the HOME menu opened and what was chosen;
  - why the program closed (HOME on the consoles screen, Reset, Power, an error).
- **How it is written:**
  - by a thread of its own, in batches, so the game never waits for the SD card;
  - an error line is written within 20 ms, and the card is synced at least every 5 s during a game and before each closing step (each is logged before it runs), so a Wii forced off keeps its log up to the last few seconds;
  - on the consoles screen and in the game list, lines are synced at the next game or at exit;
  - the log also goes to the debug output (Dolphin's OSREPORT, a USB Gecko).

**When it crashes** (#39). A fault the CPU cannot go on from (a bad memory access, a jump to a bad address, an invalid instruction) shows LuWii's own screen instead of libogc's red one: LuWii had to stop, the report's name on the SD card (or the USB drive LuWii runs from), `luwii/crash/<n>.txt` (numbered on from the highest there, and from the last one the log has announced), and four small lines (what happened and where, the memory address and the thread, the stack's return addresses, the version, build and core), enough from a picture of the TV if the card failed too. The report holds the registers, the stack's return addresses, the version, the commit (`build:`) and the log's last 64 lines; never stack memory. The log never holds a password or a token, but it names the RetroAchievements user and the games played; a register holds 4 bytes of whatever the code was handling. RESET on the Wii, HOME on a Wii Remote or a Classic, or Start + Z on a GameCube controller go back to the loader once the report is written (or after 10 s without it: the screen then says it could not be saved; so it is for a crash inside the memory allocator, as the card's file needs it); the console's power button turns the Wii off. A fault with the CPU's interrupts off (in an interrupt handler, or while handling an exception) cannot write the card nor read the Wii Remote: the screen says the report was not saved and only RESET leaves (with the network up, it may not: closing the network needs the interrupts, and the Homebrew Channel's stub can hang with it open; then hold the power button). A crash in the first moments, before the arguments are checked and the log's thread started, shows libogc's red screen, as before. The next start logs a warning naming a report it has not seen (`luwii/crash/noticed.dat` keeps the last number seen). To read the addresses:

```sh
tools/symbolize.py <the report> build/wii/luwii.elf    # the .elf of the report's build
```

It refuses an `.elf` of another build (`--force` to guess anyway). For a release, the `.elf` is in `luwii-<version>-wii-elf.zip` on the Release; for any CI build, in its `luwii-wii-elf` artifact. It needs `powerpc-eabi-addr2line`: from `$DEVKITPPC`, from `tools/setup-ide.sh`'s copy, or through Docker.

The PC programs write the same report to stderr on SIGSEGV, SIGBUS, SIGFPE, SIGILL or SIGABRT, then end by that signal; `tools/symbolize.py <stderr saved to a file> build/linux/luwii-headless` reads it (the program not rebuilt since). Built with `make SANITIZE=1`, the sanitizers report instead.

**Folders.** `luwii/system/` is the core's BIOS folder. `luwii/cache/` holds files the programs rebuild on their own (`zips.txt`, above): deleting it loses nothing (and makes the list read every zip again, the cure if a zip was replaced by one with the same name, size and time). Battery saves go in a folder per console and core, `luwii/saves/<console>/<core>/` (`gb/gambatte`, `nes/fceumm`; #109): games of two consoles with the same name never share a save, nor two cores of one console, whose files may differ. v0.1.0 kept every save in `luwii/saves/`: when a Game Boy game starts (Gambatte's, `CORE_ADOPTS_OLD_SAVES`), its `.srm` and `.rtc` move from there to `saves/gb/gambatte/`, with its `.tmp` if a write was cut short, unless that folder has one of the same kind (then the old one stays where it is). If a move fails, the moves already made are undone and the game reads its saves from `luwii/saves/` that time; if some of them are in the new folder already, it reads them there and the rest stays in `luwii/saves/` (logged). Each move is logged. Games of the other cores never take a save from `luwii/saves/`. The PC programs are unchanged: saves next to the ROM, or in `--save-dir`.

**The picture** keeps the shape the core gives (#106), centred, in the console's own video mode (480i, 480p or PAL, from the Wii's settings). Its height is a whole multiple of the game's; its width follows the core's aspect ratio on the Wii's pixels, which are not square: the Wii sends 858 pixels a line (13.5 MHz in 480i, 27 MHz in 480p), 10/11 as wide as tall on a 4:3 TV. So the Game Boy is 528x432 on 640x480 (3.3 Wii pixels per Game Boy pixel) and the NES at 8:7 640x448 (its real shape needs 644: cut to 640, 0.6% narrower). The log's `picture:` line gives the numbers. Where the width is not a whole multiple, each column is the nearest game pixel's; `--test-scaler linear` or `sharp` draws it with a horizontal filter instead. Nearest is the default, chosen on a real CRT over AV, where the three are hard to tell apart (#106); the filters wait for the settings screen (#36).
- **Speed:** the game runs one frame per TV refresh, with the sound following it: on 60 Hz, a Game Boy game runs 0.35% faster than the real one, a NES game 0.27% slower (60.10 frames a second asked, 59.94 given), which nobody notices. On a 50 Hz TV it keeps its own speed, and some frames are not shown.
- **Sound:** if it runs dry (a slow moment), it pauses for about 62 ms to refill rather than crackle.
- **Known limits (#51):**
  - with the Wii set to 16:9, the TV stretches the picture sideways;
  - on PAL 50 Hz the console stretches 480 lines to 576, so the rows are not all the same height;
  - in 480i the deflicker filter softens the edges a little (on purpose, against flicker on a CRT).

## Releases

**`make release`** (in the build container; from the host, `tools/build.sh . release`):
- builds the Wii program and runs the license check;
- checks the app: every file there and nothing else, `meta.xml`'s version the program's, the icon a 128x48 PNG, a commit in `SOURCE.txt`;
- writes `build/release/luwii-<version>-wii.zip`, and `luwii-<version>-wii-elf.zip`: the program with its symbols (`luwii.elf`), its licenses and its source, for crash reports (#39; the release notes say players need only the first);
- with `RELEASE=1`, it also requires a clean checkout.

**What the app carries.** `build/wii/apps/luwii/` also holds `licenses/` and `luwii-source.tar.gz` (the exact source, about 3 MB: every core's sources, as one checkout builds them all). The program is GPL-2.0 (Gambatte, FCEUmm), and whoever passes it on passes on the whole folder. It holds every core (#115), so `licenses/` holds every core's texts. A test build of other cores (`make wii CORES=fceumm`: `build/wii/apps/luwii-fceumm/`) carries the same, its `licenses/README.txt` saying which cores it holds.

**CI** uploads the app as the `luwii-wii` artifact, the SD card zip as `luwii-sd-card-zip` and the `-elf.zip` as `luwii-wii-elf`, on every pull request and every push to `main` (GitHub keeps artifacts 90 days).

**Publishing:**
1. Date the version's section in `CHANGELOG.md`.
2. Push a `v<version>` tag that matches `src/core/version.h`.
3. `.github/workflows/release.yml` builds the zip into a **draft** GitHub Release, with the `-elf.zip` and the notes from that CHANGELOG section. It fails if the tag and the version differ, or if the section has no date.
4. The maintainer tests that zip on a Wii, publishes the Release, and updates the [Wiki](https://github.com/SoHaiNp/luwii/wiki) for the new version.
