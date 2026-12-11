<p align="center"><img src="docs/images/luwii-banner.png" alt="LuWii, retro hub" width="512"></p>

# LuWii

A homebrew emulation hub for the Nintendo Wii with [RetroAchievements](https://retroachievements.org) support, built **without RetroArch**: our own frontend, libretro cores linked statically, and [`rcheevos`](https://github.com/RetroAchievements/rcheevos) for achievements.

> **Status: 0.2.0.** Game Boy, Game Boy Color and NES games play on a real Wii (tested on a CRT over AV, with a Wii Remote and a Classic Controller), with battery saves, save states, the Game Boy cartridge clock and RetroAchievements (casual only). The same frontend also runs on Linux (SDL2) and in Dolphin, where the tests run. See [CHANGELOG.md](CHANGELOG.md) for what is in each release.

## Install on a Wii

You need a Wii with the [Homebrew Channel](https://wiibrew.org/wiki/Homebrew_Channel), an SD card (or a USB drive) and your own Game Boy or NES games. LuWii comes with no games.

1. Download `luwii-<version>-wii.zip` from the [latest release](https://github.com/SoHaiNp/luwii/releases/latest).
2. Unpack it on your computer. Inside are two folders:
   - `apps/`, with `luwii/` in it: the program, for the Homebrew Channel;
   - `luwii/`, with an empty `roms/` in it: for your games.
3. Copy both folders to the **root** of the SD card, next to the card's own `apps/` if it has one.
   - **Merge, never replace.** If the card already has `apps/`, the copy must add `luwii/` to it. Windows merges folders by itself. On a Mac, Finder's **Replace** deletes the card's `apps/` with every other app in it: hold **Option** while dragging and choose **Merge**.
   - **The folders must be at the root.** Windows' "Extract All" puts them in a `luwii-<version>-wii` folder: copy what is inside it, not the folder. The Homebrew Channel only looks in `apps/` at the root.
4. Put your games in `luwii/roms/`: `.gb`, `.gbc`, `.dmg`, `.nes`, `.unf` or `.unif` files, or a `.zip` with one inside. Famicom Disk System games (`.fds`) also need the BIOS, `disksys.rom`, in `luwii/system/`, and a Classic or GameCube controller to turn the disk over (not tried yet).
5. Put the card in the Wii, open the Homebrew Channel and start **LuWii**.

**To update,** copy only `apps/luwii/` from the new zip over the card's `apps/luwii/`. **Never copy the zip's `luwii/` folder onto the card again:** with Replace, it would delete your games, saves and login. From 0.1.0, back up `luwii/saves/` first: each Game Boy save moves to `luwii/saves/gb/gambatte/` by itself, the first time its game starts.

The [Wiki](https://github.com/SoHaiNp/luwii/wiki/Installing) has the full guide, with the controls and the RetroAchievements login.

**Found a problem?** Open an [issue](https://github.com/SoHaiNp/luwii/issues) with what you did and `luwii/luwii.log` from right after it happened. See [Problems and logs](https://github.com/SoHaiNp/luwii/wiki/Problems-and-logs) for what the log holds.

## Documentation

**Playing** — the [Wiki](https://github.com/SoHaiNp/luwii/wiki), for the latest release:

- [Installing and updating](https://github.com/SoHaiNp/luwii/wiki/Installing)
- [Controls](https://github.com/SoHaiNp/luwii/wiki/Controls): the consoles and the game list, the HOME menu and save states, the health overlay
- [RetroAchievements](https://github.com/SoHaiNp/luwii/wiki/RetroAchievements): logging in on the Wii, and what to know first
- [Files on the card](https://github.com/SoHaiNp/luwii/wiki/Files-on-the-card)
- [Problems and logs](https://github.com/SoHaiNp/luwii/wiki/Problems-and-logs): how to report one

**Developing** — [`docs/`](docs/), kept in step with the code:

- [Building](docs/building.md): requirements, commands, log levels, editor setup
- [Running](docs/running.md): on Linux, in Dolphin, on a Wii; battery saves; RetroAchievements on the PC; releases
- [Testing](docs/testing.md): what each test checks, and what is not covered
- [Architecture](docs/architecture.md): goals, shape, source layout, milestones
- [Adding a core](docs/cores.md): what a core needs, and the checklist
- [Benchmark](docs/benchmark.md): what a core costs per frame on a real Wii, and how to compare cores
- [Covers](docs/covers.md): box art on the card, its file format, and `tools/covers.py`
- [AGENTS.md](AGENTS.md): the rules for every change, by a person or an AI agent

## Use of AI

This project is developed with heavy assistance from AI coding agents (Claude Code). How changes are checked:

- **CI** builds the Wii and Linux targets on every pull request, and `main` is protected: a pull request cannot be merged until the required checks pass: `wii`, `linux` and `sanitizers`. CI also runs the tests (`make test`) on Linux, and runs them again with AddressSanitizer and UndefinedBehaviorSanitizer (the `sanitizers` job, `make SANITIZE=1 test`; see [Testing](docs/testing.md)).
- **Independent AI review (project rule):** before a pull request is opened, a separate agent session, without the author's context, reviews the diff. Its findings and how each was handled are listed in the pull request. The reviewer is also an AI and may share the author's blind spots.
- **Real runs:** changes that touch networking, the CPU cache, performance or other hardware-specific behavior are run in Dolphin, and are not considered done until they have also run on a real Wii. Each pull request says whether that happened; if not, a follow-up issue tracks the hardware test.
- **The maintainer** reviews the scope, the decisions and the observed behavior described in each pull request, and merges every pull request. The maintainer is not a C/C++ expert, so line-by-line code review relies on the checks above.

We do **not** send AI-assisted code to upstream projects whose contribution policies forbid it. See [AGENTS.md](AGENTS.md).

## No ROMs

This repository contains no game ROMs, BIOS files or copyrighted game data, and never will. Tests use public homebrew or test ROMs only.

## License

Our code is released under the [MIT License](LICENSE). Third-party components keep their own licenses; see [THIRD_PARTY.md](THIRD_PARTY.md). A distributed `.dol` is covered by the licenses of the cores linked into it (GPL-2.0 for Gambatte and for FCEUmm).
