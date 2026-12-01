# AGENTS.md

Rules for anyone, human or AI agent, changing this repository.

## Project

A Wii homebrew emulation frontend: our code (MIT) + libretro cores linked statically + `rcheevos`. Target: Wii (Broadway PowerPC, 729 MHz, 24 MB MEM1 + 64 MB MEM2, libogc, no OS). Secondary target: Linux with SDL2, for fast testing.

## Ground rules

- **Small, reviewed changes.** Every change goes through a branch and a pull request reviewed by the maintainer. Branch names: `<type>/<short-english-description>` with type `feat`, `fix`, `chore`, `refactor`, `docs`, `test` or `spike`.
- **English** for code, comments, commit messages and docs in this repository.
- **AI disclosure.** Commits made with an agent carry a `Co-Authored-By` trailer for that agent.
- **Upstream etiquette.** Before proposing a change to any third-party project, read its CONTRIBUTING and AI policy. Do not send AI-assisted code to projects that forbid it (as of 2026: mGBA, libogc2, Dolphin, SDL, QEMU).
- **Third-party code stays third-party.** Cores and libraries come in as git submodules pinned to a commit or tag, or as a single copied file with its license header (`libretro.h`). Patches go to a fork, never as silent edits of vendored code. Record every component in `THIRD_PARTY.md`.
- **Licenses.** Our code is MIT. Never link a non-commercial core (Snes9x, Genesis Plus GX) into a binary with GPL code.
- **No ROMs, BIOS files or game data** in the repository, tests, commit messages or logs. Tests use public homebrew or test ROMs.
- **Secrets.** Never commit or log RetroAchievements passwords or tokens. Redact `password`/`token` fields in any log or HTTP trace.
- **RetroAchievements.** Always identify with this project's own User-Agent (`LuWii/<version> (<platform>) <core>/<version>`), never with another emulator's. Development uses test accounts.

## Code

- C (C99) for our code; C++ only where a core needs it.
- `src/core/` is platform independent: no libogc or SDL headers there. Platform code lives in `src/platform/<name>/`.
- The frame path does not allocate, block on the network or touch files. Network and file I/O run outside the frame or on a worker thread.
- Network code on the Wii: retry the first DNS lookups after the interface comes up, read with `recv` in chunks of 48 KB or less, and retry on `EAGAIN`.
- Log lines use the shared format `[   123 ms] [mod ] L message` (L = I/W/E).

## Build and test

- Wii build: `tools/build.sh <dir>` (Docker image `devkitpro/devkitppc:latest`).
- Cores: `tools/build-core.sh <core> <wii|linux>` builds a static library out of tree into `build/lib/<platform>/`. Never build inside `cores/`: it dirties the submodule.
- Dolphin: `tools/run-dolphin.sh <app.dol> [seconds]`; `LUWII_GDB_PORT=<port>` for gdb (switches Dolphin to the interpreter, because the JIT ignores breakpoints).
- Real Wii: `WII_IP=<ip> tools/send-wii.sh <app.dol>` with the Homebrew Channel open.
- Dolphin does not reproduce the Wii's network stack (it uses the host's DNS and sockets) and does not emulate the CPU data cache by default. Network, cache and performance changes must be checked on real hardware before they are called done.
- A change builds without warnings in every target it touches.
