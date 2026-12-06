# Third-party components

Components used or planned, with their licenses. A component is listed under **In use** once it is part of a build; the full license text ships with each binary release.

## In use

| Component | Used for | License | Source |
|---|---|---|---|
| libogc | Wii hardware library (video, GameCube controllers, SD, network); its AESND audio mixer (`libaesnd`) | zlib, with BSD-licensed RTEMS portions | https://github.com/devkitPro/libogc |
| libogc's BSD-3-Clause files | `video.c`, `wiisd.c`, `gcsd.c`, linked into the Wii program | BSD-3-Clause (their own notices) | https://github.com/devkitPro/libogc/tree/v3.2.1 |
| wiiuse (libogc's copy, `libwiiuse`) | Wii Remote and Classic Controller (`WPAD`) | mixed: `wpad.c` zlib; several files (`classic.c`, `dynamics.c`, `wiiboard.c`, `guitar_hero_3.c`) **GPL-3.0-or-later**; others carry no notice. For libogc, the GPL-3.0 comes with a linking exception (`wiiuse/license_libogc.txt`, section 18, added in 2008 by the wiiuse author). See "Combining licenses" | https://github.com/devkitPro/libogc/tree/v3.2.1/wiiuse |
| lwBT (libogc's copy, `libbte`) | Bluetooth stack under the Wii Remote | BSD-3-Clause | https://github.com/devkitPro/libogc/tree/master/lwbt |
| libfat for the Wii (= libdvm 2.1.0, with FatFs as modified by devkitPro) | FAT filesystem on SD/USB | libdvm: ZPL-2.1 (GPL-compatible per the FSF); FatFs: BSD-style (ChaN) | https://github.com/devkitPro/libdvm/tree/v2.1.0, https://github.com/devkitPro/fatfs-mod |
| devkitPPC / newlib | toolchain and C library | GPL (toolchain, does not apply to output); newlib: BSD-style | https://devkitpro.org |
| Gambatte (libretro) | Game Boy / Game Boy Color core, `cores/gambatte` submodule | GPL-2.0-only; its `libretro/blipper.c` is MIT. Its `libretro/cc_resampler.c` and `.h` are **GPL-3.0** and are **not built**: `tools/build-core.sh` replaces both with ours (`cores/overrides/gambatte/`, MIT), so no binary mixes them with the GPL-2.0-only core | https://github.com/libretro/gambatte-libretro |
| libretro-common (Gambatte's copy) | file, path and string helpers the core calls; built from `cores/gambatte/libgambatte/libretro-common` into `libgambatte_libretro_common.a` | MIT (per-file headers) | https://github.com/libretro/libretro-common |
| SDL2 | Linux window, audio and input (`luwii-sdl2-*`); the system library, linked dynamically; not part of any Wii binary | zlib | https://github.com/libsdl-org/SDL |
| libretro.h | frontend/core API, `third_party/libretro/libretro.h`, copied unmodified from libretro-common commit `ae22deb` (2026-11-21) | MIT (this header only) | https://github.com/libretro/libretro-common/blob/ae22debd425c33fe355ac2e51d9a140d7e8b3fa6/include/libretro.h |
| dmg-acid2 v1.0 | Test ROM and reference image, `tests/roms/dmg-acid2/` (not linked into any binary) | MIT | https://github.com/mattcurrie/dmg-acid2 |
| cgb-acid2 v1.1 | Test ROM and reference image, `tests/roms/cgb-acid2/` (not linked into any binary) | MIT | https://github.com/mattcurrie/cgb-acid2 |
| rcheevos v12.5.0 | RetroAchievements client logic (`rc_client`, hashing, the libretro memory helpers), `third_party/rcheevos` submodule; built without the disc, encrypted-ROM and zip hashers; linked into the Wii program since #57 (its `src/rhash/md5.c` carries L. Peter Deutsch's zlib-style notice, shipped as `rcheevos-md5-zlib.txt`) | MIT | https://github.com/RetroAchievements/rcheevos |
| zlib 1.3.1 | inflate and CRC-32 for games in `.zip` files (#81: `src/core/zip.c`, our own zip reader on top of it). Wii: devkitPro's `ppc-zlib` portlib (in the `devkitpro/devkitppc` image), linked statically into the `.dol`, its notice shipped as `zlib.txt` (copied from the image's `portlibs/ppc/licenses/ppc-zlib/LICENSE`) and its version in `SOURCE.txt`; Linux: the system's (`zlib1g-dev`), linked dynamically | zlib | https://zlib.net |
| Spleen 8x16 2.3.0 | the on-screen font (`src/core/font_8x16.c`, converted from `spleen-8x16.bdf` by `tools/bdf2c.py`: Basic Latin and Latin-1 only); in the Wii program since #57, its notice shipped as `spleen-BSD-2-Clause.txt` | BSD-2-Clause (copyright notice and license reproduced in the generated file and below) | https://github.com/fcambus/spleen |

## Combining licenses

- MIT and zlib components can be linked with any core.
- Each core is linked into its own `.dol`, which is then covered by that core's license.
- Cores with non-commercial licenses (for example Snes9x and Genesis Plus GX) are incompatible with the GPL and are never linked into the same binary as GPL code.
- **The Wii `.dol` with Gambatte (decided in #50, 2026-12-03).** It links Gambatte (GPL-2.0-only) and libogc's wiiuse, whose files say GPL-3.0-or-later. GPL-2.0-only and GPL-3.0 code cannot be combined in one binary that is shared with others, unless an exception allows it. libogc's copy of wiiuse has one: `wiiuse/license_libogc.txt` (GPL-3.0 with a section "18. Exceptions", headed "valid ONLY for libogc"; added in 2008, "submitted by para", the wiiuse author's nickname) lets the library be linked with independent modules and the executable distributed "under terms of your choice", provided each module's own license is met. **The maintainer accepted that reading: the `.dol` is distributed under the GPL-2.0, as Gambatte requires.** Conditions we keep:
  - wiiuse is used unmodified, as libogc ships it;
  - every copy of the `.dol` goes with its licenses (`dist/wii/licenses/`, copied by `make wii` into `apps/luwii/licenses/`, with `SOURCE.txt` naming the commit, submodules and toolchain) and with the exact source, submodules included (`apps/luwii/luwii-source.tar.gz`, which builds without git); CI uploads the folder as the `luwii-wii` artifact;
  - Gambatte's GPL-3.0 `cc_resampler.c` is replaced at build time (above);
  - a future core under another license needs this checked again;
  - `make check-licenses` (CI, #54) checks every file linked into the `.dol` against `dist/wii/licenses/gambatte.allow` (the classes compatible with the GPL-2.0-only) and that every system library has its text in `licenses/`.
- **zlib in the Wii `.dol` (#81).** zlib's license is permissive and GPL-compatible: the `.dol` stays under the GPL-2.0, and its notice travels in `licenses/zlib.txt`. It asks for no source; devkitPro's build of it is used unmodified.
- **rcheevos and Spleen in the Wii `.dol` (#57).** rcheevos (MIT, with its `md5.c` under a zlib-style notice) and the Spleen font (BSD-2-Clause) are permissive and GPL-2.0-compatible: the `.dol` stays under the GPL-2.0, and their notices travel in `licenses/` (`rcheevos-MIT.txt`, copied from the submodule at build time, `rcheevos-md5-zlib.txt`, `spleen-BSD-2-Clause.txt`).

## Spleen license

```
Copyright (c) 2018-2026, Frederic Cambus
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS
BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```
