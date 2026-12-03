# AGENTS.md

Rules for anyone, human or AI agent, changing this repository.

## Project

A Wii homebrew emulation frontend: our code (MIT) + libretro cores linked statically + `rcheevos`. Target: Wii (Broadway PowerPC, 729 MHz, 24 MB MEM1 + 64 MB MEM2, libogc, no OS). Secondary target: Linux with SDL2, for fast testing.

## Ground rules

- **Small changes through pull requests.** Every change goes through a branch and a pull request; the maintainer merges. Branch names: `<type>/<short-english-description>` with type `feat`, `fix`, `chore`, `refactor`, `docs`, `test` or `spike`.
- **Review process.** The maintainer reviews scope, decisions and behavior, not C/C++ line by line, so the pull request must make those checkable:
  - follow `.github/pull_request_template.md`; the first section is a plain-language summary for the maintainer, without jargon;
  - list any decision that belongs to the maintainer (scope, licenses, privacy, anything made public);
  - give a command to see the change working and what should be observed;
  - run an **independent review** of the diff before opening the pull request: a separate agent session without the author's context (a fresh subagent, or `/code-review` run in a fresh session). Name the reviewer and report each finding and what was done with it;
  - merge only after CI passes (enforced: `main` is protected and requires the `wii`, `linux` and `sanitizers` checks; no direct pushes);
  - never claim something was tested if it was not; say what is untested, including whether it ran on a real Wii.
- **English** for code, comments, commit messages, docs and pull requests in this repository.
- **AI disclosure.** Commits made with an agent carry a `Co-Authored-By` trailer for that agent.
- **Upstream etiquette.** Before proposing a change to any third-party project, read its CONTRIBUTING and AI policy. Do not send AI-assisted code to projects that forbid it (as of 2026: mGBA, libogc2, Dolphin, SDL, QEMU).
- **Third-party code stays third-party.** Cores and libraries come in as git submodules pinned to a commit or tag, or as a single copied file with its license header (`libretro.h`). Patches go to a fork, never as silent edits of vendored code. Record every component in `THIRD_PARTY.md`.
- **Licenses.** Our code is MIT. Never link a non-commercial core (Snes9x, Genesis Plus GX) into a binary with GPL code.
- **No commercial ROMs, BIOS files or game data** in the repository, tests, commit messages or logs. The only ROMs in the repository are redistributable test ROMs listed in `tests/roms/README.md`, each with its license, source release and SHA-256. Personal ROMs go in the git-ignored `roms/` folder.
- **Secrets.** Never commit or log RetroAchievements passwords or tokens. Redact `password`/`token` fields in any log or HTTP trace.
- **RetroAchievements.** Always identify with this project's own User-Agent (`LuWii/<version> (<platform>) <core>/<version>`), never with another emulator's. Development uses test accounts.

## Code

