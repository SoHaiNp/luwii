# Testing

Tests compare against ground truth wherever it exists (upstream reference images, response bodies byte for byte). The picture, popup and HTTP comparisons, and the secret scans, each have a **negative control**: a deliberate change that the check must catch, so a check that passes cannot be blind.

| Command | Where it runs | What |
|---|---|---|
| `make test` | locally; CI's `linux` job | unit tests, screen drawings, HTTP, achievements, pictures, battery saves, the license script, the release script |
| `make SANITIZE=1 test` | locally; CI's `sanitizers` job | the same, with AddressSanitizer and UndefinedBehaviorSanitizer |
| `make check-licenses` | after `make wii`; CI's `wii` job | the licenses of everything linked into the `.dol` |
| `make check-licenses-linux` | CI's `linux` job | the same for the PC programs, sources only, as warnings |
| `make test-dolphin` | locally only | the Wii program in Dolphin: 23 cases and the NES test, several minutes |

`main` is protected: a pull request cannot be merged until `wii`, `linux` and `sanitizers` pass. What only a real Wii can show (its network stack, CPU cache, timing, real controllers) is tested by hand; see [Not covered](#not-covered).

## `make test`

It runs, in this order (Makefile, target `test`):

1. the unit tests (`tests/unit/`);
2. the screen drawings: `test_osd`, `test_game_list` (its covers too), `test_console_list` and `test_menu` against `tests/osd/`;
3. the HTTP test (`tests/http_live.py`);
4. every core's tests (`CORE_TESTS` in `cores/<core>.mk`), with the one program that holds them all: Gambatte's, the achievements test, `tests/cheevos_live.py`, the picture tests, `tests/acid2.py`, and the battery save test, `tests/battery.py`; FCEUmm's, [the NES test](#the-nes-test), `tests/nes.py`; then `test_cores` (#115, `tests/unit/test_cores.c`): a Game Boy game (dmg-acid2), a NES game (`tests/nes_rom.py`'s), the GB game and the NES game again, in one process as the Wii plays them; each game must go to its core and show the same frame 180 both times (a core's state kept apart from the other's), at its own frame rate. Under `SANITIZE=1` it has its own leak suppression for Gambatte's resampler (`tests/lsan-test-cores.supp`; see [cores.md](cores.md#problems-met));
5. the license script's test (`tests/check_licenses.py`);
6. the release test (`tests/release.py`);
7. the covers test (`tests/covers.py`).

Python scripts use the standard library only. Output goes to `build/test-output/` (the emulator frames as PNG files); CI uploads it as the `test-output` artifact.

### Unit tests

