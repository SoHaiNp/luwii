# Changelog

Every release of LuWii, newest first. Version numbers follow [Semantic Versioning](https://semver.org); while the version is 0.x, any release may change how things work. The format follows [Keep a Changelog](https://keepachangelog.com).

## [Unreleased]

### For players

- A `.zip` with no game inside now says "There is no game for this emulator in the zip file." (it named the Game Boy; #101).

### For developers

- A libretro core that follows the conventions in `docs/cores.md` builds with `make CORE=<name>`: what the build needs to know about it is in `cores/<name>.mk`, and `docs/cores.md` is the checklist for a new one (#101). Which files are games, and the "No game found" message, follow the core's extensions.
- A benchmark bench (#18, `docs/benchmark.md`): `--bench N` times N frames of a game on the Wii without waiting for the TV (the core, the picture, the sound, the whole pass: average, median, p99, worst) and writes a report to `luwii/bench/`; `--bench-keys` presses buttons at fixed frames; `tools/bench-wii.sh` runs several games and builds over the network and `tools/bench-table.py` puts the reports in one table.
- `tools/send-wii.sh` passes its arguments to the program: the Homebrew Channel took the first one for the program's path (found with `--bench`, #18).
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

[0.1.0]: https://github.com/SoHaiNp/luwii/releases/tag/v0.1.0