- C (C99) for our code; C++ only where a core needs it.
- `src/core/` is platform independent: no libogc or SDL headers there. Platform code lives in `src/platform/<name>/`.
- The frame path does not allocate, block on the network or touch files. Network and file I/O run outside the frame or on a worker thread.
- Network code on the Wii: retry the first DNS lookups after the interface comes up, read with `recv` in chunks of 48 KB or less, and retry on `EAGAIN`.
- HTTP: `src/core/http.h` (URL, request text, response parser, redaction), `http_client.h` (one blocking request over `struct lw_net_ops`, the platform's sockets; it applies the 48 KB and `EAGAIN` rules for every platform) and `http_queue.h` (requests submitted from the main thread, run by a worker thread, answered by callbacks from `lw_http_queue_poll` on the main thread, between frames; a refused submit gets no callback; stop the worker before destroying what the callbacks use; the platform supplies the thread, a mutex/condition pair and the sockets, whose `connect` must honour the stop callback). Linux: `src/platform/common/http_posix.c` (IPv4, like the Wii). Plain HTTP only (no TLS). Never log a response body; request bodies and URLs are logged only through `lw_http_redact`.
- On-screen notes: `src/core/osd.h` (shared with the Wii) queues and draws the popup into an ARGB8888 buffer that the platform puts over the picture, never into the core's frame. Its look follows the visual prototype (#16): change it only with the maintainer's decision. Reference images in `tests/osd/` are checked by eye when regenerated (`test_osd tests/osd OUT --update`).
- Achievements: `src/core/cheevos.h` wraps rcheevos' `rc_client` (pinned submodule `third_party/rcheevos`, MIT); requests go through the HTTP queue; hardcore stays off until RetroAchievements approves the client. The memory map is built on rc_client's first read (it knows the system by then). PC glue (account file with the token, never the password; the `--ra-login` prompt) is `src/platform/common/ra_account.c`. Tests use `tests/cheevos_live.py`, a local fake server with made-up achievements: never real achievement logic.
- Log lines use the shared format `[   123 ms] [mod ] L message` (L = E/W/I/D; `LW_LOGD` does not even evaluate its format arguments when debug is off). Levels come from `lw_log_set_levels` (`--log-level`/`LUWII_LOG` on the PC); the default is `info`. Use `debug` for detail that helps diagnose but would flood a normal log (per-request, per-call). Logging from a second thread needs `lw_log_set_lock` first (`http_posix` installs one); shared code that may run on a worker logs only if `lw_log_has_lock()`. The last 64 lines stay in memory: `lw_log_recent_copy` (locked) for normal readers, `lw_log_recent` for a crash handler only, which must not log.

## Build and test

- Wii build: `tools/build.sh <dir>` (Docker image `devkitpro/devkitppc:latest`).
- Editor: `tools/setup-ide.sh` copies devkitPPC out of the image for VS Code IntelliSense (`.vscode/c_cpp_properties.json`, profiles Wii and Linux). Include paths are explicit, never recursive (a recursive path can pick up a vendored `compat/msvc/stdint.h` and shadow system headers); the Gambatte defines mirror its `Makefile.libretro` (including the odd `__wiiu__`/`__wut__` it sets for `platform=wii`). Per-file flags come from `compile_commands.json`, written by `make` via `tools/compile-commands.py` (a dry run of the Makefile for Linux files; the `core-wii` flags plus libogc for `src/platform/wii`; an approximation for `spikes/*/source`) and used by the first configuration, **LuWii (per file)**. That configuration must have no `compilerPath`: cpptools would use it instead of each entry's compiler. The Wii and Linux profiles are the old single-platform ones. When adding a Wii-only source folder outside those patterns, add it to the script. When adding include directories, keep both profiles in sync. The C/C++ standard comes from querying each compiler. Never build with the local copy; builds go through Docker.
- Cores: `tools/build-core.sh <core> <wii|linux>` (`linux-san` through `make SANITIZE=1`) builds a static library out of tree into `build/lib/<platform>/`, plus `lib<core>_libretro_common.a` from the core's own libretro-common (static cores leave it out). Never build inside `cores/`: it dirties the submodule.
- Frontend: `make` builds the Linux headless runner and the SDL2 program (needs `libsdl2-dev`), `make test` runs the unit tests (`tests/unit/`) and the picture tests (`tests/acid2.py`, Python standard library only; the SDL2 part uses SDL's dummy drivers), `tools/build.sh . core-wii` compiles `src/core` for the Wii. `make SANITIZE=1 test` runs the tests with ASan and UBSan, the core included (`build/linux-san/`, core built by `tools/build-core.sh <core> linux-san`); CI runs it as the `sanitizers` job; it only covers code the tests reach. Keep it clean: fix the cause, never silence a report about our code or a core (`tests/lsan.supp` is only for leaks inside system libraries). Code shared by both PC programs (command line, ROM loading) lives in `src/platform/common/`. `src/core` talks to the core only through `third_party/libretro/libretro.h` and to the platform only through `struct lw_platform` (`src/core/frontend.h`).
- Tests compare against ground truth (upstream reference images) where it exists, and every comparison has a negative control that must fail.
- Dolphin: `tools/run-dolphin.sh <app.dol> [seconds]`; `LUWII_GDB_PORT=<port>` for gdb (switches Dolphin to the interpreter, because the JIT ignores breakpoints).
- Real Wii: `WII_IP=<ip> tools/send-wii.sh <app.dol>` with the Homebrew Channel open.
- Dolphin does not reproduce the Wii's network stack (it uses the host's DNS and sockets) and does not emulate the CPU data cache by default. Changes that touch networking, the CPU cache, performance or other hardware-specific behavior may be merged after Dolphin runs, but are not done until they have run on a real Wii: if that has not happened, open a follow-up issue "Validate <change> on a real Wii" (Needs Wii = Yes) and link it from the pull request.
- A change builds without warnings in every target it touches (project policy; CI does not enforce `-Werror` yet).
