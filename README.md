# LuWii

A homebrew emulation hub for the Nintendo Wii with [RetroAchievements](https://retroachievements.org) support, built **without RetroArch**: our own frontend, libretro cores linked statically, and [`rcheevos`](https://github.com/RetroAchievements/rcheevos) for achievements.

> **Status: pre-alpha.** Nothing here is playable yet. The first milestone (M0) is a diagnostic program that validates the build, logging and debugging loop in Dolphin and on real hardware.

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

## Building

Requirements: Docker. Everything builds in the official [devkitPro](https://devkitpro.org) image.

```sh
git submodule update --init                 # third-party cores and libraries
tools/build.sh spikes/m0-hello              # -> spikes/m0-hello/m0-hello.dol
tools/build-core.sh gambatte wii            # -> build/lib/wii/libgambatte_libretro.a
tools/build-core.sh gambatte linux          # -> build/lib/linux/libgambatte_libretro.a
```

Cores are built out of tree, from a copy under `build/cores/`, so the submodules stay clean. The Linux build uses the host compiler; `LUWII_CFLAGS` adds flags such as sanitizers.

`LUWII_IMAGE` selects another image (default: `devkitpro/devkitppc:latest`).

## Editor setup (VS Code)

The Wii toolchain lives in the Docker image, so editors cannot see the Wii headers by default. Copy it out once (about 460 MB, outside the repository):

```sh
tools/setup-ide.sh          # -> ~/.local/share/luwii/devkitpro; run again after pulling a new image
```

Open the repository in VS Code and install the recommended extensions. `.vscode/c_cpp_properties.json` has two IntelliSense profiles, **Wii (devkitPPC)** and **Linux (host GCC)**; switch between them in the status bar (or **C/C++: Select a Configuration** in the command palette). VS Code may start with the Linux profile: if the `#include` lines of Wii code are underlined in red, select **Wii (devkitPPC)**; the choice is remembered. Builds still run in Docker; the local copy is only for the editor.

## Running

**In Dolphin** (Flatpak `org.DolphinEmu.dolphin-emu`):

```sh
tools/run-dolphin.sh spikes/m0-hello/m0-hello.dol 40
LUWII_GDB_PORT=2345 tools/run-dolphin.sh spikes/m0-hello/m0-hello.dol 120   # wait for gdb
```

The script uses its own Dolphin profile, a virtual SD card backed by a folder, and prints the program's log (OSREPORT). Dolphin uses the host's network stack, so network bugs specific to the Wii do not reproduce there.

**On a Wii** with the Homebrew Channel open:

```sh
WII_IP=<wii-ip> tools/send-wii.sh spikes/m0-hello/m0-hello.dol
```

## RetroAchievements

This is an **unofficial, unapproved** client. Until RetroAchievements approves it, the server treats it as an unknown client: login and **casual (softcore)** unlocks only, no hardcore. The client identifies itself with its own User-Agent and never with another emulator's. Development uses test accounts.

## Use of AI

This project is developed with heavy assistance from AI coding agents (Claude Code). How changes are checked:

- **CI** builds the Wii and Linux targets on every pull request, and `main` is protected: a pull request cannot be merged until CI passes. Automated tests and sanitizer builds are planned (#6, #8) and do not exist yet.
- **Independent AI review (project rule):** before a pull request is opened, a separate agent session, without the author's context, reviews the diff. Its findings and how each was handled are listed in the pull request. The reviewer is also an AI and may share the author's blind spots.
- **Real runs:** changes that touch networking, the CPU cache, performance or other hardware-specific behavior are run in Dolphin, and are not considered done until they have also run on a real Wii. Each pull request says whether that happened; if not, a follow-up issue tracks the hardware test.
- **The maintainer** reviews the scope, the decisions and the observed behavior described in each pull request, and merges every pull request. The maintainer is not a C/C++ expert, so line-by-line code review relies on the checks above.

We do **not** send AI-assisted code to upstream projects whose contribution policies forbid it. See [AGENTS.md](AGENTS.md).

## No ROMs

This repository contains no game ROMs, BIOS files or copyrighted game data, and never will. Tests use public homebrew or test ROMs only.

## License

Our code is released under the [MIT License](LICENSE). Third-party components keep their own licenses; see [THIRD_PARTY.md](THIRD_PARTY.md). A distributed `.dol` is covered by the license of the core linked into it (for example, GPL-2.0 for Gambatte).
