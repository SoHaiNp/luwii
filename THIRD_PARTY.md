# Third-party components

Components used or planned, with their licenses. A component is listed under **In use** once it is part of a build; the full license text ships with each binary release.

## In use

| Component | Used for | License | Source |
|---|---|---|---|
| libogc | Wii hardware library (video, input, SD, network) | zlib, with BSD-licensed RTEMS portions | https://github.com/devkitPro/libogc |
| libfat | FAT filesystem on SD/USB | BSD-3-Clause | https://github.com/devkitPro/libfat |
| devkitPPC / newlib | toolchain and C library | GPL (toolchain, does not apply to output); newlib: BSD-style | https://devkitpro.org |
| Gambatte (libretro) | Game Boy / Game Boy Color core, `cores/gambatte` submodule | GPL-2.0-only | https://github.com/libretro/gambatte-libretro |
| dmg-acid2 v1.0 | Test ROM and reference image, `tests/roms/dmg-acid2/` (not linked into any binary) | MIT | https://github.com/mattcurrie/dmg-acid2 |
| cgb-acid2 v1.1 | Test ROM and reference image, `tests/roms/cgb-acid2/` (not linked into any binary) | MIT | https://github.com/mattcurrie/cgb-acid2 |

## Planned

| Component | Used for | License | Source |
|---|---|---|---|
| rcheevos | RetroAchievements client logic | MIT | https://github.com/RetroAchievements/rcheevos |
| libretro.h | frontend/core API | MIT (this header only) | https://github.com/libretro/RetroArch/blob/master/libretro-common/include/libretro.h |
| SDL2 | Linux backend for testing | zlib | https://github.com/libsdl-org/SDL |

## Combining licenses

- MIT and zlib components can be linked with any core.
- Each core is linked into its own `.dol`, which is then covered by that core's license.
- Cores with non-commercial licenses (for example Snes9x and Genesis Plus GX) are incompatible with the GPL and are never linked into the same binary as GPL code.
