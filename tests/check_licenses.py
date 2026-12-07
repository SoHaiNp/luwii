#!/usr/bin/env python3
"""Tests tools/check-licenses.py (#54) on a small made-up build: a link map
in GNU ld's format, our sources with their .d files, a core's copy with an
override, and an allow-list, written under --out. No Wii build is needed.
`make test` runs it.

  - the made-up build passes, each file named by where it comes from;
  - negative controls, each of which must fail and name the file and the
    text found:
    - licenses: a GPL-3.0 header planted in a linked file of the core, in
      one of ours (also worded "GNU GPL version 3", in a file a `default`
      line covers), after a byte order mark, after the code, in a header
      a linked file includes by "..." (the cc_resampler.h case of #50) and
      by <...> (a header-only library, found through the .d file), an
      SPDX GPL-3.0 tag, a non-commercial notice, a notice the check does
      not know ("All rights reserved. Confidential."), a file with no
      notice and no `default`;
    - the #50 mechanism: the upstream GPL-3.0 file left in the core's copy
      where the override should be, and the override itself changed;
    - tracing: a member whose object is not in build/, an object with no
      source, an archive of the repository the check does not know, an
      object from elsewhere in the repository, an archive loaded with no
      member read, a member line in another shape, a member name with a
      space, a map with no member at all;
    - system libraries: an unknown one, a known name from another folder,
      one from outside $DEVKITPRO (an LTO temporary), a known one whose
      text is missing;
    - errors (exit 2): a `default` path without its "/", a file that cannot
      be read;
  - what must still pass: a GPL-3.0 file in the core's copy that is not
    linked, an archive loaded with nothing taken from it, SPDX "MIT OR
    Apache-2.0", a new archive once it has its line and its text (how zlib
    is added for #81), a map with translated section titles, an unknown
    system library with --sources-only (while a planted GPL-3.0 header
    still fails there), --warn-only;
  - the classifier on real headers' wording and on the review's cases (#94).

    python3 tests/check_licenses.py --out build/test-output/licenses

Python standard library only.
"""
import argparse
import importlib.util
import os
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, "tools", "check-licenses.py")

GPL2 = """//
//   Copyright (C) 2007 by sinamas <sinamas at users.sourceforge.net>
//
//   This program is free software; you can redistribute it and/or modify
//   it under the terms of the GNU General Public License version 2 as
//   published by the Free Software Foundation.
//
"""
GPL3 = """/*
 * Copyright (C) 2014 Someone
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
"""
MIT = """/* Copyright (C) 2010-2020 The RetroArch team
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction.
 */
"""
OVERRIDE = "/* SPDX-License-Identifier: MIT */\n/* Ours: replaces the upstream res.c. */\nint res;\n"

ALLOW = """# made-up allow-list
allow GPL-2.0-only GPL-2.0-or-later MIT zlib BSD-3-Clause public-domain
default src/                MIT
default cores/overrides/fake/ MIT
default cores/fake/         GPL-2.0-only
archive libogc/lib/wii/libsys.a                   libsys.txt
archive devkitPPC/lib/gcc/powerpc-eabi/*/crtbegin.o none
"""
DEVKITPRO = "/opt/devkitpro"

MAP = """Archive member included to satisfy reference by file (symbol)

build/wii/libluwii_core.a(a.o)
                              build/wii/obj/src/platform/wii/main.o (lw_a)
build/lib/wii/libfake_libretro.a(core.o)
                              build/wii/obj/src/platform/wii/main.o (retro_run)
build/lib/wii/libfake_libretro.a(res.o)
                              build/lib/wii/libfake_libretro.a(core.o) (res)
build/lib/wii/libfake_libretro.a(a_member_with_a_name_long_enough_to_wrap.o)
                              build/lib/wii/libfake_libretro.a(core.o) (long_one)
/opt/devkitpro/libogc/lib/wii/libsys.a(sys.o)
                              build/wii/libluwii_core.a(a.o) (sys_call)
{extra}
As-needed library included to satisfy reference by file (symbol)

libstdc++.so.6                build/lib/wii/libfake_libretro.a(core.o) (operator new)

Discarded input sections

 .text          0x00000000        0x0 build/wii/obj/src/platform/wii/main.o

Memory Configuration

Name             Origin             Length             Attributes
*default*        0x00000000         0xffffffff

Linker script and memory map

LOAD /opt/devkitpro/devkitPPC/lib/gcc/powerpc-eabi/16.2.0/crtbegin.o
LOAD build/wii/obj/src/platform/wii/main.o
LOAD build/wii/libluwii_core.a
LOAD build/lib/wii/libfake_libretro.a
LOAD /opt/devkitpro/libogc/lib/wii/libsys.a
LOAD /opt/devkitpro/libogc/lib/wii/libnothingtaken.a
{load}OUTPUT(build/wii/fake.elf elf32-powerpc)
"""

