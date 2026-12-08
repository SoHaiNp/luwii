# Architecture

## Goals

- Play retro systems on a softmodded Wii with achievements, playlists and cover art, in one place.
- Keep it light: the Wii has a 729 MHz PowerPC CPU and 88 MB of RAM (24 MB MEM1 + 64 MB MEM2), and no operating system.
- Talk to RetroAchievements correctly from the Wii: plain HTTP, reliable DNS, chunked `recv`, and our own User-Agent.

## Shape

```
frontend (ours, MIT)  ──  libretro API (libretro.h)  ──  core (e.g. Gambatte)
        │
        └── rcheevos (rc_client): login, game hash, per-frame checks, unlocks
```

- **One `.dol` per core.** Each binary is our frontend plus one core, linked statically, and carries that core's license (`CORE=` in the Makefile). Today there is one in the release: `luwii-gambatte.dol`, with its own game list and HOME menu; `luwii-fceumm.dol` (NES, #15) is built and tested the same way, for testing until the launcher.
- **One frontend, two platforms.** The same frontend code builds for the Wii (libogc) and for Linux (SDL2), so most logic can be tested on a PC.
- **Planned:** a launcher `.dol` (coverflow, playlists) that starts the per-core binaries.

## Source layout

| Folder | |
|---|---|
| `src/core/` | platform-independent code: the libretro frontend, the HTTP client and queue, achievements (`cheevos`), battery saves, save states and their file format (`savestate`, `state_file`, `png`), zip, on-screen notes, the game list, menu and keyboard logic, pacing, logging, the benchmark's statistics and report. No libogc or SDL headers. |
| `src/platform/wii/` | the Wii backend (libogc): video (GX), audio (AESND), input, network, the game list and HOME menu screens, the save writer thread, the log on the card |
| `src/platform/sdl2/` | the PC window program |
| `src/platform/headless/` | the headless runner, for tests |
| `src/platform/common/` | the command line (also built into the Wii program); for the PC programs, POSIX sockets, the account file and the `--ra-login` prompt |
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
