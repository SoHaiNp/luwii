LuWii for the Wii, NES (boot.dol, built as luwii-fceumm.dol): licenses
======================================================================

This program is distributed under the GNU General Public License,
version 2 (GPL-2.0), a license the FCEUmm core it contains allows (its
files are GPL-2.0-or-later): see FCEUmm-GPL-2.0.txt. Its complete source
code (our code, FCEUmm and the other submodules, and the scripts that build
them) is luwii-source.tar.gz, in the same folder as the program;
SOURCE.txt names the commit, the submodules and the toolchain (devkitPPC,
libogc) it was built from. The source is also at
https://github.com/SoHaiNp/luwii. If you pass this program on, pass on
this folder whole.

It is built from these parts, each under its own license:

  LuWii (our frontend)             MIT            LuWii-MIT.txt
    its font, Spleen 8x16          BSD-2-Clause   spleen-BSD-2-Clause.txt
  rcheevos (RetroAchievements; version in SOURCE.txt)
                                   MIT            rcheevos-MIT.txt
    its md5.c (L. Peter Deutsch)   zlib-style     rcheevos-md5-zlib.txt
  FCEUmm (NES, Famicom and Famicom Disk System core)
                                   GPL-2.0-or-later  FCEUmm-GPL-2.0.txt
    (its md5.c says only "licensed under the GPL": any version, so
    GPL-2.0 here)
    its NTSC filter, nes_ntsc (Shay Green)
                                   LGPL-2.1-or-later  nes_ntsc-LGPL-2.1.txt
    its PIC16C5x emulator, from MAME (Tony La Porta)
                                   BSD-3-Clause   pic16c5x-BSD-3-Clause.txt
    its copy of libretro-common    MIT            libretro-common.txt
  libogc (video, the AESND audio mixer, GameCube controllers, network, system;
    version in SOURCE.txt)         zlib, BSD for RTEMS parts   libogc.txt
    video.c, wiisd.c, gcsd.c       BSD-3-Clause   libogc-bsd-files.txt
    wiiuse (Wii Remote, Classic Controller)
                                   GPL-3.0 with libogc's linking exception
                                   (section 18)   libogc-wiiuse-GPL-3.0-with-exception.txt
    lwBT (Bluetooth)               BSD-3-Clause   lwbt.txt
  zlib (games in .zip files; version in SOURCE.txt)
                                   zlib           zlib.txt
  libfat for the Wii = libdvm 2.1.0 (SD card, USB), with FatFs (fatfs-mod)
                                   ZPL-2.1; FatFs: BSD-style
                                                  libfat-libdvm-ZPL-2.1.txt
  newlib (C library, from devkitPPC)  BSD-style, various  newlib.txt
  libgcc, libstdc++ (from devkitPPC's GCC)
                                   GPL-3.0 with the GCC Runtime Library
                                   Exception: no conditions on this program

nes_ntsc is linked statically. The LGPL lets you change it and link the
program again: the source archive builds the whole program
(docs/building.md in it says how), with your copy of src/ntsc/ in
cores/fceumm.

Upstream sources: https://github.com/devkitPro/libogc (tag v3.2.1),
https://github.com/devkitPro/libdvm (v2.1.0),
https://github.com/devkitPro/fatfs-mod, https://github.com/devkitPro/newlib,
https://zlib.net (zlib, as devkitPro builds it: ppc-zlib),
https://github.com/libretro/libretro-fceumm (commit in SOURCE.txt),
https://github.com/RetroAchievements/rcheevos (tag in SOURCE.txt).

The wiiuse files carry GPL-3.0-or-later notices. libogc's license for
them (libogc-wiiuse-GPL-3.0-with-exception.txt, "valid ONLY for libogc")
adds section 18: the library may be linked with independent modules and
the result distributed under terms of one's choice, provided each
module's license is met. LuWii relies on that exception to distribute
this program under GPL-2.0 (decisions recorded in
https://github.com/SoHaiNp/luwii/issues/50 and #15). wiiuse is used
unmodified.