# Source files of the made-up build: path -> text. The core's files are
# copied to build/cores/fake/wii/ (overrides over them), each .c/.cpp with
# an empty .o next to it; ours get an empty .o and a .d under build/wii/obj.
FILES = {
    "src/platform/wii/main.c": '#include "core/a.h"\nint main(void) { return 0; }\n',
    "src/core/a.c": '#include "core/a.h"\nint lw_a;\n',
    "src/core/a.h": "extern int lw_a;\n",
    "cores/fake/src/core.cpp": GPL2 + '#include "core.h"\n#include <libc/shim.h>\n',
    "cores/fake/src/core.h": GPL2 + "int retro_run(void);\n",
    "cores/fake/src/a_member_with_a_name_long_enough_to_wrap.cpp": GPL2,
    "cores/fake/src/res.c": GPL3 + "int res;\n",  # replaced by the override
    "cores/fake/libc/shim.h": MIT,
    "cores/fake/src/unused.cpp": GPL3,  # in the copy, never linked
    "cores/overrides/fake/src/res.c": OVERRIDE,
}
DEPS = {  # our objects' .d files: the source, then the headers used
    "src/platform/wii/main.c": ["src/core/a.h"],
    "src/core/a.c": ["src/core/a.h"],
}


def make_tree(root, extra_map="", extra_load=""):
    shutil.rmtree(root, ignore_errors=True)
    for rel, text in FILES.items():
        write(os.path.join(root, rel), text)
    for prefix in ("cores/fake/", "cores/overrides/fake/"):
        for rel, text in FILES.items():
            if rel.startswith(prefix):
                dest = os.path.join(root, "build/cores/fake/wii", rel[len(prefix):])
                write(dest, text)
                if dest.endswith((".c", ".cpp")):
                    write(os.path.splitext(dest)[0] + ".o", "")
    for rel, headers in DEPS.items():
        obj = "build/wii/obj/" + rel[:-2] + ".o"
        write(os.path.join(root, obj), "")
        write(os.path.join(root, obj[:-2] + ".d"),
              f"{obj}: {rel} \\\n " + " ".join(headers) + "\n" +
              "".join(f"{h}:\n" for h in headers))
    write(os.path.join(root, "dist/wii/licenses/fake.allow"), ALLOW)
    write(os.path.join(root, "dist/wii/licenses/libsys.txt"), "the license\n")
    write(os.path.join(root, "build/wii/fake.elf.map"),
          MAP.replace("{extra}", extra_map).replace("{load}", extra_load))


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def edit(path, old, new):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    assert old in text, old
    write(path, text.replace(old, new))


