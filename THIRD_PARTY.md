# Third-party components

Components used or planned, with their licenses. A component is listed under **In use** once it is part of a build; the full license text ships with each binary release.

## In use

| Component | Used for | License | Source |
|---|---|---|---|
| libogc | Wii hardware library (video, input, SD, network) | zlib, with BSD-licensed RTEMS portions | https://github.com/devkitPro/libogc |
| libfat | FAT filesystem on SD/USB | BSD-3-Clause | https://github.com/devkitPro/libfat |
| devkitPPC / newlib | toolchain and C library | GPL (toolchain, does not apply to output); newlib: BSD-style | https://devkitpro.org |
| Gambatte (libretro) | Game Boy / Game Boy Color core, `cores/gambatte` submodule | GPL-2.0-only | https://github.com/libretro/gambatte-libretro |
| libretro-common (Gambatte's copy) | file, path and string helpers the core calls; built from `cores/gambatte/libgambatte/libretro-common` into `libgambatte_libretro_common.a` | MIT (per-file headers) | https://github.com/libretro/libretro-common |
| SDL2 | Linux window, audio and input (`luwii-sdl2-*`); the system library, linked dynamically; not part of any Wii binary | zlib | https://github.com/libsdl-org/SDL |
| libretro.h | frontend/core API, `third_party/libretro/libretro.h`, copied unmodified from libretro-common commit `ae22deb` (2026-11-21) | MIT (this header only) | https://github.com/libretro/libretro-common/blob/ae22debd425c33fe355ac2e51d9a140d7e8b3fa6/include/libretro.h |
| dmg-acid2 v1.0 | Test ROM and reference image, `tests/roms/dmg-acid2/` (not linked into any binary) | MIT | https://github.com/mattcurrie/dmg-acid2 |
| cgb-acid2 v1.1 | Test ROM and reference image, `tests/roms/cgb-acid2/` (not linked into any binary) | MIT | https://github.com/mattcurrie/cgb-acid2 |
| rcheevos v12.5.0 | RetroAchievements client logic (`rc_client`, hashing, the libretro memory helpers), `third_party/rcheevos` submodule; built without the disc, encrypted-ROM and zip hashers | MIT | https://github.com/RetroAchievements/rcheevos |

## Combining licenses

- MIT and zlib components can be linked with any core.
- Each core is linked into its own `.dol`, which is then covered by that core's license.
- Cores with non-commercial licenses (for example Snes9x and Genesis Plus GX) are incompatible with the GPL and are never linked into the same binary as GPL code.