| Test | Covers |
|---|---|
| `test_args` | `luwii/args.txt` parsing on the Wii (`src/platform/wii/args.c`, pure C) |
| `test_audio_ring` | the audio ring buffer shared with the DSP interrupt |
| `test_bench` | the benchmark bench (#18): average, median, p99 (nearest rank) and worst whatever the frames' order, the passes over the budget (one on it is not), the report and its file name (characters a FAT card refuses), the button script, the mistakes it refuses and the buttons the core reads from it |
| `test_battery` | when battery saves are written (2 s quiet, 30 s at most, retries, the first write of a new save) and `save_file`'s recovery, with a fake clock and a fake card whose rename acts like libfat's; the saves of v0.1.0 moved to the core's folder (#109): both files and their `.tmp` (a `.tmp` alone is moved and recovered there), none over a file or `.tmp` of the same kind, and none if one move fails (the first undone; the new folder used if an undo fails or a kind was skipped) |
| `test_cc_resampler` | our replacement for Gambatte's GPL-3.0 resampler |
| `test_cheevos_account` | the account file's `user=` and `token=` lines |
| `test_extensions` | the core's extensions: which files are games (`.zip` always, hidden files never) and the "No game found" message's list, cut short safely |
| `test_dropout`, `test_missed`, `test_health` | controller dropouts, missed refreshes and the health numbers |
| `test_game_list` | the game list (below) |
| `test_savestate_find` | a game's save states read from its folder alone (#16): the slots held (a state file, or its `.tmp` alone from a write stopped before its rename; not a folder, another game's, an 11th slot nor a picture), named after a zip's stem; the newest by the file's time (not the highest slot; the first of a tie; the file's time when its `.tmp` is there too), and that time given back; `lw_savestate_open` starting on that same slot (the one Last state loads); a folder that is not there |
| `test_crash` | the crash report and screen (#39): every field of the report, the registers four to a line (the fifth on the next), the log's recent lines in order, empty fields left out, a PC's 16 digits and load address, the text cut to its buffer but always ended, registers past the room dropped; the screen's technical lines (what and where, the address and thread, the stack as far as it fits, the version, build and core), each within 70 characters, and the screens against `tests/osd/crash-saved-640x480.ppm`, `crash-not-saved-640x480.ppm` (no HOME: the exception's own screen) and `crash-saving-640x480.ppm`, the preview approved for #39; from a USB drive only the second line changes. Negative control: one changed character must be caught |
| `test_console_list` | the consoles screen (#115): each console's message when it has no games (too many extensions to name: none cut), at most `LW_CONSOLE_LIST_MAX`, where it starts (the last console used if it has games, else the first that has), the pick only after an A held from before is released, moving with left, right, up and down and stopping at the ends, a console with no games refused with its message and the message gone at the next move, the screens it fits, a console whose folder set in `settings.cfg` cannot be read (#113: its message shown whenever it is selected, before any pick, and still opened when it has games), and the drawn screen against `tests/osd/consoles-640x480.ppm` (the Dolphin case's), `consoles-no-games-640x480.ppm` and `consoles-problem-640x480.ppm` (the `rom-folders` case's): the selected card filled gold, the others outlined in gold or, with no games, dim; twice the size on 1280x960, three cards inside the margins. Negative control: one changed pixel must be caught |
| `test_http`, `test_http_client` | URLs, request text, the response parser fed in pieces of every size, redaction; the client and queue over a scripted fake socket layer: no read above 48 KB, "try again" retried, the idle timeout, answers in order, secrets kept out of the log |
| `test_log`, `test_log_rotate` | log levels and module rules, the recent-lines buffer; the Wii's log rotation |
| `test_menu` | the HOME menu, the Achievements screen and the on-screen keyboard: presses and repeats, buttons held from before ignored, the tests' button scripts, choosing and going back, typing, the save state slots (#103: left and right only on Save state and Load state, round, held to repeat; the picture's place and shape in the box, the lit dot), and the drawn screens against `tests/osd/menu-*.ppm` (`menu-slot-*.ppm`: a slot with a picture, an empty one), `account-*.ppm` and `keyboard-*.ppm` |
| `test_net_resolve` | IP addresses without DNS, failed lookups retried 500 ms apart, at most 10 times and never past the connect timeout, several addresses |
| `test_osd` | on-screen notes (below) |
| `test_pace` | frame pacing and the audio rate |
| `test_cover` | covers (#16): a `.cmp` header taken (sides not a multiple of 8 rounded up) or refused (a byte too many or too few, cut short, over 168x240, empty, another magic, version or format); a picture shrunk into 168x240 by area averaging (one that fits copied, 2x, a wide and a tall one, 3 to 2 with a sample split between two) and placed in a box (its shape kept, centred, larger or smaller) |
| `test_settings` | `luwii/settings.cfg`: `achievements`, the game list's `list.*` (#16: every value read and written back, blanks allowed, unknown keys and values skipped), and `roms.<console>` (#113: blanks around the key, the `=` and the path and a trailing `/` dropped, the name in any case, a device's root kept, the last line wins, empty = the default, bad names, paths over 255 bytes and consoles past `LW_SETTINGS_ROMS_MAX` skipped and counted for the log), written back with every key and read the same, the longest file within `LW_SETTINGS_TEXT_MAX` |
| `test_state_file` | a save state's file (#103): the layout byte for byte as RetroArch writes it (padding, `END`), with and without the achievements' block; a replay block skipped, a file without `END`, damaged ones (a block past the end, no `MEM`, another version), the headerless old format and RetroArch's compressed one told apart; `lw_state_holds` (#16) finding a battery save in a state's core bytes (at the start, the middle, the very end; the old format), not when one byte differs, not in the achievements' block, not cut by the end nor longer than the state, an empty save always, a compressed or bad file never; the picture's PNG written from RGB565, XRGB8888 and 0RGB1555 frames and read back pixel for pixel, PNGs with each of the five filters in RGB and RGBA read, and cut, damaged, palette and unknown-filter ones refused |
| `test_tile` | the Wii's 4x4 texture tiles, against positions worked out by hand from the GX layout |
| `test_picture` | the picture's place and width (#106) for Gambatte's and FCEUmm's geometry, on the Wii's pixels (NTSC, PAL, 240-line modes) and a PC's; a 4:3 picture squeezed to 640, one too wide that drops to one line per line, no ratio, zero sizes |
| `test_zip` | the first game in a `.zip`, from archives made byte by byte so each case damages exactly one field; `lw_zip_kinds` (#114): the extensions inside (order, case, hidden files, `__MACOSX/`, folders, odd extensions, more than fit), a Game Boy game's zip not the NES's and the reverse, both kinds in both, a name too long to read kept, two small reads for a zip without a comment, nothing logged above debug |
| `test_game_file` | which files the Wii's game list shows (#114), on real files: loose games, a zip with a Game Boy game in a folder, a NES game's zip and a readme-only zip left out of the Game Boy list (and the reverse for the NES), a zip cut short, a folder named `.zip` and a missing file kept (opening them says why), hidden names never opened |
| `test_zip_index` | the index of what each zip holds (#114, `luwii/cache/zips.txt`): written and read back, a zip found only at the same size and time and name, a zip gone dropped, nothing to write when nothing changed, bad lines skipped (a cut-short last line too), a name twice taken once, the table growing up to `LW_ZIP_INDEX_MAX` |

**The game list** (`test_game_list`): which files are games, the order by name, the console's name in the title (#115), the last game selected, moving with repeat, pages, stopping at the ends, buttons held from before the list doing nothing, scrolling, an empty list, the `LW_GAME_LIST_MAX` cap, and the drawn screen against `tests/osd/list-*.ppm` (the carousel without covers, the Dolphin case's; the list layout with a long name cut with "...", accented letters). The covers (#16): a cover unknown until set, none, forgotten by a sort; where each layout puts its covers (the carousel's five, fewer at the ends; the grids' cells and rows scrolled; the list's one), each cover inside its box (the carousel, a grid), every box on the screen on PAL and 1280x960; moving in each layout (the carousel's ten, a grid's row); the screen's alpha (0 over a selected cover, `LW_GAME_LIST_DIM_ALPHA` over a dimmed one, opaque elsewhere and over a game without a cover); nothing dimmed with `list.highlight=frame`; the marquee (still a second, a pixel each 25 ms, a redraw due only when it moved, again from the start after a move, never for a name that fits); and `tests/osd/covers-*.ppm`, made with made-up covers (stripes, a wide and a tall one, every third game without) composited under the screen as the GPU does, for every layout and option, and the Dolphin `covers` case's screen with what the GPU draws left the stand-in colour. A game's details (#16, part 2): A opens them (not picked yet, no saves until the platform gives them), the cover alone at the left (1:1, never framed nor dimmed, the only see-through pixels), no marquee; left and right between the three buttons, stopping at the ends, up and down doing nothing; Last state answering with the newest slot when there are states and doing nothing without; its question only when the battery save is after the state (a second after it is enough; not at the same time, not without a battery save nor with a time unknown, not when it is the one inside the state), Cancel selected first, A on Cancel, B and `lw_game_list_close_details` (HOME) back to the details, right and A continuing, the details reopened not asking, the screen dimmed under it (the cover too), and on PAL and 1280x960 its box's gold corners and the selected Cancel inside the screen; Play picking; B, Back and `lw_game_list_close_details` (HOME) going back to the list on the same game; the slots kept within ten; the selected button's gold on PAL and 1280x960 in every layout; and `tests/osd/details-*.ppm` (a cover with states and a battery save, Play and Last state selected; no state, Last state dimmed; no cover, a name in three cut lines, a file name in two, all ten slots, Back; the newer battery save's line, its question with Cancel and with Last state selected). Negative control: one changed pixel must be caught.

**On-screen notes** (`test_osd`): the popup's queue (order, unlocks first, a full queue) and timing, notes paused under a menu, its place on several screen sizes (one line on narrow ones), long titles cut with "..." while the points stay, accented, typographic and malformed UTF-8 text, the red "problem" note, and the health overlay panel against `tests/osd/health-640x480.ppm`. Negative control: a changed reference must not match.

Reference images in `tests/osd/` were checked by eye when they were made; regenerate them with the test's `--update` (for example `test_osd tests/osd OUT --update`).

### The HTTP test

`tests/http_live.py` starts a small HTTP server on 127.0.0.1 and has the client (`tests/http_live.c`: real sockets, the worker thread and the request queue) fetch from it. Nothing leaves the machine.

- Bodies with Content-Length, chunked, delimited by the end of the connection and sent slowly, a 404, and a POST the server echoes back: each body compared byte for byte.
- The server checks it received our User-Agent and `Connection: close` on every request.
- Errors: a response cut short, a refused connection and an `https://` URL each fail with the right error; a request the server never answers is cancelled when the queue stops, in under a second.
- The client runs at `debug` level: its log must show every request with the password and token redacted (`[redacted]`), a token in a URL included. A request to `localhost` checks the name lookup.
- **Negative controls:** one changed byte in a body, and a password logged in the clear, must each be caught.

The same requests run on the Wii in `make test-dolphin` (`--wii build/wii/test_http_live.dol`): the program reads them from the virtual SD card and writes the answers and its log back there; Dolphin passes the console's sockets to the PC's, so the console reaches the server on 127.0.0.1. On top of the Linux checks, the Wii log must show the network coming up, the name lookup, a connection by address and one by name, the refused connection, and one connection that took the non-blocking path (more than one connect call).

When the network code changes, these were also checked by hand, by changing the code for one run (no option repeats them): "try again" treated as an error, a receive that blocks for seconds, a lookup that always fails, a blocking socket and a non-zero exit status must each fail the test.

**On a real Wii** (#55), the server listens on the laptop's address on the local network and the SD card carries the requests, the program and the answers:

```sh
python3 tests/http_live.py --wii build/wii/test_http_live.dol --host 192.168.x.y \
    --card /media/$USER/WII --out build/test-output/http-real-wii
```

It installs the Homebrew Channel app "LuWii - teste rede" (`apps/luwii-teste-rede/`) and `luwii-http/requests.txt` on the card, then serves on port 8765 (`--port`) until the card comes back with the answers. `--name` gives a name for the laptop that the Wii's DNS resolves, for the request by name. The script's docstring has the details.

### The achievements test

`tests/cheevos_live.py` runs both PC programs against a stand-in for the RetroAchievements server on 127.0.0.1. It speaks the same API, with achievements made up for dmg-acid2 (no real achievement data), and `HOME` points at the output folder, so a real stored account is never used. It checks:

- **login:** a password login (the token saved with mode 0600, neither secret in any output) and a wrong password;
- **a session with the token:** the game found by its hash, casual unlocks sent; the same game in a `.zip`, identified by the loose ROM's hash;
- **unlocks under stress:**
  - unlocks whose first attempts fail (retried and sent before exit);
  - twenty achievements earned in one frame (more requests than the HTTP queue holds);
  - unlocks that never get through (a clean exit; under `make SANITIZE=1 test`, without a leak);
- **refusals and outages:** an unknown game, a refused token (not retried), an unreachable server (the game still runs);
- **retries (#92):**
  - the fake server closes the connection (login and set), answers 503 with an HTML page (login and set), or resets the set's connection mid-answer: each is tried again and the unlocks still sent;
  - a password login with no answer is not retried, and there is no retry while achievements are off or the keyboard is open;
  - a password typed while the token's retry is under way is refused, and the retry still logs in;
  - the pause doubles, a token refused on its retry ends them, and a set is given up after 3 retries;
  - a game unloaded while its set waits for a retry;
- **save states (#103):** the headless runner's `--test-state 30,50` (saved after frame 30, loaded after frame 50): an achievement that needs 60 frames is not earned by frame 70 (a load that kept the 50 frames' count would earn it at 60) and is by frame 100 (one that started the count over would earn it near 110); the same state without its achievements' block (the core's bytes alone, RetroArch's older format) starts the count over: nothing by frame 100;
- **a big set (#87):** 300 achievements, 30 leaderboards and a long rich presence, built on the loader thread with no warning; leaving while the loader still builds the set waits for it (no leak under SANITIZE);
- **the SDL2 program, with and without `--no-achievements`:**
  - in its screenshot, the unlock popup must be in its place, pixel for pixel as in `tests/osd`;
  - without achievements there is no popup and no request at all;
- **memory reads:** achievements whose memory condition is false must never be sent:
  - one compares a byte with the wrong letter;
  - one reads the title as 16- and 32-bit values and must fire, while its twin reads the 16 bits byte-swapped and must not.

  That shows the game's memory is really read, in the right byte order.

Every request must carry our User-Agent. **Negative controls:** the secret scan must catch a planted token, and a changed popup reference must not match.

### The picture tests

`tests/acid2.py` runs [dmg-acid2 and cgb-acid2](../tests/roms/README.md) for 300 frames each through the headless runner, and compares the last frame with the upstream reference images pixel by pixel (5 bits per channel for CGB, the shade index for DMG). The ROMs and references are checked against `tests/roms/SHA256SUMS` first.

- **In the SDL2 program**, with SDL's dummy video and audio drivers (no window opens; the picture goes through SDL's software renderer), in a 3x window and in full screen (1024x768 under the dummy driver, so a 5x picture with black bars). The test reads back the whole window: the bars must be black, every Game Boy pixel a uniform square, and the result equal to the references. A wrong texture format, scaling or centring fails.
- **Zipped (#81):** the same games in a `.zip` (with a readme placed before the game) give the same pictures in all three. Damaged zips (a CRC mismatch, a zip cut in half, no game inside, a game over 8 MiB) are each refused with a plain-words error.
- **Negative controls:** for each passing case, one pixel of the emulator frame is changed to another valid shade or colour and must be reported; two runs change the colours on purpose and must not match; the uniform-square check has its own.
- **Not covered:** the XRGB8888 and 0RGB1555 texture formats (Gambatte uses RGB565) and GPU renderers such as OpenGL.

### The battery save test

`tests/battery.py` runs a small Game Boy program of our own (`tests/battery_rom.py`, written byte by byte: an MBC3 cartridge with save RAM, a battery and a clock, that counts its starts in the save RAM). The headless runner runs these cases:

- each run adds one to the count;
- a clock set back by hand is loaded and kept, also across a Reset (`--test-reset-frame`);
- without `--save-dir` the runner writes nothing;
- a save of the wrong size is kept aside untouched;
- a write cut short is sorted out both ways (a cut `.tmp` dropped, a whole one used);
- an unreadable save is never written over;
- a zipped game's saves are named after the zip and shared with the loose game, both ways.

The SDL2 program is checked for where it saves: next to the ROM, or in `--save-dir`.

### The NES test

`tests/nes.py` (`make test`) runs a small NES program of our own (`tests/nes_rom.py`, assembled by the script: an NROM cartridge with battery-backed work RAM that draws a fixed screen of tiles in four palettes and counts its starts at $6000). No free test ROM gives a known picture through FCEUmm's palette, so the picture is checked by colour *classes*: each of the program's colour numbers must come out as one colour, and different numbers as different colours.

- **picture:** the headless runner's last frame (256x224: FCEUmm drops 8 lines at the top and bottom) against the screen the script expects; **in the SDL2 program**, its screenshot through the dummy video driver, scaled back: a 1170x896 window, the picture at FCEUmm's 8:7 (#106), each NES pixel one colour wherever it fills a whole window pixel; found at the width before #106 (square pixels), it must fail;
- **battery:** the count 1, 2, 3 in `--save-dir`'s `.srm`; nothing written without `--save-dir`; the SDL2 program saves next to the ROM;
- **achievements:** against the fake server of the achievements test, with a set for console 7 made up for this ROM: one reads work RAM ($0010), one the battery RAM ($6000-$6002, through the core's memory map), and two that never hold must not be sent; the game is identified by rcheevos' NES hash (the ROM without its 16-byte header) and the User-Agent names `fceumm_libretro/SVN-<commit>`;
- **save state (#103):** saved after frame 30, the game reset after frame 60, the state loaded after frame 90: the count at exit is 1 (the state's), and 2 without the load; the state in RetroArch's format with its PNG;
- **zip (#107):** the ROM in a zip, after a readme, gives the same frame hash and picture as loose, shares its save, and is identified by the same hash; the zip's name reaches the core (`GET_GAME_INFO_EXT`): FCEUmm runs `nestest (Europe).zip` at PAL's 50.007 fps, `nestest.zip` at 60.0998.

**Negative controls:** the reference shifted by one tile, and one cell changed, must not match; with `--test-no-game-info-ext` (the frontend refuses `SET_CONTENT_INFO_OVERRIDE` and `GET_GAME_INFO_EXT`), the zipped game must fail to load.

**In Dolphin** (`tests/nes.py --dol`, `make test-dolphin`): the Wii program runs the ROM twice from the virtual SD card, then the same ROM in a zip. The framebuffer's picture against the reference, the count 1, 2, 3 in `luwii/saves/nes/fceumm/` (the zip shares the loose game's save; #109) while saves of the same name in `luwii/saves/`, where v0.1.0 kept the Game Boy's, and in `luwii/saves/gb/gambatte/` stay untouched, the same last frame each time, and every run ending by itself.

### The crash test

`tests/crash.py` (#39) runs the headless runner with `--test-crash 10`, a write to address 0 after frame 10 of dmg-acid2 (or of a NES program of our own when the program has no Gambatte):

- the runner ends by SIGSEGV, and its stderr holds the report: the version, the GNU build id, the platform, the core, the signal, address 0, the pc, the load address, the stack, the registers, the log's last lines (the game loaded);
- `tools/symbolize.py` with the runner names the planted line of `crash_posix.c` (found by its comment) and `main` as its caller.

Negative controls: without `--test-crash`, no report and status 0; `symbolize.py` refuses the SDL2 program (another build) and a file that is no report. With `make SANITIZE=1 test` no handler of ours is installed: the sanitizers' own report must show (UBSan's null store), not ours. It needs `addr2line` (binutils).

### The license script's test

`tests/check_licenses.py` checks `tools/check-licenses.py` (below) on a made-up map and tree: 91 checks (90 as root, where the unreadable-file case is skipped). Among the cases that must fail:

- GPL-3.0 notices planted in a linked file of the core, in one of ours, after a byte order mark, after the code, and in headers included by `"..."` and `<...>`; an SPDX GPL-3.0 tag; an SPDX MIT tag next to a GPL-3.0 notice;
- the upstream file left where an override belongs, or an override changed to carry GPL-3.0 code;
- a non-commercial notice, an unrecognised notice, a file with no notice and no `default`;
- an unknown or misplaced archive, an archive without its text, a library from outside `$DEVKITPRO`, an object it cannot trace.

Among those that must pass: a GPL-3.0 file in the core that is not linked, a map with translated section titles, SPDX `MIT OR Apache-2.0`, a new archive with its line and its text, `--sources-only` and `--warn-only`.

### The release test

`tests/release.py` checks `tools/make-release.py` on a made-up app folder:

- the zip holds `apps/luwii/` and `luwii/roms/` with an empty folder per `--rom-folder` (#113: `gb/`, `nes/`), nothing else, and reads back without a CRC error; a `--rom-folder` that is not one lowercase word is refused;
- the same folder gives the same bytes;
- each of these stops it:
  - a missing file, or a file left from an older build;
  - an icon that is not a 128x48 PNG;
  - a `meta.xml` whose version is not the program's;
  - a `SOURCE.txt` that names no commit;
  - with `--release`, uncommitted changes (without it, such a build is still zipped).

With `--elf` it writes a second zip, `luwii.elf` with the app's licenses, its source (`luwii-source.tar.gz`, the app's) and a README; a file that is not an ELF stops both zips, and `--elf` alone is refused.

It also checks `tools/release-notes.py`: only its version's section, never one still marked unreleased or missing, trailing link definitions dropped, the install line printed. And the real `meta.xml` and `CHANGELOG.md` must carry the program's version, and `icon.png` must be a 128x48 PNG.

### The covers test

`tests/covers.py` checks `tools/covers.py` (#128, [covers.md](covers.md)) offline: a made-up card, with made-up No-Intro lists and thumbnails served from a local HTTP server (`--database-url`, `--thumbnails-url`).

- **PNG:** every row of the test pictures uses the next filter (none, sub, up, average, Paeth).
  - Read back to their pixels: RGB (also interlaced), RGBA, 16-bit RGBA, 1-, 2- and 4-bit grey, 16-bit grey with alpha, a palette with transparency, an RGB transparent colour, and a 16-bit grey one matched on all 16 bits.
  - Refused: a GIF, a PNG claiming 60000×60000 (before any memory is taken), and one cut short.
- **Fitting:** a picture is shrunk into 168×240 by averaging, its shape kept, never enlarged; transparency goes on the panel colour.
- **CMPR**, read back with the test's own reading of the GX layout (`gx_decode`, Dolphin's 5/8 blend), not the tool's:
  - the header and size; a flat block's bytes (c0 > c1; black as 1 and 0);
  - a 16×8 picture with each 4×4 block its own colour (the tiles' and blocks' order, the colours' byte order);
  - a block half red, half blue (the indices' bit order);
  - a gradient that comes back close (over 35 dB);
  - a 13×10 picture padded to 16×16 with its edge pixels.

  A wrong order or byte order fails one of these.
- **A run:**
  - The games come from a console's folder, the folder of `roms.gb` in `settings.cfg`, `luwii/roms/`, and a `usb:/` folder with `--usb`. A hidden `._Alpha.nes` is no game.
  - They are named by CRC: a `.nes` with its header, and a headered `.nes` in a `.zip`, the zip's first game file (a larger one after it and a `__MACOSX/` file are not taken). Or by file name: two hacks, to the USA release, from one download; a name that only one title starts with.
  - A name that two titles start with is not guessed. A game nobody knows, and one with a title but no picture, are said.
  - A thumbnail that is a libretro-thumbnails link is followed. A `--from` picture named after the ROM is used.
  - A player's `.png` is never touched, and no `.cmp` is made beside it, though its game has a picture. One the Wii cannot read is said. No `.tmp` is left.
- **Runs again:**
  - A second run makes nothing and downloads nothing, the missing picture included.
  - `--dry-run` writes nothing on the card.
  - `--offline` downloads nothing (and says a list is not kept), and uses what an earlier run kept.
  - `--replace` makes the `.cmp` again.
  - `--console` given twice looks once.
  - A folder without `luwii/` is refused, and a `usb:/` folder without `--usb` is said and skipped.
- **Failures:** a zip whose data is broken, a picture cut short by the server and a bad picture in the cache each fail their game only, with no traceback, and the other games are made. The cut picture is not kept, and the bad one is deleted and downloaded again by the next run.
- **The consoles** the tool knows are the cores' `CORE_SYSTEM`, and every `cores/*.mk` has one: a new core needs a line in its `CONSOLES`.

## `make SANITIZE=1 test`

The same tests with AddressSanitizer and UndefinedBehaviorSanitizer compiled into everything, Gambatte included. The full-screen SDL2 cases keep the sound on (SDL's dummy audio driver), so the audio path runs too. In the code the tests reach, any read or write outside allocated memory, use after free, undefined behaviour (signed overflow, bad shift, misaligned access...) or leak stops the program with a report and fails the test.

The build goes to `build/linux-san/` and `build/lib/linux-san/`, and the images to `build/test-output-san/`. Leaks inside system libraries we do not control can be listed in `tests/lsan.supp` (empty for now). CI runs it as the `sanitizers` job and uploads `test-output-san` when it fails.

## The headless runner by hand

```sh
build/linux/luwii-headless --frames 300 --hash-every 60 \
    --option gambatte_gb_hwmode=GB --dump frame.ppm tests/roms/dmg-acid2/dmg-acid2.gb
```

It prints `frame <n> <hash> <w>x<h> <format>` for the hashed frames. The hash is computed from pixel values with the unused bits masked, not from memory bytes, so it does not depend on byte order: the Wii program in Dolphin gives the same hash as the PC. A core option with an unknown name or value is an error, never a silent fallback to the default.

## The license check

`make check-licenses` (`tools/check-licenses.py`; CI runs it after the Wii build) reads the `.dol`'s link map (`build/wii/luwii.elf.map`).

- **Tracing:** every object and archive member that went in is traced back to the file it was compiled from, only through places the build makes:
  - our objects in `build/wii/obj/`, with their `.d` files, which also name every header used;
  - `libluwii_core.a`;
  - each core's libraries, traced to its copy in `build/cores/<core>/wii/`, overrides included (the core's names are prefixed in the library, not in its objects' names, so the trace is the same).

  Any other object or archive fails, and so does a member line it cannot read. The headers the core's files include are followed by name.
- **Classifying:** each file is classified by its SPDX tag or, without one (a MAME `license:` tag counts, but its header's phrases are still read), by known phrases in its leading comments (GPL and LGPL with their versions, MIT, BSD, zlib, ISC, ZPL, MPL, Apache, non-commercial, public domain). A bare "GPL" next to a versioned GPL notice in the same header is the notice's own wording (the FSF's text says "the GNU General Public License" again), not a second license; alone, it is the class `GPL`, which no allow-list has. Red flags (GPL version 3, non-commercial terms) are looked for in the whole file, whatever its header says.
- **Allowing:** every class must be in every core's allow-list (`dist/wii/licenses/gambatte.allow` and `fceumm.allow`: `--core` once per core; the program must meet each core's license). The `default`, `file` and `archive` lines of all of them add up. A file with no notice takes its project's license from that list, but only if it has no license-like word at all: a notice the check does not know fails as "not recognised". A `file` line gives one file its class, after reading it (FCEUmm's `md5.c` says only "licensed under the GPL"). It stands only for what the check cannot read (no notice it knows, or a bare "GPL"): any license the check does read in that file, and the red flags, still count, and a `file` line for a file not linked fails.
- **System libraries:** libraries without sources here (libogc, libfat, newlib, zlib, GCC's runtime) must come from `$DEVKITPRO`. Each needs an `archive` line in the allow-list, by its path under `$DEVKITPRO`, naming its text in `dist/wii/licenses/` (`none` for GCC's runtime). A new one fails until it is added.

A failure names the file, the license and the text found; `-v` lists every file with its class. `make check-licenses-linux` does the same for the PC programs, sources only and as warnings, as they are not distributed.

## The Dolphin test

`make test-dolphin` builds the Wii program (through Docker), then runs `tests/dolphin.py` and the HTTP test's Wii variant. It is local only: it needs the Dolphin Flatpak and takes several minutes (26 cases, about 38 Dolphin runs). `--only a,b` runs some cases.

Dolphin runs with a profile and a virtual SD card of its own (`~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-test`, emptied for each case), so the development profile is never touched.

**In every run**, Dolphin's log is checked for invalid memory accesses (`tools/run-dolphin.sh` turns the panic dialogs off and logs in English). One known fault is only noted, not failed: a read in libogc's last reset pass after the program's last log line, a Dolphin JIT defect (#84).

| Case | What it checks |
|---|---|
| `dmg-acid2` | 300 frames: the frame hash equals the PC's; the GPU framebuffer, read back by the program, holds the game at the core's shape on the Wii's pixels (#106: 528x432 on 640x480, 3 lines per line), centred on black, each Game Boy pixel one colour wherever it fills a whole Wii pixel, equal to the reference, the log's `picture:` line saying so; at the width before #106 (480) it must fail; the TV picture (XFB) has the same colours in place; the DSP played the game's sound at the game's speed (none dropped, next to none missing); the log on the card was written with no warning, says where the program started from, its arguments, the controllers connected and why it closed; of five earlier logs, the four latest moved up one and the oldest is gone; without an account file the network never starts |
| `cgb-acid2` | the same without the TV check; a log rotation that fails keeps the last log and adds this run after a warning |
| `scalers` | dmg-acid2 again with `--test-scaler linear`, then `sharp` (#106): the same 528x432 place; wherever a game pixel's neighbours across are its colour, the same colour as the nearest picture of `dmg-acid2` (run it first); blended colours where two meet, which the nearest picture has none of; each game line's screen lines alike (within 2 per channel: the GPU's rounding), so no two lines are blended. Negative controls: compared two game pixels off, they differ; a screen line made the mean of two game lines is caught |
| `no-game` | without a game the program says so and exits, directly and through the list, naming `luwii/roms/gb` and `luwii/roms/nes`, both made at start (#113) |
| `achievements` | an account file on the card and the fake server of the achievements test: the Wii logs in, identifies the game, earns the two achievements whose conditions hold (one reads 16- and 32-bit values, so a byte-order bug on the big-endian Wii would lose it) and sends them in casual mode with the Wii User-Agent; the unlock popup in the framebuffer pixel for pixel as `test_osd` draws it, the rest of the screen as without achievements; no secret in the logs |
| `power-cut` | `--test-power-cut` turns the Wii off mid-game without closing the log: the lines from after the game started are on the card |
| `net-stall` | `--test-net-stall`: the login's DNS lookup never comes back; the exit still happens, the worker left behind after 3 s with a warning saying what it was doing |
| `slow-frame` (#67) | `--test-slow-frame`: exactly one missed refresh logged, its parts adding up to the pass |
| `slow-card` (#73) | `--test-slow-card`: a slow card misses no refresh; the closing steps wait for their syncs |
| `battery` (#30) | the battery test's counter program three times on one card: cut off by a power cut with a slow card (the save written while the game ran is there, written by the save thread, no refresh missed, the clock in the Wii's byte order); normally, with both files put back where v0.1.0 kept them, `luwii/saves/` (they move to `saves/gb/gambatte/`, logged; another game's save there stays; the count goes up, a clock set by hand is kept); then with the save written by the game's thread (`--test-save-no-thread`), which must miss refreshes |
| `pad-dropout` (#75) | a controller dropout and a disconnect with its reason, logged; no dropouts in the normal runs |
| `overlay` (#13) | `--overlay`: the health panel at the top left, and the health lines in the log |
| `null-read` | positive control of the memory-access check: `--test-null-read` must be caught |
| `crash` (#39) | Dolphin's MMU on (`LUWII_DOLPHIN_MMU=1`: a bad access raises the CPU's exception, as on a Wii, instead of a warning): `--test-crash` writes to address 0 at frame 60 of dmg-acid2; `luwii/crash/1.txt` holds the version, this build's commit, the core, a DSI at address 0 in the main thread, the pc, LR and DSISR, the stack and the log's last lines; `tools/symbolize.py` with `build/wii/luwii.elf` names the planted line of `crash.c` and `play_game` among its callers; the TV's framebuffer after it (`--test-crash-shot`, YUY2) has `crash-saved-640x480.ppm`'s luma pixel for pixel but in the rows of the report's number and the technical lines, which hold gold and dim text (negative control: `crash-not-saved` must not match; the picture is `crash-screen.png`); the program goes back to the loader by itself (no one watching: `--frames`), with no `exit:` line. The next start logs a warning naming the report and writes `noticed.dat`; the one after says nothing (negative control), and neither writes a report |
| `big-set` (#87) | a big achievement set built on the loader thread: no refresh missed, both unlocks sent |
| `big-set-inline` | negative control: the same set built on the game's thread (`--test-set-inline`) must miss refreshes |
| `slow-set` | `--test-slow-set`: no refresh missed, the exit waits for the loader |
| `game-list` (#78) | started with no game: the consoles screen first (#115), pixel for pixel as `test_console_list` draws it, an A held at launch ignored there; the Game Boy list opens on the game in v0.1.0's `last-game.dat`, its screen pixel for pixel as `test_game_list` draws it; the game picked runs and is remembered in `last-game/gb.dat` and `last-console.dat` (the old file untouched); a second run with 20 games shows right, down (ten, in the carousel), left and up each act; a third with a ROM in `args.txt` skips the screens and writes no last game |
| `covers` (#16) | the Game Boy list in the carousel with a `.cmp` cover (made by `tools/covers.py`'s encoder from a picture of gradients and squares), a player's `.png` (120x200, one colour) and a game without one: where the screen is opaque, pixel for pixel `tests/osd/covers-dolphin-640x480.ppm`; the middle cover, drawn 1:1, exactly the texels `tests/covers.py`'s own reading of CMPR gives (negative control: not the picture before CMPR); the `.png`, shrunk to a side cover, its colour dimmed by the screen's alpha (within 3); the log's covers line (2 read, 1 game without one) |
| `consoles` (#115) | consoles -> NES -> its game (FCEUmm) -> Quit game -> the NES list -> HOME -> the consoles, on the NES -> Game Boy -> its game (Gambatte), each step in the log in order; each console's last game and the last console written. A second run with no NES game and the NES as the last console: it starts on the Game Boy, picking the NES says why and opens nothing, HOME on the consoles leaves the program. A third with a NES game and the NES as the last console starts on the NES, and the Game Boy list starts on its own last game, not v0.1.0's `last-game.dat` |
| `rom-folders` (#113) | games in `luwii/roms/gb`, in a NES folder set in `settings.cfg` (`roms.nes=sd:/collection/nes/`) and in `luwii/roms`: the cards count each console's (a name in both listed once, from `roms/gb`; a NES game in `roms/gb` and a Game Boy zip in the NES folder left out; `luwii/roms/nes` not read), the Game Boy game picked opens from `roms/gb`, Quit game, HOME, the NES game opens from the folder set; `cache/zips-nes.txt` written. A second run with `roms.nes=usb:/roms/nes` (Dolphin has no USB drive): the NES card, the last console, says it cannot read it, pixel for pixel `consoles-problem-640x480.ppm`, and the NES games in `luwii/roms` still open |
| `zip-game` (#81) | zips without a game for any core (a SNES game's, a readme only) are left out of the list (#114: each named in the log, "2 zips left out", 3 games listed, not 5); a zip cut in half stays listed and, picked, shows the error, closed by HOME without leaving the list; a zipped dmg-acid2 runs with the same picture and is remembered; `luwii/cache/zips.txt` holds the 4 zips' kinds: the consoles screen reads them ("0 known, 4 read"), the list after it and the list shown again open none ("4 known, 0 read"), and a second run loads the file and lists `Readme.zip` once it holds a game (Dolphin stamps every file with the run's time, so that run reads them all again) |
| `bench` (#18) | `--bench` on dmg-acid2 with a button script (which the game ignores): the last frame is the PC's at that frame count, the report on the card names the build's commit, the game's size and CRC32 and the script, its table holds together (the parts inside the pass, median ≤ p99 ≤ worst), and a second run takes the next number; a bad `--bench-keys` is refused, with no report |
| `home-menu` (#79) | four runs: the menu over the dimmed game and Resume; Reset (the count goes up, the clock kept); Quit game (save written, back to the list, the next game's achievements with one login); a late unlock answer after the game is gone |
| `details` (#16) | the counter ROM picked from the list: the details opened by A and left by B, HOME (closed, not the list left) and Back, none of them a pick, then Play; in the game Save state into slot 1 and Quit game; the details again say a battery save and slot 1; Last state loads slot 1 before the game's first frame, without asking: the counter's save at exit is the state's (1), not a new start's (2). Then, on a new card, a battery save newer than the state: Play, Save state, Reset (counts 2) 7 s later (`--test-menu-gap 420`), Quit game; the details say it is newer, Last state asks, B goes back, Last state again and Last state: the save at exit is the state's (1). Last, in one run (the card's times hold within one), Save state, Reset, Load state (its save written over the battery save) and Quit game: the details say newer but the one inside the state, and Last state goes at once |
| `save-states` (#103) | the HOME menu opened three times (`--test-menu` with three scripts): Save state into slot 1, Reset, Load state; the counter ROM's save at exit is the state's count (1), not the Reset's (2); the state on the card is RetroArch's format, its picture a 160x144 PNG, and the slot box's screenshot after the save shows it |
| `home-login` (#80) | three runs: login on the on-screen keyboard (a wrong password, then the right one; the token saved, never the password; screenshots); log out (the account file deleted, nothing sent); achievements turned on from off |
| `net-retry` (#92) | the first network bring-up fails (`--test-net-fail 1`) and the fake server drops the first request for the set: the Achievements screen says "Login failed: trying again" pixel for pixel as `test_menu` draws it, and after the pause (`--test-retry-ms`) the network, the login and the set come mid-game, each retry logged once, both unlocks sent |

**Automatic negative controls:** one changed framebuffer pixel; the TV picture compared one block off; a changed popup or list reference; the plain game passed as the menu; and the `battery` third run, `big-set-inline`, `null-read` and the bad script of `bench` above.

## Not covered

- Real button presses on real controllers: the tests inject presses (`--test-consoles`, `--test-list`, `--test-menu`), and the dropout case fakes the link.
- The Wii's own network stack: Dolphin uses the PC's DNS and sockets. The real-Wii mode of the HTTP test covers part of it.
- The CPU data cache (Dolphin does not emulate it by default) and a real Wii's timing.

Changes that touch these are run on a real Wii before they are considered done; if that has not happened, a follow-up issue "Validate <change> on a real Wii" tracks it (see [AGENTS.md](../AGENTS.md)).