def run(root, *extra):
    p = subprocess.run([sys.executable, TOOL, "--root", root, "--core", "fake",
                        "--devkitpro", DEVKITPRO,
                        "--map", os.path.join(root, "build/wii/fake.elf.map"), *extra],
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


class Results:
    def __init__(self, log):
        self.failed = 0
        self.count = 0
        self.log = log

    def check(self, name, ok, detail=""):
        self.count += 1
        line = f"{'ok  ' if ok else 'FAIL'} {name}"
        print(line)
        self.log.write(line + "\n" + (detail + "\n" if detail else ""))
        if not ok:
            self.failed += 1
            if detail:
                print(detail)


def expect(res, root, name, setup, want_status, *needles, extra_map="", extra_load="",
           args=()):
    """Builds the tree, applies `setup`, runs the tool; the exit status and
    every needle in its output must be as expected."""
    make_tree(root, extra_map, extra_load)
    if setup:
        setup(root)
    status, out = run(root, *args)
    missing = [n for n in needles if n not in out]
    res.check(name, status == want_status and not missing,
              f"  exit {status} (want {want_status}); missing {missing}\n" +
              "".join("  | " + x + "\n" for x in out.splitlines()))


def plant(*rels, text=GPL3, prepend=True):
    """Puts `text` at the top of (or in place of) files of the tree."""
    def f(root):
        for rel in rels:
            path = os.path.join(root, rel)
            with open(path, encoding="utf-8") as fh:
                old = fh.read()
            write(path, text + old if prepend else text)
    return f


def both(rel, text):
    """The same text in the submodule's file and in its copy."""
    return plant("cores/fake/" + rel, "build/cores/fake/wii/" + rel, text=text, prepend=False)


def load_tool():
    spec = importlib.util.spec_from_file_location("check_licenses_tool", TOOL)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


MAP_FILE = "build/wii/fake.elf.map"
COPY = "build/cores/fake/wii/src/"
LONG = "a_member_with_a_name_long_enough_to_wrap.cpp"


def tree_tests(res, root):
    expect(res, root, "the made-up build passes", None, 0, "OK")
    expect(res, root, "every linked file is listed with its class and origin (-v)", None, 0,
           "src/core/a.c: MIT", "cores/fake/src/core.cpp: GPL-2.0-only",
           "cores/fake/src/core.h: GPL-2.0-only", "cores/fake/libc/shim.h: MIT",
           "cores/overrides/fake/src/res.c: MIT", f"cores/fake/src/{LONG}: GPL-2.0-only",
           "[system] libogc/lib/wii/libsys.a: libsys.txt",
           "[system] devkitPPC/lib/gcc/powerpc-eabi/16.2.0/crtbegin.o: no text needed",
           args=("-v",))

    # ld translates its section titles (a Portuguese laptop's map once
    # read as "nothing linked" from the core).
    def portuguese(r):
        path = os.path.join(r, MAP_FILE)
        edit(path, "Archive member included to satisfy reference by file (symbol)",
             "Membro de arquivo incluído para satisfazer referência por arquivo (símbolo)")
        edit(path, "As-needed library included", "Biblioteca conforme necessária incluída")
        edit(path, "Discarded input sections", "Seções de entrada descartadas")
    expect(res, root, "a map with translated titles is read the same", portuguese, 0,
           "cores/fake/src/core.cpp: GPL-2.0-only", "[system] libogc/lib/wii/libsys.a",
           args=("-v",))

    # `file` lines (#15): one core file's class decided by hand.
    unreadable = "/* this program is licensed under the GPL. */\nint x;\n"
    expect(res, root, "a core file with a bare \"the GPL\" fails without a `file` line",
           both("src/" + LONG, unreadable), 1, f"cores/fake/src/{LONG}: license notice not recognised")

    def decided(r):
        both("src/" + LONG, unreadable)(r)
        with open(os.path.join(r, "dist/wii/licenses/fake.allow"), "a") as f:
            f.write(f"file cores/fake/src/{LONG} GPL-2.0-or-later   # the GPL, any version\n")
    expect(res, root, "a `file` line gives that file its class", decided, 0,
           f"cores/fake/src/{LONG}: GPL-2.0-or-later", args=("-v",))

    def decided_gpl3(r):
        decided(r)
        both("src/" + LONG, unreadable + "/* Portions: GNU General Public License version 3 */\n")(r)
    expect(res, root, "a red flag in a file a `file` line covers still fails", decided_gpl3, 1,
           f"cores/fake/src/{LONG}: GPL-3.0-only is not allowed")

    def decided_apache(r):
        decided(r)
        both("src/" + LONG, "/* Licensed under the Apache License, Version 2.0 */\n" + unreadable)(r)
    expect(res, root, "another license read in a file a `file` line covers still fails",
           decided_apache, 1, f"cores/fake/src/{LONG}: Apache-2.0 is not allowed")

    def stale(r):
        with open(os.path.join(r, "dist/wii/licenses/fake.allow"), "a") as f:
            f.write("file cores/fake/src/gone.c MIT\n")
    expect(res, root, "a `file` line for a file not linked fails", stale, 1,
           "cores/fake/src/gone.c: a `file` line", "does not link")

    # Licenses.
    expect(res, root, "planted GPL-3.0 header in a linked core file fails",
           plant(COPY + "core.cpp"), 1,
           "build/cores/fake/wii/src/core.cpp: GPL-3.0-or-later is not allowed",
           "either version 3 of the License")
    expect(res, root, "planted GPL-3.0 header in a linked file of ours fails",
           plant("src/core/a.c"), 1,
           "src/core/a.c: GPL-3.0-or-later is not allowed", "libluwii_core.a(a.o)")
    expect(res, root, "\"GNU GPL version 3\" in a file a default line covers fails",
           plant("src/core/a.c", text="/* Licensed under the GNU GPL version 3 or later. */\n"),
           1, "src/core/a.c: GPL-3.0-or-later is not allowed", "GNU GPL version 3")
    expect(res, root, "a GPL-3.0 header after a byte order mark fails",
           both("src/" + LONG, "﻿" + GPL3 + "int x;\n"), 1,
           f"cores/fake/src/{LONG}: GPL-3.0-or-later is not allowed")
    expect(res, root, "a GPL-3.0 notice after the code fails",
           plant("src/core/a.c", text='#include "core/a.h"\nint lw_a;\n/* License: GPLv3 */\n',
                 prepend=False), 1,
           "src/core/a.c: GPL-3.0-only is not allowed", "GPLv3")
    expect(res, root, "planted GPL-3.0 header in a header included by \"...\" fails",
           plant(COPY + "core.h", text="/* licence: GPLv3 */\n"), 1,
           "core.h: GPL-3.0-only is not allowed", "#include in", "licence: GPLv3")

    def header_only(r):
        write(os.path.join(r, "third_party/hol/hol.h"), GPL3 + "static int hol(void){return 1;}\n")
        write(os.path.join(r, "src/core/a.c"), '#include "core/a.h"\n#include <hol.h>\nint lw_a;\n')
        write(os.path.join(r, "build/wii/obj/src/core/a.d"),
              "build/wii/obj/src/core/a.o: src/core/a.c src/core/a.h \\\n"
              " third_party/hol/hol.h\n")
    expect(res, root, "a GPL-3.0 header-only library included by <...> (.d file) fails",
           header_only, 1, "third_party/hol/hol.h: GPL-3.0-or-later is not allowed",
           "by its .d file")
    expect(res, root, "an SPDX GPL-3.0 tag fails",
           plant("src/core/a.h", text="// SPDX-License-Identifier: GPL-3.0-or-later\n"), 1,
           "src/core/a.h: GPL-3.0-or-later is not allowed",
           "SPDX-License-Identifier: GPL-3.0-or-later")
    expect(res, root, "an SPDX MIT OR Apache-2.0 passes",
           plant("src/core/a.h", text="// SPDX-License-Identifier: MIT OR Apache-2.0\n"), 0, "OK")
    expect(res, root, "an SPDX MIT tag next to a GPL-3.0 notice fails",
           plant("src/core/a.h", text="/* SPDX-License-Identifier: MIT */\n"
                                      "/* Portions under the GNU General Public License "
                                      "version 3 */\n"), 1,
           "src/core/a.h: GPL-3.0-only is not allowed")
    expect(res, root, "a non-commercial notice fails",
           both("src/" + LONG, "/* Free for non commercial use only. */\nint x;\n"), 1,
           "NonCommercial is not allowed", "non commercial use")
    expect(res, root, "a notice the check does not know fails, even under a default line",
           plant("src/core/a.c", text="/* Copyright Nintendo. All rights reserved. "
                                      "Confidential. */\n"), 1,
           "src/core/a.c: license notice not recognised", "All rights reserved")
    expect(res, root, "a file with no notice and no default line fails",
           lambda r: edit(os.path.join(r, "dist/wii/licenses/fake.allow"),
                          "default src/                MIT\n", ""), 1,
           "src/core/a.c: no license notice found")
    expect(res, root, "a GPL-3.0 file in the core's copy that is not linked passes",
           None, 0, "OK")

    # The #50 mechanism: an override copied over the core's GPL-3.0 file.
    expect(res, root, "the upstream GPL-3.0 file left in the copy instead of the override fails",
           plant(COPY + "res.c", text=GPL3 + "int res;\n", prepend=False), 1,
           "cores/fake/src/res.c: GPL-3.0-or-later is not allowed")
    expect(res, root, "an override changed to carry GPL-3.0 code fails",
           plant("cores/overrides/fake/src/res.c", COPY + "res.c", text=GPL3 + "int res;\n",
                 prepend=False), 1,
           "cores/overrides/fake/src/res.c: GPL-3.0-or-later is not allowed")

    # Tracing the map to the sources.
    expect(res, root, "a member whose object is not in build/ fails", None, 1,
           "libfake_libretro.a(ghost.o): its object is not in build/",
           extra_map="build/lib/wii/libfake_libretro.a(ghost.o)\n"
                     "                              x.o (ghost)\n")
    expect(res, root, "an object with no source next to it fails",
           lambda r: write(os.path.join(r, COPY + "orphan.o"), ""), 1,
           "no source file for build/cores/fake/wii/src/orphan.o",
           extra_map="build/lib/wii/libfake_libretro.a(orphan.o)\n"
                     "                              x.o (orphan)\n")
    expect(res, root, "an archive of the repository the check does not know fails",
           lambda r: write(os.path.join(r, "third_party/gpl3/libgpl3.a"), "!<arch>\n"), 1,
           "third_party/gpl3/libgpl3.a(a.o): an archive of the repository the check does not know",
           extra_map="third_party/gpl3/libgpl3.a(a.o)\n"
                     "                              build/wii/obj/src/platform/wii/main.o (f)\n",
           extra_load="LOAD third_party/gpl3/libgpl3.a\n")
    expect(res, root, "an object from elsewhere in the repository fails",
           lambda r: write(os.path.join(r, "third_party/x/x.c"), GPL3), 1,
           "third_party/x/x.o: an object outside build/wii/obj",
           extra_load="LOAD third_party/x/x.o\n")
    expect(res, root, "an archive of the repository loaded with no member read fails", None, 1,
           "build/wii/libother.a: loaded, but no member of it found",
           extra_load="LOAD build/wii/libother.a\n")
    expect(res, root, "a member line in another shape is an error",
           lambda r: edit(os.path.join(r, MAP_FILE), "build/lib/wii/libfake_libretro.a(core.o)\n",
                          "build/lib/wii/libfake_libretro.a (core.o)\n"), 2,
           "an archive member line it cannot read")
    expect(res, root, "a member name with a space is an error", None, 2,
           "an archive member line it cannot read",
           extra_map="build/lib/wii/libfake_libretro.a(bad name.o)\n"
                     "                              x.o (s)\n")

    def no_members(r):
        path = os.path.join(r, MAP_FILE)
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        write(path, text[text.index("As-needed"):])
    expect(res, root, "a map with no member read is a failure, not a pass", no_members, 1,
           "build/lib/wii/libfake_libretro.a: loaded, but no member of it found")

    # System libraries.
    zlib_map = ("/opt/devkitpro/portlibs/ppc/lib/libz.a(inflate.o)\n"
                "                              build/wii/libluwii_core.a(a.o) (inflate)\n")
    expect(res, root, "an unknown system archive fails", None, 1,
           "system archive or object portlibs/ppc/lib/libz.a (under $DEVKITPRO) is not in",
           extra_map=zlib_map)
    expect(res, root, "a known archive name from another folder of $DEVKITPRO fails", None, 1,
           "portlibs/ppc/lib/libsys.a (under $DEVKITPRO) is not in",
           extra_map="/opt/devkitpro/libogc/lib/wii/../../../portlibs/ppc/lib/libsys.a(evil.o)\n"
                     "                              build/wii/libluwii_core.a(a.o) (evil)\n")
    expect(res, root, "a library from outside $DEVKITPRO and the repository fails", None, 1,
           "/home/someone/gpl3stuff/libsys.a(evil.o): a library from outside /opt/devkitpro",
           extra_map="/home/someone/gpl3stuff/libsys.a(evil.o)\n"
                     "                              build/wii/libluwii_core.a(a.o) (evil)\n")
    expect(res, root, "an LTO temporary object fails", None, 1,
           "/tmp/ccAbc.ltrans0.ltrans.o: a library from outside",
           extra_load="LOAD /tmp/ccAbc.ltrans0.ltrans.o\n")
    add_line = lambda r: write(os.path.join(r, "dist/wii/licenses/fake.allow"),
                               ALLOW + "archive portlibs/ppc/lib/libz.a zlib.txt\n")
    expect(res, root, "a known archive whose license text is missing fails", add_line, 1,
           "its license text zlib.txt is not in", extra_map=zlib_map)

    def add_line_and_text(r):
        add_line(r)
        write(os.path.join(r, "dist/wii/licenses/zlib.txt"), "zlib license\n")
    expect(res, root, "a new archive with its line and its text passes (zlib, #81)",
           add_line_and_text, 0, "OK", extra_map=zlib_map)
    expect(res, root, "--sources-only does not check system libraries", None, 0, "OK",
           extra_map=zlib_map, args=("--sources-only",))
    expect(res, root, "--sources-only still fails on a planted GPL-3.0 header",
           plant(COPY + "core.cpp"), 1, "GPL-3.0-or-later is not allowed",
           args=("--sources-only",))
    expect(res, root, "--warn-only reports and exits 0",
           plant(COPY + "core.cpp"), 0, "warning:", "GPL-3.0-or-later",
           args=("--warn-only",))

    # Errors.
    expect(res, root, "a default path without its / is an error",
           lambda r: edit(os.path.join(r, "dist/wii/licenses/fake.allow"),
                          "default src/ ", "default src "), 2, "cannot read")
    if os.geteuid() != 0:  # root reads anything
        expect(res, root, "a file that cannot be read is an error, without a traceback",
               lambda r: os.chmod(os.path.join(r, "src/core/a.c"), 0), 2,
               "Permission denied")
        # Readable again: the tree stays in build/test-output, and CI uploads
        # that folder (an unreadable file fails the upload).
        os.chmod(os.path.join(root, "src/core/a.c"), 0o644)


# The classifier. Exact classes for real headers' wording.
CLASSES = [
    (GPL2, ["GPL-2.0-only"]),
    (GPL3, ["GPL-3.0-or-later"]),
    ("/* licence: GPLv3 */", ["GPL-3.0-only"]),
    ("/* This program is free software; you can redistribute it and/or modify it under the "
     "terms of the GNU General Public License as published by the Free Software Foundation; "
     "either version 2 of the License, or (at your option) any later version. */",
     ["GPL-2.0-or-later"]),
    ("/* under the terms of the GNU Lesser General Public License as published by the Free "
     "Software Foundation; either version 2.1 of the License, or (at your option) any later "
     "version. */", ["LGPL-2.1-or-later"]),
    (MIT, ["MIT"]),
    ("/* This software is provided 'as-is', without any express or implied warranty. In no "
     "event will the authors be held liable. Permission is granted to anyone to use this "
     "software for any purpose, including commercial applications */", ["zlib"]),
    ("/* Redistribution and use in source and binary forms, with or without modification, are "
     "permitted provided that ... Neither the name of the University nor the names of its "
     "contributors may be used to endorse or promote products */", ["BSD-3-Clause"]),
    ("// SPDX-License-Identifier: GPL-2.0+", ["GPL-2.0-or-later"]),
    ("// SPDX-License-Identifier: GPL-2.0-only\n// This file is part of gambatte\n",
     ["GPL-2.0-only"]),
    ("// SPDX-License-Identifier: GPL-2.0-only This file is part of gambatte\n",
     ["GPL-2.0-only"]),
    # The FSF's whole notice (FCEUmm's files, #15): its later mentions with
    # no version are the same license.
    ("/* This program is free software; you can redistribute it and/or modify it under the "
     "terms of the GNU General Public License as published by the Free Software Foundation; "
     "either version 2 of the License, or (at your option) any later version.\n * This program "
     "is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even "
     "the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
     " * GNU General Public License for more details.\n * You should have received a copy of "
     "the GNU General Public License\n * along with this program; if not, write to the Free "
     "Software Foundation, Inc. */", ["GPL-2.0-or-later"]),
    ("/* under the terms of the GNU Lesser General Public License as published by the Free "
     "Software Foundation; either version 2.1 of the License, or (at your option) any later "
     "version. See the GNU Lesser General Public License for more details. */",
     ["LGPL-2.1-or-later"]),
    # With no version anywhere, the family alone stays (never allowed).
    ("/* Distributed under the GNU General Public License. See the GNU General Public License "
     "for more details. */", ["GPL"]),
    # MAME's tag (FCEUmm's pic16c5x, #15).
    ("/* license:BSD-3-Clause\n   copyright-holders:Tony La Porta */", ["BSD-3-Clause"]),
    ("// license:BSD-3-Clause\n// copyright-holders:Someone\n", ["BSD-3-Clause"]),
    ("/* The license: see COPYING */", []),
    # MAME's tag does not hide the header's phrases (an SPDX tag does).
    ("/* license:BSD-3-Clause\n   Licensed under the Apache License, Version 2.0 */",
     ["Apache-2.0", "BSD-3-Clause"]),
    ("/* Zope Public License (ZPL) Version 2.1 */", ["ZPL-2.1"]),
    ("/* Zope Public License (ZPL) Version 1.1 */", ["ZPL"]),
    ("#include <stdio.h>\nint x;\n", []),
]
ALLOWED = {"GPL-2.0-only", "GPL-2.0-or-later", "LGPL-2.1-or-later", "MIT", "zlib",
           "BSD-3-Clause", "public-domain", "ZPL-2.1"}
# The review's cases (#94): "fail" = a class not allowed, or a license-like
# text with no class (not recognised); "pass"; "none" = no notice at all.
VERDICTS = [
    ("﻿/* This program is free software: under the terms of the GNU General Public "
     "License as published by the Free Software Foundation, either version 3 of the License "
     "*/\nint x;\n", "fail"),
    ("/* Licensed under the GNU GPL version 3 or later. */\n", "fail"),
    ("/* License: GPL v3 */\n", "fail"),
    ("/* This file is licensed under GPL-3.0+. */\n", "fail"),
    ("/* Released under the GPL, version 3. */\n", "fail"),
    ("/* Free for non commercial use only. */\n", "fail"),
    ("/* You may not use this code for commercial purposes. */\n", "fail"),
    ("/* may not be used for commercial purposes */\n", "fail"),
    ("/* For personal use only, do not redistribute. */\n", "fail"),
    ("/* This software cannot be sold. */\n", "fail"),
    ("/* Licensed CC BY-NC 4.0 */\n", "fail"),
    ("/* This file is part of Foo. See COPYING for license (GPLv3). */\n", "fail"),
    ("#ifdef __cplusplus\nextern \"C\" {\n#endif\n/* GNU General Public License version 3 */\n",
     "fail"),
    ("/* SPDX-License-Identifier: MIT */\n/* Portions under the GNU General Public License "
     "version 3 */\n", "fail"),
    ("/* under the terms of the GNU General Public\n * License as published by the FSF, "
     "version 3. */\n", "fail"),
    ("/* GNU General Public License as published by the Free Software Foundation." +
     " blah" * 70 + " version 3 */\n", "fail"),
    ("/* LGPLv3 */\n", "fail"),
    ("/* GNU Affero General Public License version 3 */\n", "fail"),
    ("/* Based on code that was under the GNU General Public License version 2; this file is "
     "GNU General Public License version 3 */\n", "fail"),
    ("/* DO WHAT THE FUCK YOU WANT TO PUBLIC LICENSE */\n", "fail"),
    ("/* Copyright Nintendo. All rights reserved. Confidential. */\n", "fail"),
    ("/* Licensed under the EUPL v1.2 */\n", "fail"),
    ("/* Licensed under Apache-2.0. */\n", "fail"),
    ("/* GNU General Public Li-\n * cense version 3 */\n", "fail"),
    # A versioned LGPL does not excuse a bare GPL (another family).
    ("/* GNU Lesser General Public License version 2.1. Parts: GNU General Public License. */\n",
     "fail"),
    ("/* GNU General Public License version 2 or version 3 */\n", "pass"),
    ("/* This is free and unencumbered software released into the public domain. */\n", "pass"),
    ("// SPDX-License-Identifier: GPL-2.0-only\n// This file is part of gambatte\n", "pass"),
    ('static const char *s = "x";\n', "none"),
]


def classifier_tests(res):
    tool = load_tool()
    for text, want in CLASSES:
        got = sorted(c for choices, _ in tool.file_requirements(text) for c in choices)
        res.check(f"classify -> {', '.join(want) or 'no notice'}: {text.strip()[:50]!r}",
                  got == want, f"  got {got}")
    for text, want in VERDICTS:
        reqs = tool.file_requirements(text)
        if not reqs:
            got = "fail" if tool.LICENSE_WORDS.search(text) else "none"
        else:
            got = "fail" if any(not c & ALLOWED for c, _ in reqs) else "pass"
        res.check(f"verdict {want}: {text.strip()[:60]!r}", got == want,
                  f"  got {got}: {[sorted(c) for c, _ in reqs]}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default="build/test-output/licenses")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    root = os.path.abspath(os.path.join(args.out, "tree"))
    with open(os.path.join(args.out, "log.txt"), "w", encoding="utf-8") as log:
        res = Results(log)
        tree_tests(res, root)
        classifier_tests(res)
    if res.failed:
        print(f"check_licenses: {res.failed} of {res.count} check(s) failed "
              f"(log: {args.out}/log.txt)")
        return 1
    print(f"check_licenses: all {res.count} checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
