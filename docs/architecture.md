# Architecture

## Goals

- Play retro systems on a softmodded Wii with achievements, playlists and cover art, in one place.
- Keep it light: the Wii has a 729 MHz PowerPC CPU and 88 MB of RAM (24 MB MEM1 + 64 MB MEM2), and no operating system.
- Talk to RetroAchievements correctly from the Wii: plain HTTP, reliable DNS, chunked `recv`, and our own User-Agent.

## Shape

```
frontend (ours, MIT)  ──  libretro API (libretro.h)  ──  cores (Gambatte, FCEUmm),
        │                   through core/cores.h's table     names prefixed per core
        │
        └── rcheevos (rc_client): login, game hash, per-frame checks, unlocks
```

- **One `.dol` with every core (#115).** `luwii.dol` is our frontend plus the cores of `CORES` in the Makefile (Gambatte for the Game Boy, FCEUmm for the NES), linked statically, and carries every core's license. `tools/build-core.sh` prefixes each core's names with the core's (`gambatte_retro_run`), so two cores never meet, and `src/core/frontend.c` calls them through a table the Makefile generates (`src/core/cores.h`). Every core is initialized at the start and stays so; each game goes to the core that takes its extension, with its own saves folder (`luwii/saves/<console>/<core>`). Switching between a GB and a NES game is a game ending and another loading, within one program: the Wii Remote, the network and the RetroAchievements login stay as they are.
- **Cores that cannot share it.** All the cores of one program must be under licenses that may be combined: the program is GPL-2.0-only (Gambatte), so GPL-2.0-or-later and permissive cores join it; a GPL-3.0-only or non-commercial core cannot. Such a core would be a second program, started by this one: not built yet (M8).
- **One frontend, two platforms.** The same frontend code builds for the Wii (libogc) and for Linux (SDL2), so most logic can be tested on a PC.
- **Crash reports (#39).** A fault leaves a report: on the Wii our handler replaces libogc's red screen, copies the registers in the exception and returns from it into code that runs with interrupts on, to write `luwii/crash/<n>.txt` and draw its screen with the CPU (the GPU may be what failed); on the PC a signal handler writes it to stderr. `tools/symbolize.py` turns it into functions and lines with the build's `.elf`.

## Source layout

| Folder | |
|---|---|
| `src/core/` | platform-independent code: the libretro frontend, the HTTP client and queue, achievements (`cheevos`), battery saves, save states and their file format (`savestate`, `state_file`, `png`), zip, on-screen notes, the consoles screen, the game list, menu and keyboard logic, pacing, logging, the benchmark's statistics and report, the crash report and its screen. No libogc or SDL headers. |
| `src/platform/wii/` | the Wii backend (libogc): video (GX), audio (AESND), input, network, the consoles, game list and HOME menu screens, the save writer thread, the log on the card, the crash handler |
| `src/platform/sdl2/` | the PC window program |
| `src/platform/headless/` | the headless runner, for tests |
| `src/platform/common/` | the command line (also built into the Wii program); for the PC programs, POSIX sockets, the account file, the `--ra-login` prompt and the crash handler |
| `cores/` | libretro cores as git submodules, each with its `cores/<name>.mk` (what the build needs to know: [cores.md](cores.md)), plus `cores/overrides/` (our replacements for core files) |
| `third_party/` | other submodules (`rcheevos`) and single copied files (`libretro/libretro.h`) |
| `tests/` | see [testing.md](testing.md) |
| `tools/` | build, run and release scripts |
| `dist/wii/` | the Homebrew Channel files (`meta.xml`, `icon.png`) and the license texts |
| `spikes/` | small throwaway programs from the early milestones |

The code rules (what may allocate, the network rules on the Wii, the HTTP queue, logging) are in [AGENTS.md](../AGENTS.md).

## Milestones so far

| Milestone | Deliverable | |
|---|---|---|
| M0 | Diagnostic `hello` running in Dolphin and on a real Wii; build, log and debug tooling | done |
| M1 | Minimal libretro frontend on Linux running Gambatte | done |
| M2 | `rcheevos` on Linux: login, game identification, one casual unlock | done |
| M3 | Wii backend (video, audio, input, SD, network) running in Dolphin | done |
| M4 | Pilot complete on real hardware: one game, login and one unlock | done |
| M5 | **v0.1.0**, the first release: a game list, the HOME menu, login on the Wii, games in `.zip`, the SD card zip | released 2026-12-06 |

What comes next is tracked in the [issues and milestones](https://github.com/SoHaiNp/luwii/milestones).
