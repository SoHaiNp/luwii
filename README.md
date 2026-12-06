# LuWii

A homebrew emulation hub for the Nintendo Wii with [RetroAchievements](https://retroachievements.org) support, built **without RetroArch**: our own frontend, libretro cores linked statically, and [`rcheevos`](https://github.com/RetroAchievements/rcheevos) for achievements.

> **Status: 0.1.0, the first release.** Game Boy and Game Boy Color games play on a real Wii (tested on a CRT over AV, with a Wii Remote and a Classic Controller), with battery saves, the cartridge clock and RetroAchievements (casual only). The same frontend also runs on Linux (SDL2) and in Dolphin, where the tests run. See [CHANGELOG.md](CHANGELOG.md) for what is in each release.

## Install on a Wii

You need a Wii with the [Homebrew Channel](https://wiibrew.org/wiki/Homebrew_Channel), an SD card (or a USB drive) and your own Game Boy games. LuWii comes with no games.

1. Download `luwii-<version>-wii.zip` from the [latest release](https://github.com/SoHaiNp/luwii/releases/latest).
2. Unpack it on your computer. Inside are two folders:
   - `apps/`, with `luwii/` in it: the program, for the Homebrew Channel;
   - `luwii/`, with an empty `roms/` in it: for your games.
3. Copy both folders to the **root** of the SD card, next to the card's own `apps/` if it has one.
   - **Merge, never replace.** If the card already has `apps/`, the copy must add `luwii/` to it. Windows merges folders by itself. On a Mac, Finder's **Replace** deletes the card's `apps/` with every other app in it: hold **Option** while dragging and choose **Merge**.
   - **The folders must be at the root.** Windows' "Extract All" puts them in a `luwii-<version>-wii` folder: copy what is inside it, not the folder. The Homebrew Channel only looks in `apps/` at the root.
4. Put your games in `luwii/roms/`: `.gb`, `.gbc` or `.dmg` files, or a `.zip` with one inside.
5. Put the card in the Wii, open the Homebrew Channel and start **LuWii**.

**To update,** copy only `apps/luwii/` from the new zip over the card's `apps/luwii/`. **Never copy the zip's `luwii/` folder onto the card again:** with Replace, it would delete your games, saves and login.

### Controls

| | Wii Remote, held sideways | Classic Controller | GameCube controller |
|---|---|---|---|
| D-pad | D-pad | D-pad or left stick | D-pad or stick |
| A / B | 2 / 1 | a / b | A / B |
| Start / Select | + / − | + / − | Start / Z |
| HOME menu | HOME | HOME | Start + Z held a second |
| Health overlay | A + B held a second | L + R held a second | L + R held a second |

The GameCube controller has only been tried in Dolphin so far, not on a real Wii.

- **The game list** opens first:
  - up and down move one game, left and right one page;
  - A plays (2 on the sideways Wii Remote);
  - HOME goes back to the Homebrew Channel.
  
  It opens on the last game played.
- **The HOME menu**, in a game, pauses it:
  - **Resume**;
  - **Achievements**: login, logout, and achievements On or Off;
  - **Reset** restarts the game;
  - **Quit game** goes back to the list.
- **The health overlay** shows the frame rate, timings, memory and network. It is for reporting problems; the same button pair hides it.
- **The console's buttons:** Reset quits at once, with the save written. Power turns the Wii off.

### RetroAchievements

1. Make an account at [retroachievements.org](https://retroachievements.org).
2. In a game, press HOME, choose **Achievements**, then **Log in**.
3. Type your user name and password on the on-screen keyboard. The password shows as dots.

| Keyboard | Wii Remote, held sideways | Classic Controller |
|---|---|---|
| move | D-pad | D-pad |
| type the key | 2 | a |
| erase | 1 | b |
| Shift | − | − or L |
| symbols | B | R |
| space | A | x |
| Done | + | + |
| cancel | HOME | HOME |

Know this first:

- **Casual only.** LuWii is not yet approved by RetroAchievements, so it plays in casual (softcore) mode only: there is no hardcore.
- **Your password is not encrypted.** The Wii cannot use HTTPS, so the password travels in clear text over the network, once, at login. **Use a password you use nowhere else.**
- **Only a token is kept.** After login, the card keeps a login token, never the password, in `luwii/retroachievements.cfg`. Anyone who copies the card can use that token.
- **Log out deletes the file.** That does not revoke the token on the server. Changing your password on the RetroAchievements site does.
- **No account, no network.** Without a login, LuWii never starts the Wii's network.
- **Achievements: Off** stops LuWii from sending anything to RetroAchievements. If the network is already up, it stays up until you leave LuWii.

### Where things go

Everything is in `luwii/` on the card (or on the USB drive, if the card has no `luwii/` folder):

| | |
|---|---|
| `roms/` | your games |
| `saves/` | battery saves (`<game>.srm`) and cartridge clocks (`<game>.rtc`), named after the game's file as in RetroArch, so they move between the two. A game in `Tetris.zip` and a loose `Tetris.gb` share `Tetris.srm`; different names get different saves |
| `luwii.log` | the last run's log; the four before it are `luwii.1.log` to `luwii.4.log` |
| `retroachievements.cfg` | the RetroAchievements login (the token) |
| `settings.cfg` | settings, such as Achievements On or Off |
| `last-game.dat` | the last game played, where the list opens |
| `system/` | BIOS files, for cores that need them (Game Boy does not) |
| `args.txt` | optional extra arguments, as on the PC (for testing) |

**Found a problem?** Open an [issue](https://github.com/SoHaiNp/luwii/issues) with what you did and `luwii/luwii.log` from right after it happened. The log never contains your password or token. It does contain your RetroAchievements user name and your Wii's address on your home network: remove them before posting if you prefer.

## Goals

- Play retro systems on a softmodded Wii with achievements, playlists and cover art, in one place.
- Keep it light: the Wii has a 729 MHz PowerPC CPU and 88 MB of RAM, and no operating system.
- Talk to RetroAchievements correctly from the Wii: plain HTTP, reliable DNS, chunked `recv`, and our own User-Agent.

## Architecture

```
frontend (ours, MIT)  ──  libretro API (libretro.h)  ──  core (e.g. Gambatte)
        │
        └── rcheevos (rc_client): login, game hash, per-frame checks, unlocks
```

- One `.dol` per core. Each binary is our frontend plus one core, and carries that core's license.
- The same frontend code builds for the Wii (libogc) and for Linux (SDL2), so most logic can be tested on a PC.
- A launcher `.dol` (coverflow, playlists) will start the per-core binaries.

## Roadmap

| Milestone | Deliverable |
|---|---|
| M0 | Diagnostic `hello` running in Dolphin and on a real Wii; build, log and debug tooling |
| M1 | Minimal libretro frontend on Linux running Gambatte |
| M2 | `rcheevos` on Linux: login, game identification, one casual unlock |
| M3 | Wii backend (video, audio, input, SD, network) running in Dolphin |
| M4 | Pilot complete on real hardware: one game, login and one unlock |
| M5 | **v0.1.0**, the first release: a game list, the HOME menu, login on the Wii, games in `.zip`, the SD card zip |

## Building

Requirements: Docker. Everything builds in the official [devkitPro](https://devkitpro.org) image.

```sh
git submodule update --init                 # third-party cores and libraries
tools/build.sh spikes/m0-hello              # -> spikes/m0-hello/m0-hello.dol
tools/build-core.sh gambatte wii            # -> build/lib/wii/libgambatte_libretro.a (+ _common.a)
tools/build-core.sh gambatte linux          # -> build/lib/linux/libgambatte_libretro.a (+ _common.a)
make                                        # -> build/linux/luwii-headless-gambatte, luwii-sdl2-gambatte, compile_commands.json
make test                                   # unit, HTTP and picture tests (Python 3, no extra packages)
make SANITIZE=1 test                        # the same, with ASan and UBSan, core included
tools/build.sh . wii                        # -> build/wii/luwii-gambatte.dol and build/wii/apps/luwii/ (Homebrew Channel)
tools/build.sh . core-wii                   # only compile src/core for the Wii (portability check)
make test-dolphin                           # the Wii program and its HTTP client in Dolphin (local only)
make check-licenses                         # licenses of everything linked into the .dol (after the Wii build)
```

Cores are built out of tree, from a copy under `build/cores/`, so the submodules stay clean. Each core also yields `lib<core>_libretro_common.a`, the core's own copy of libretro-common: statically linked cores expect the frontend to provide it. The Linux build uses the host compiler; `LUWII_CFLAGS` adds flags such as sanitizers. `make` runs `tools/build-core.sh` when the core library is missing.

`make` needs the SDL2 development files for the window program and zlib's for games in `.zip` files: `sudo apt install libsdl2-dev zlib1g-dev` (Debian, Ubuntu, Pop!_OS).

### Log levels

Both PC programs log to stderr at `info` by default. `--log-level` (or the `LUWII_LOG` environment variable; the option wins) takes a level, `error`, `warn`, `info` or `debug`, and/or `MODULE=LEVEL` rules:

```sh
build/linux/luwii-sdl2-gambatte --log-level debug game.gb          # everything
LUWII_LOG=warn,http=debug build/linux/luwii-sdl2-gambatte game.gb  # quiet, but all of the HTTP traffic
```

Modules: `fe` (frontend), `core` (the emulator core), `run` (the headless runner), `sdl` (the window, and SDL's own messages), `inp` (input), `aud` (audio), `http`, `cli`; on the Wii, `wii` (the program), `gx` (video), `aud`, `pad` (controllers), `net` (the network: coming up, name lookups, connections), `ra` (achievements, as on the PC) and `pace` (each missed refresh, with what took the time); everywhere, `save` (battery saves); names are matched in any case, and a name with spaces or other punctuation is refused. Passwords and tokens are redacted at every level. The last 64 lines are also kept in memory for crash reports. On the Wii the same setting goes in `luwii/args.txt` on the SD card (`--log-level debug`).

## Testing

`make test` runs the unit tests (`tests/unit/`), then the HTTP test, then [dmg-acid2 and cgb-acid2](tests/roms/README.md) for 300 frames each through the headless runner and compares the last frame with the upstream reference images, pixel by pixel (5 bits per channel for CGB, shade index for DMG). Negative controls show the test can catch a difference: for each passing case, one pixel of the emulator frame is changed to another valid shade or colour and must be reported; and two runs change the colours on purpose and must not match. The ROMs and the reference images are checked against `tests/roms/SHA256SUMS` first. The same two ROMs then run in the SDL2 program with SDL's dummy video and audio drivers (no window opens; the picture goes through SDL's software renderer), in a 3x window and in full screen (1024x768 under the dummy driver, so a 5x picture with black bars). The test reads back the whole window, checks the bars are black and that every Game Boy pixel became a uniform square (with a negative control for that check), and compares the result with the references, so a wrong texture format, scaling or centring in the window fails too. Not covered: the XRGB8888 and 0RGB1555 texture formats (Gambatte uses RGB565) and GPU renderers such as OpenGL (checked by hand once, 0 differing pixels). The emulator frames are written to `build/test-output/` as PNG files; CI uploads them as the `test-output` artifact.

The **HTTP test** (`tests/http_live.py`) starts a small HTTP server on 127.0.0.1 and has the client (`tests/http_live.c`: real sockets, the worker thread and the request queue) fetch from it: bodies with Content-Length, chunked, delimited by the end of the connection and sent slowly, a 404 and a POST that the server echoes back. Every body is compared byte for byte, and the server checks it received our User-Agent. Negative controls: a response cut short, a refused connection and an `https://` URL must each fail with the right error, and a request the server never answers must be cancelled when the queue stops. The client runs at `debug` level, so the worker thread logs too; its log must show every request with the password and token redacted (`[redacted]`), a token in a URL included. A request to `localhost` checks the name lookup. Nothing leaves the machine. The same requests run on the Wii in `make test-dolphin` (`tests/http_live.py --wii build/wii/test_http_live.dol`): the program reads them from the virtual SD card and writes the answers and its log back there; Dolphin passes the console's sockets to the PC's, so the console reaches the server on 127.0.0.1. On top of the Linux checks, the Wii log must show the network coming up, the name looked up and every connection traced, that a connection took the non-blocking path (more than one connect call), and stopping must cancel the held request in under a second. Negative controls (run by hand when the network code changes): "try again" treated as an error, a receive that blocks for seconds, a lookup that always fails, a blocking socket and a non-zero exit status each make the test fail. The unit tests (`tests/unit/test_http*.c`) cover the same code over a scripted fake socket layer: no read above 48 KB, "try again" retried, the idle timeout, the response parser fed in pieces of every size.

`make SANITIZE=1 test` runs the same tests with AddressSanitizer and UndefinedBehaviorSanitizer compiled into everything, Gambatte included. The full-screen SDL2 cases keep the sound on (SDL's dummy audio driver), so the audio path runs too. In the code the tests reach, any read or write outside allocated memory, use after free, undefined behaviour (signed overflow, bad shift, misaligned access...) or leak stops the program with a report and fails the test. The build goes to `build/linux-san/` and `build/lib/linux-san/`, and the images to `build/test-output-san/`, apart from the normal ones. Leaks inside system libraries we do not control can be listed in `tests/lsan.supp` (empty for now). CI runs it as the `sanitizers` job.

The runner can also be used by hand:

```sh
build/linux/luwii-headless-gambatte --frames 300 --hash-every 60 \
    --option gambatte_gb_hwmode=GB --dump frame.ppm tests/roms/dmg-acid2/dmg-acid2.gb
```

It prints `frame <n> <hash> <w>x<h> <format>` for the hashed frames. The hash is computed from pixel values with the unused bits masked, not from memory bytes, so it does not depend on byte order: the Wii program in Dolphin gives the same hash as the PC (`make test-dolphin`). A core option with an unknown name or value is an error, never a silent fallback to the default.

`LUWII_IMAGE` selects another image (default: `devkitpro/devkitppc:latest`).

The **achievements test** (`tests/cheevos_live.py`) runs both programs against a stand-in for the RetroAchievements server on 127.0.0.1, which speaks the same API with achievements made up for dmg-acid2 (no real achievement data), with `HOME` pointed at the output folder so a real stored account is never used. It checks a password login (the token saved with mode 0600, neither secret in any output), a wrong password, a session with the token (the game found by its hash, casual unlocks sent), unlocks whose first attempts fail (retried and sent before exit), twenty achievements earned in one frame (more requests than the HTTP queue holds), unlocks that never get through (a clean exit; under `make SANITIZE=1 test`, also without a leak), an unknown game, a refused token (not retried) and an unreachable server (the game still runs), a first login and a first request for the game's set that get no answer (#92: the fake server closes the connection, resets it mid-answer or answers 503 with an HTML page; both tried again, the unlocks still sent; a password login with no answer is not retried; no retry while achievements are off or the keyboard is open; a password typed while the token's retry is under way is refused and the retry still logs in; the pause doubles; a token refused on its retry ends them; a set given up after 3 retries; a game unloaded while its set waits for a retry), and the SDL2 program with and without `--no-achievements` (in its screenshot, the unlock's popup must be in its place, pixel for pixel as in `tests/osd`, and absent without achievements). Achievements whose memory condition is false must never be sent: one compares a byte with the wrong letter, another the right bytes in the wrong byte order (2- and 4-byte reads); that shows the game's memory is really read, in the right order.

The **battery save test** (`tests/battery.py`) runs a small Game Boy program of our own (`tests/battery_rom.py`, written byte by byte: an MBC3 cartridge with save RAM, a battery and a clock, that counts its starts in the save RAM) through both programs: each run adds one to the count; a clock set back by hand is loaded and kept; without `--save-dir` the runner writes nothing; a save of the wrong size is kept aside untouched; a write cut short is sorted out both ways (a cut `.tmp` dropped, a whole one used); an unreadable save is never written over; the SDL2 program saves next to the ROM, or in `--save-dir`. When to write (2 s quiet, 30 s at most, retries, the first write of a new save) is checked by `test_battery` with a fake clock and a fake card.

The **license check** (`make check-licenses`, `tools/check-licenses.py`; CI runs it after the Wii build) reads the `.dol`'s link map (`build/wii/luwii-gambatte.elf.map`): every object and archive member that went in is traced back to the file it was compiled from, only through places the build makes (our objects in `build/wii/obj/` with their `.d` files, which also name every header used; `libluwii_core.a`; the core's libraries, traced to its copy in `build/cores/gambatte/wii/`, overrides included); any other object or archive fails, and so does a member line it cannot read. The headers the core's files include are followed by name. Each file is classified by its SPDX tag or, without one, by known phrases in its leading comments (GPL and LGPL with their versions, MIT, BSD, zlib, ISC, ZPL, MPL, Apache, non-commercial, public domain); red flags (a GPL version 3, non-commercial terms) are looked for in the whole file, whatever its header says. Every class must be in the core's allow-list, `dist/wii/licenses/gambatte.allow`. A file with no notice takes its project's license from that file, but only if it has no license-like word at all: a notice the check does not know fails as "not recognised". Libraries without sources here (libogc, libfat, newlib, GCC's runtime) must come from `$DEVKITPRO` and each have an `archive` line there, by its path under `$DEVKITPRO`, naming its text in `dist/wii/licenses/`: a new one fails until it is added. A failure names the file, the license and the text found; `-v` lists every file with its class. `make check-licenses-linux` (CI's `linux` job) does the same for the PC programs, sources only and as warnings, as they are not distributed. `tests/check_licenses.py`, run by `make test`, checks the script on a made-up map and tree (80 checks): GPL-3.0 notices planted in a linked file of the core, in one of ours, after a byte order mark, after the code, in a header included by `"..."` and by `<...>`, the upstream file left where an override belongs, a non-commercial notice, an unrecognised notice, an unknown or misplaced archive, an archive without its text and an object it cannot trace must each fail; a GPL-3.0 file in the core that is not linked, and a map with translated section titles, must pass; plus the wording of real headers and of the review's cases (#94).

The **release test** (`tests/release.py`) checks `tools/make-release.py` on a made-up app folder: the zip holds `apps/luwii/` and an empty `luwii/roms/`, nothing else, and the same folder gives the same bytes; a missing file, an icon that is not 128x48, a `meta.xml` whose version is not the program's, a build not from git or, with `--release`, with uncommitted changes, each stop it. It checks `tools/release-notes.py` too (only its version's section, and never one still marked unreleased), and that the real `meta.xml`, `icon.png` and `CHANGELOG.md` carry the program's version.

The **Dolphin test** (`make test-dolphin`, `tests/dolphin.py`; local only, as it needs the Dolphin Flatpak and takes about half a minute) builds the Wii program and runs dmg-acid2 and cgb-acid2 in Dolphin for 300 frames, with a Dolphin profile and virtual SD card of its own (`~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-test`, emptied for each case). It checks that the frame's hash equals the PC's; that the GPU framebuffer, read back by the program, holds the game at the largest whole scale (3x on 640x480), centred on black, equal to the reference pixel for pixel; that what the TV gets (the XFB) has the same colours in place (grey case); that the DSP played the game's sound at the game's speed, none dropped or missing; that the log on the SD card was written, with no warning from LuWii; and that without a game the program says so and exits; that the log says where the program started from, its arguments, the controllers Dolphin connects (a Wii Remote and a GameCube controller), that none was used, and why it closed; and that the four earlier logs on the card moved up one, the oldest gone. Two cases for #63: a **power cut** (`--test-power-cut`: the program turns the Wii off mid-game without closing its log) must leave the log on the card with the lines from after the game started; a **stuck network** (`--test-net-stall`: the login's DNS lookup never comes back) must not stop the exit: the worker is left behind after 3 s, with a warning saying what it was doing. The **battery case** (#30) runs the counter program of the battery save test twice on one card: first cut off by a power cut with the card made slow on purpose, where the save written while the game ran must be on the card, written by the save thread, with no refresh missed and the clock in the Wii's byte order; then normally, where the count goes up and a clock set by hand is kept. Without an account file the network never starts. The **achievements case** puts an account file on the card and runs dmg-acid2 against the fake server of `tests/cheevos_live.py` (invented achievements): the Wii logs in over the network, identifies the game, earns the two achievements whose conditions hold (one reads 16- and 32-bit values, so a byte-order bug on the big-endian Wii would lose it while its byte-swapped twin fired) and sends them in casual mode with the Wii User-Agent; the unlock popup is in the framebuffer pixel for pixel as `test_osd` draws it (`tests/osd/unlock-test-640x480.ppm`), the rest of the screen and the popup's transparent corners are the game as without achievements, and no secret is in the logs. Negative controls: one changed framebuffer pixel, the TV picture compared one block off, and a changed popup reference; by hand, the popup not drawn, its transparency lost and the per-frame checks skipped each fail the achievements case. The game list (#78), started with no game: its screen pixel for pixel as `test_game_list` draws it (`tests/osd/list-640x480.ppm`), buttons pressed by `--test-list` moving it (each of up, down, left and right shown to act), the A held at launch ignored, the game picked running (its picture as in the dmg-acid2 case) and remembered in `luwii/last-game.dat`; an empty folder says "No game found" through the list too. A **network retry case** (#92) makes the first bring-up of the Wii's network fail (`--test-net-fail 1`) and the fake server drop the first request for the game's set: the HOME menu's Achievements screen must say "Login failed: trying again" pixel for pixel as `test_menu` draws it (`tests/osd/account-retrying-dmg-acid2-640x480.ppm`), and after the pause (`--test-retry-ms`) the network, the login and the set must come mid-game, each retry logged once, and both unlocks reach the server. Not covered: the controllers (by hand, below) and a real Wii's timing. The unit tests also cover the Wii's pure C parts on Linux: the 4x4 texture tiles (`test_tile`), the pacing and audio rate (`test_pace`) `args.txt` (`test_args`) and the log history (`test_log_rotate`), and the name lookup's rules (`test_net_resolve`: IP addresses without DNS, failed lookups retried 500 ms apart, at most 10 times and never past the connect timeout, several addresses).

The **game list test** (`tests/unit/test_game_list.c`) checks which files are games, the order by name, the last game selected, moving with repeat, pages and the clock wrapping, buttons held from before the list doing nothing, scrolling on several screens, and compares the drawn screen with `tests/osd/list-*.ppm` (checked by eye; a long name cut with "...", accented letters).

The **on-screen notes test** (`tests/unit/test_osd.c`) checks the popup's queue (order, unlocks first, a full queue) and timing, its place on several screen sizes (one line on narrow ones) (as in the visual prototype on 640x480), long titles cut with "..." while the points stay, accented and typographic characters, and compares the drawn popup with reference images in `tests/osd/` (checked by eye when they were made).

## Editor setup (VS Code)

The Wii toolchain lives in the Docker image, so editors cannot see the Wii headers by default. Copy it out once (about 460 MB, outside the repository):

```sh
tools/setup-ide.sh          # -> ~/.local/share/luwii/devkitpro; run again after pulling a new image
```

Then run `make` once, open the repository in VS Code, install the recommended extensions and select the IntelliSense configuration **LuWii (per file)** in the status bar (or **C/C++: Select a Configuration** in the command palette). The choice is remembered.

`make` writes `compile_commands.json` (git-ignored): the compiler and flags of every C file of ours, so VS Code analyses each file with the right ones and there is nothing to switch:
- the SDL2 files with the SDL2 headers;
- the Wii files with devkitPPC and libogc (from the copy above); the `spikes/` are built by their own devkitPro Makefiles, so their entries are a close approximation;
- the platform-independent code with the host compiler.

`make` rewrites it when the Makefile, a source folder or the devkitPro copy changes; `make compile-commands` rewrites it always (after changing `CC` or `LUWII_CFLAGS`, or installing SDL2). A header is analysed in the context of a source file that includes it. The **LuWii (per file)** configuration has no fixed compiler on purpose: a `compilerPath` in the active configuration would replace the compiler of every entry. The two other configurations, **Wii (devkitPPC)** and **Linux (host GCC)**, are the old single-platform ones, for when the file is missing. Builds still run in Docker; the local copy is only for the editor.

## Running

**On Linux** (SDL2), with a ROM of your own in the git-ignored `roms/` folder:

```sh
build/linux/luwii-sdl2-gambatte roms/<game>.gb
```

A game in a `.zip` opens as it is, on the PC and on the Wii: LuWii reads the first file inside with a Game Boy extension (`.gb`, `.gbc`, `.dmg`; a readme before it does not matter), so `roms/<game>.zip` works the same. Its battery save is named after the zip (`<game>.srm`, as RetroArch names it), so a game zipped or not shares the same save, and RetroAchievements knows it by the game inside, as the loose ROM. A zip that is damaged, holds no game, or a game over 8 MB is refused with a message saying which (`.7z` is not read).

| Keys | RetroPad | | Keys | |
|---|---|---|---|---|
| arrows | D-pad | | F11 | full screen |
| X / Z | A / B | | Esc | quit |
| S / A | X / Y (turbo A / B in Gambatte) | | | |
| Enter / Right Shift or Backspace | Start / Select | | | |
| Q / W | L / R | | | |

These are RetroArch's default keys (plus Backspace as a second Select), by physical position: the same on US and ABNT2 keyboards. The first game controller found also works, mapped by button position on every pad, Nintendo layouts included: bottom button = B, right = A. The picture is scaled by whole multiples only (`--scale N`, default 4; the window can be resized), so pixels stay square and sharp. The emulation follows the audio clock: it waits whenever more than 64 ms of sound is queued (`--audio-latency`), and a timer at 105% of the game's frame rate keeps it from running fast when the core makes little sound. If the audio device stops taking sound for 250 ms, playback restarts; after three such stalls the sound is turned off. With `--no-audio`, or without a usable audio device, the timer alone paces the game. There is no vsync for now, so an occasional torn frame is possible. Battery saves (below) go next to the ROM, or in `--save-dir DIR`. `--help` lists every option.

**In Dolphin** (Flatpak `org.DolphinEmu.dolphin-emu`): put a game in the virtual SD card's `luwii/roms/` folder, then

```sh
mkdir -p ~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-dev/sd/luwii/roms
cp roms/<game>.gb ~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-dev/sd/luwii/roms/
tools/build.sh . wii
tools/run-dolphin.sh build/wii/luwii-gambatte.dol 600     # at most 10 minutes
tools/run-dolphin.sh spikes/m0-hello/m0-hello.dol 40
LUWII_GDB_PORT=2345 tools/run-dolphin.sh build/wii/luwii-gambatte.dol 600   # wait for gdb
```

The script uses its own Dolphin profile, a virtual SD card backed by a folder, and prints the program's log (OSREPORT) when Dolphin closes. Its graphics settings are the console's (native resolution, the TV framebuffer in the console's memory), so what the program reads back is what it drew. Dolphin uses the host's network stack, so network bugs specific to the Wii do not reproduce there.

Started without a game, the Wii program lists the `.gb`, `.gbc`, `.dmg` and `.zip` files in `luwii/roms/` (by name, without the extension), on the SD card or, if the SD card has no `luwii/` folder, on a USB drive: up and down (D-pad or stick) move one game, left and right one page, A (2 on the sideways Wii Remote) plays, HOME (or Start + Z held a second on the GameCube controller) goes back to the Homebrew Channel. In a game, HOME (or Start + Z) pauses it under the HOME menu: Resume (also B or HOME), Achievements (the account and the game's unlocks; A opens the Achievements screen: achievements on or off, log in, log out), Reset (the game starts over, its battery save and its clock kept), Quit game (the battery save written, back to the list; achievements stay logged in). Up and down move, A chooses. The list starts on the last game picked in it (kept in `luwii/last-game.dat`). A ROM given in `args.txt` or by the loader starts directly. Arguments go in `luwii/args.txt` (words separated by spaces or lines, `"quotes"` for names with spaces, `#` comments) or come from the loader (`meta.xml`, wiiload): a ROM path, `--option KEY=VALUE`, `--log-level`, `--no-achievements`, `--ra-host URL`, `--overlay`. The health overlay (top left: FPS, missed refreshes, how long the game, the picture and the whole pass take, free memory, the network, the controller's link) starts on with `--overlay` and is turned on or off in game by holding L + R (Classic or GameCube controller) or A + B (Wii Remote) for a second; the same numbers go to the log every 5 minutes either way. Achievements: see RetroAchievements below (log in from the HOME menu, or copy the PC's `retroachievements.cfg`). Settings changed in the menu are kept in `luwii/settings.cfg` (for now `achievements=on|off`). The log is written to `luwii/luwii.log`; the four runs before it stay as `luwii.1.log` (the last) to `luwii.4.log`, so a test session on the console can be read afterwards. Each log says where the program was started from (which Homebrew Channel app) and with which arguments, each controller connected or disconnected (any port, the Wii Remote's expansion too), why Wii Remote 1 disconnected (idle for 5 minutes, its power button, the batteries, the signal lost), each moment it could not be read, even a fraction of a second, each time its Bluetooth link was slow (100 ms or more), its battery level, player 1's controllers that were used with their presses (any button), the HOME menu opened and what was chosen, and why it closed (HOME in the list, Reset, Power, an error). The log is written and synced to the card by a thread of its own, so a slow card never stops the game: at least every 5 s when there are new lines, and before each closing step (each is logged before it runs), so a Wii forced off keeps its log up to the last few seconds. It is written in batches by a thread of its own (within 20 ms on an error line), so the game never waits for the SD card, and to the debug output (Dolphin's OSREPORT, a USB Gecko). `luwii/system/` is the core's BIOS folder; `luwii/saves/` holds the battery saves (below), written by a thread of their own, so the game never waits for the card either. The picture is a whole multiple of the game's size (3x on 640x480), centred, in the console's own video mode (480i, 480p or PAL, from the Wii's settings). Known limits (#51): with the Wii set to 16:9 the TV stretches the picture sideways; on PAL 50 Hz the console stretches 480 lines to 576, so the rows are not all the same height; in 480i the deflicker filter softens the edges a little (on purpose, against flicker on a CRT). The game runs one frame per TV refresh (0.35% faster than a real Game Boy on 60 Hz, which nobody notices) with the sound following it; on a 50 Hz TV it keeps its own speed and some frames are not shown. If the sound runs dry (a slow moment), it pauses for 62 ms to refill rather than crackle.

| Controller | D-pad | A | B | Start | Select | HOME menu |
|---|---|---|---|---|---|---|
| Wii Remote, sideways | D-pad | 2 | 1 | + | − | HOME |
| Classic Controller | D-pad or left stick | a | b | + | − | HOME |
| GameCube controller | D-pad or stick | A | B | Start | Z | Start + Z for a second |

The Classic's x / y / L / R / ZL / ZR and the GameCube's X / Y / L / R are the RetroPad's X / Y / L / R (/ L2 / R2). The console's Reset button quits at once (the battery save written); Power turns the Wii off.

**On a Wii** with the Homebrew Channel open:

```sh
WII_IP=<wii-ip> tools/send-wii.sh build/wii/luwii-gambatte.dol
```

Or copy `build/wii/apps/luwii/` to `apps/luwii/` on the SD card: it shows up in the Homebrew Channel. `make release` (in the build container, after `make wii`) makes the same zip the releases carry, in `build/release/`, after checking the app: every file there, `meta.xml`'s version the program's, the icon's size. A `v*` tag makes CI build it into a draft GitHub Release (`.github/workflows/release.yml`), with the notes from `CHANGELOG.md`; the maintainer tests that zip on a Wii, then publishes it. `build/wii/apps/luwii/` also holds `licenses/` and `luwii-source.tar.gz` (the exact source, about 2 MB): the program is GPL-2.0 (Gambatte), and whoever passes it on passes on the whole folder. CI uploads it as the `luwii-wii` artifact.

### Battery saves

A game whose cartridge has a battery keeps its progress in `<game>.srm`, and a cartridge with a clock (Pokémon Gold and Silver, for example) its time in `<game>.rtc`, named after the ROM as in RetroArch. They are loaded at start and written about 2 s after the game stops changing them (at most every 30 s while it keeps changing them), and once more on exit; the game can be turned off a few seconds after saving in it. A write never leaves a half file: it goes to `<game>.srm.tmp`, synced, then takes the old one's place, and a write cut short is sorted out at the next start. A save of the wrong size is never written over: it is renamed to `<game>.srm.kept` (then `.kept2`... up to `.kept9`; after that it is left where it is and the game is not saved) and the game starts afresh, with a note on screen; one that cannot be read is left alone and that game is not saved that time. A write that fails is tried again 30 s later, with a note on screen (at most one every 5 minutes); if the card failed in the middle of one, the save left in `<game>.srm.tmp` is put back before the next write. The `.srm` is the same file as RetroArch's and moves between the PC and the Wii; the `.rtc` holds the clock in the machine's own byte order, so it stays on its machine. The headless runner saves only with `--save-dir DIR`.

## RetroAchievements

This is an **unofficial, unapproved** client. Until RetroAchievements approves it, the server treats it as an unknown client: login and **casual (softcore)** unlocks only, no hardcore. The client identifies itself with its own User-Agent (`LuWii/<version> (<platform>) <core>/<version> rcheevos/<version>`) and never with another emulator's. Development uses test accounts.

On Linux, log in once; the password is asked for in the terminal (not shown, never stored) and only the token is kept, in `~/.config/luwii/retroachievements.cfg` (mode 0600; delete it to log out):

```sh
build/linux/luwii-sdl2-gambatte --ra-login YourTestAccount
build/linux/luwii-sdl2-gambatte roms/game.gb          # achievements on (casual) when logged in
build/linux/luwii-sdl2-gambatte --no-achievements roms/game.gb
```

The connection is plain HTTP, as on the Wii (no TLS there): the **password** (once, at `--ra-login`) and then the token travel unencrypted, readable by anyone on the network path. Use a test account, not your main one, until TLS exists on Linux (#44). In the SDL2 window, a popup at the bottom left shows each unlock, the login result and problems (offline, an unknown game) for 4 s each, one after the other, as in the visual prototype; unlocks go first. Its position will be a setting. Unlocks show in the log (`[ra  ] I Unlocked: ...`); an unlock that fails to send is retried, so is a login with the stored token that gets no answer (60 s later, the pause doubling up to 5 min, for the whole session; a token the server refuses is not) and the game's achievements when their request gets no answer (3 more times, 15, 30 and 60 s later), and the program waits up to 5 s on exit for requests still in flight (an unlock above all). `--log-level ra=debug,http=debug` shows every step, with the token redacted.

**On the Wii**, log in from the HOME menu: Achievements, A, then Log in opens an on-screen keyboard (D-pad to move, wrapping around at the row's ends; A types, B erases, + is Done, − or L is Shift, R the symbols, X a space, HOME cancels; on the sideways Wii Remote, B is R and A is X; the password shows as dots). The password goes to the server once, over plain HTTP like the PC's `--ra-login`, and is wiped from memory; only the token is kept, in `luwii/retroachievements.cfg` on the card. Or log in on the PC as above and copy `~/.config/luwii/retroachievements.cfg` there (next to `args.txt`). With the file there, achievements are on (casual), with the same popup over the game as on the PC; without it, the game runs, a popup says you are not logged in, and the Wii's network stays off until you log in. Popups wait under the HOME menu and show again when it closes. Log out (same screen) deletes the file; Achievements: Off (same screen, kept in `luwii/settings.cfg`) stops sending anything to RetroAchievements, and On again starts them in the game being played. Treat the card's copy of the token like the PC's: anyone who copies the card can use it, and deleting the file does not revoke the token. `--no-achievements` and `--ra-host URL` work in `args.txt` as on the PC. On exit the Wii waits up to 5 s for requests in flight (only with the network up) and 3 s for the network to stop (15 s more if it is still aborting the network bring-up), then leaves a stuck network behind and goes on closing; `--log-level ra=debug,net=debug,http=debug` shows the login, each name lookup and connection, and every request, redacted.

## Use of AI

This project is developed with heavy assistance from AI coding agents (Claude Code). How changes are checked:

- **CI** builds the Wii and Linux targets on every pull request, and `main` is protected: a pull request cannot be merged until the required checks pass: `wii`, `linux` and `sanitizers`. CI also runs the unit and picture tests (`make test`) on Linux, and runs them again with AddressSanitizer and UndefinedBehaviorSanitizer (the `sanitizers` job, `make SANITIZE=1 test`; see Testing).
- **Independent AI review (project rule):** before a pull request is opened, a separate agent session, without the author's context, reviews the diff. Its findings and how each was handled are listed in the pull request. The reviewer is also an AI and may share the author's blind spots.
- **Real runs:** changes that touch networking, the CPU cache, performance or other hardware-specific behavior are run in Dolphin, and are not considered done until they have also run on a real Wii. Each pull request says whether that happened; if not, a follow-up issue tracks the hardware test.
- **The maintainer** reviews the scope, the decisions and the observed behavior described in each pull request, and merges every pull request. The maintainer is not a C/C++ expert, so line-by-line code review relies on the checks above.

We do **not** send AI-assisted code to upstream projects whose contribution policies forbid it. See [AGENTS.md](AGENTS.md).

## No ROMs

This repository contains no game ROMs, BIOS files or copyrighted game data, and never will. Tests use public homebrew or test ROMs only.

## License

Our code is released under the [MIT License](LICENSE). Third-party components keep their own licenses; see [THIRD_PARTY.md](THIRD_PARTY.md). A distributed `.dol` is covered by the license of the core linked into it (for example, GPL-2.0 for Gambatte).
