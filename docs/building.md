# Building

## Requirements

- **The Wii build** needs Docker: it runs in the official [devkitPro](https://devkitpro.org) image (`devkitpro/devkitppc:latest`; `LUWII_IMAGE` picks another for every `tools/` script).
- **The Linux build** uses the host's compiler. It also needs GNU make 4.3 or newer, Python 3, rsync, pkg-config, and the SDL2 and zlib development files:

  ```sh
  sudo apt install libsdl2-dev zlib1g-dev     # Debian, Ubuntu, Pop!_OS
  ```

## Commands

```sh
git submodule update --init                 # third-party cores and libraries
tools/build.sh spikes/m0-hello              # -> spikes/m0-hello/m0-hello.dol
tools/build-core.sh gambatte wii            # -> build/lib/wii/libgambatte_libretro.a (+ _common.a)
tools/build-core.sh gambatte linux          # -> build/lib/linux/libgambatte_libretro.a (+ _common.a)
make                                        # -> build/linux/luwii-headless, luwii-sdl2, compile_commands.json
make test                                   # the tests (see testing.md)
make SANITIZE=1 test                        # the same, with ASan and UBSan, core included
tools/build.sh . wii                        # -> build/wii/luwii.dol and build/wii/apps/luwii/ (Homebrew Channel)
tools/build.sh . core-wii                   # only compile src/core for the Wii (portability check)
tools/build.sh . release                    # the SD card zip and the .elf's (see running.md)
tools/symbolize.py REPORT ELF               # a crash report's addresses as functions and lines
make test-dolphin                           # the Wii program in Dolphin (local only)
make check-licenses                         # licenses of everything linked into the .dol (after the Wii build)
make clean                                  # removes build/linux, build/linux-san and build/wii (not the core libraries)
```

- **Cores are built out of tree**, from a copy under `build/cores/`, so the submodules stay clean. Never build inside `cores/`.
- **Each core also yields `lib<core>_libretro_common.a`**, the core's own copy of libretro-common: statically linked cores expect the frontend to provide it.
- **Every name a core's two libraries define gets the core's prefix** (`retro_run` becomes `gambatte_retro_run`; `tools/build-core.sh`, with `objcopy --redefine-syms`), so every core goes into one program (#115). The script stops if a name is left without it.
- **`make` rebuilds a core's libraries** when they are missing or out of date (the flags, `cores/overrides/`, `cores/<core>.mk`, `tools/build-core.sh` or the submodule's commit changed). Wii objects are rebuilt when their flags change (`build/wii/.flags`).
- **Make variables:**
  - `CORES="<names>"` picks the cores to link (default `gambatte fceumm`: every core), each described by `cores/<name>.mk` (see [cores.md](cores.md)); another list builds programs named after it (`CORES=fceumm`: `build/linux/luwii-fceumm-headless`, `build/wii/luwii-fceumm.dol`, `apps/luwii-fceumm`), for testing one core alone. `CORE=` is refused;
  - `LUWII_CFLAGS` adds compiler and linker flags (for sanitizers use `make SANITIZE=1` instead: it builds into `build/linux-san/` and keeps them out of `build/linux/`);
  - `RELEASE=1` makes `make release` require a clean checkout.
- **Warnings:** a change builds without warnings in every target it touches (project policy; CI does not enforce `-Werror` yet).

## Log levels

Both PC programs log to stderr at `info` by default. `--log-level` (or the `LUWII_LOG` environment variable; the option wins) takes a level, `error`, `warn`, `info` or `debug`, and/or `MODULE=LEVEL` rules:

```sh
build/linux/luwii-sdl2 --log-level debug game.gb          # everything
LUWII_LOG=warn,http=debug build/linux/luwii-sdl2 game.gb  # quiet, but all of the HTTP traffic
```

| Where | Modules |
|---|---|
| everywhere | `fe` (frontend), `core` (the emulator core; `--core-debug` = `core=debug`), `cli` (the command line), `http`, `ra` (achievements), `save` (battery saves), `zip` |
| PC | `run` (the headless runner), `sdl` (the window, and SDL's own messages), `inp` (input), `aud` (audio) |
| Wii | `wii` (the program), `gx` (video), `aud`, `pad` (controllers), `net` (the network: coming up, name lookups, connections), `pace` (each missed refresh, with what took the time), `list` (the consoles screen and the game list), `home` (the HOME menu), `crash` (a report an earlier run left) |

- Names are matched in any case; a name with spaces or punctuation other than `_` is refused.
- Passwords and tokens are redacted at every level.
- The last 64 lines are also kept in memory, and go into a crash report (#39).
- On the Wii the same setting goes in `luwii/args.txt` on the SD card (`--log-level debug`).

## Editor setup (VS Code)

The Wii toolchain lives in the Docker image, so editors cannot see the Wii headers by default. Copy it out once (about 460 MB, outside the repository):

```sh
tools/setup-ide.sh          # -> ~/.local/share/luwii/devkitpro (LUWII_DEVKITPRO); run again after pulling a new image
```

Then run `make` once, open the repository in VS Code, install the recommended extensions and select the IntelliSense configuration **LuWii (per file)** in the status bar (or **C/C++: Select a Configuration** in the command palette). The choice is remembered.

`make` writes `compile_commands.json` (git-ignored): the compiler and flags of every C file of ours, so VS Code analyses each file with the right ones:

- the SDL2 files with the SDL2 headers;
- the Wii files with devkitPPC and libogc (from the copy above); the `spikes/` are built by their own devkitPro Makefiles, so their entries are a close approximation;
- the platform-independent code with the host compiler.

`make` rewrites it when the Makefile, a source folder or the devkitPro copy changes; `make compile-commands` rewrites it always (after changing `CC` or `LUWII_CFLAGS`, or installing SDL2). A header is analysed in the context of a source file that includes it.

The **LuWii (per file)** configuration has no fixed compiler on purpose: a `compilerPath` in the active configuration would replace the compiler of every entry. The two other configurations, **Wii (devkitPPC)** and **Linux (host GCC)**, are the old single-platform ones, for when the file is missing. Builds still run in Docker; the local copy is only for the editor.
