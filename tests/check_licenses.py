#!/usr/bin/env python3
"""Tests tools/check-licenses.py (#54) on a small made-up build: a link map
in GNU ld's format, our sources, a core's copy and an allow-list, written
under --out. No Wii build is needed. `make test` runs it.

  - the made-up build passes;
  - negative controls, each of which must fail and name the file and the
    text found: a GPL-3.0 header planted in a linked file of the core, in
    one of ours, and in a header a linked file includes (the cc_resampler.h
    case of #50); an SPDX GPL-3.0 tag; a non-commercial notice; a member
    whose object is not in build/; a file with no notice and no `default`;
    an unknown system archive; a known archive whose text is missing;
  - what must still pass: a GPL-3.0 file in the core's copy that is not
    linked, an archive loaded with nothing taken from it, an SPDX "MIT OR
    Apache-2.0", and a new archive once it has its line and its text (how
    zlib is added for #81);
  - the classifier on real headers' wording (Gambatte's, rcheevos' md5.c,
    the LGPL, BSD, GPLv3 written short).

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

ALLOW = """# made-up allow-list
allow GPL-2.0-only GPL-2.0-or-later MIT zlib BSD-3-Clause
default src/            MIT
default cores/fake/     GPL-2.0-only
archive libsys.a        libsys.txt
archive crtbegin.o      none
"""

MAP = """Archive member included to satisfy reference by file (symbol)

build/wii/libluwii_core.a(a.o)
                              build/wii/obj/src/platform/wii/main.o (lw_a)
build/lib/wii/libfake_libretro.a(core.o)
                              build/wii/obj/src/platform/wii/main.o (retro_run)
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
OUTPUT(build/wii/fake.elf elf32-powerpc)
"""

# Source files of the made-up build: path -> text. Each linked .c/.cpp gets
# an empty .o next to it (core copy) or under build/wii/obj (ours).
FILES = {
    "src/platform/wii/main.c": '#include "core/a.h"\nint main(void) { return 0; }\n',
    "src/core/a.c": '#include "core/a.h"\nint lw_a;\n',
    "src/core/a.h": "extern int lw_a;\n",
    "cores/fake/src/core.cpp": GPL2 + '#include "core.h"\n#include <libc/shim.h>\n',
    "cores/fake/src/core.h": GPL2 + "int retro_run(void);\n",
    "cores/fake/src/a_member_with_a_name_long_enough_to_wrap.cpp": GPL2,
    "cores/fake/libc/shim.h": MIT,
    "cores/fake/src/unused.cpp": GPL3,  # in the copy, never linked
}
OURS = ["src/platform/wii/main.c", "src/core/a.c"]


def make_tree(root, extra_map=""):
    shutil.rmtree(root, ignore_errors=True)
    for rel, text in FILES.items():
        dests = [rel]
        if rel.startswith("cores/fake/"):
            # The submodule and its copy, as tools/build-core.sh makes it.
            dests.append("build/cores/fake/wii/" + rel[len("cores/fake/"):])
        for d in dests:
            write(os.path.join(root, d), text)
        if rel.startswith("cores/fake/") and rel.endswith(".cpp"):
            write(os.path.join(root, dests[1][:-4] + ".o"), "")
    for rel in OURS:
        write(os.path.join(root, "build/wii/obj", rel[:-2] + ".o"), "")
    write(os.path.join(root, "dist/wii/licenses/fake.allow"), ALLOW)
    write(os.path.join(root, "dist/wii/licenses/libsys.txt"), "the license\n")
    write(os.path.join(root, "build/wii/fake.elf.map"), MAP.replace("{extra}", extra_map))


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def run(root, *extra):
    p = subprocess.run([sys.executable, TOOL, "--root", root, "--core", "fake",
                        "--map", os.path.join(root, "build/wii/fake.elf.map"), *extra],
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


class Results:
    def __init__(self, log):
        self.failed = 0
        self.log = log

    def check(self, name, ok, detail=""):
        line = f"{'ok  ' if ok else 'FAIL'} {name}"
        print(line)
        self.log.write(line + "\n" + (detail + "\n" if detail else ""))
        if not ok:
            self.failed += 1
            if detail:
                print(detail)


def expect(res, root, name, setup, want_status, *needles, extra_map="", args=()):
    """Builds the tree, applies `setup`, runs the tool; the exit status and
    every needle in its output must be as expected."""
    make_tree(root, extra_map)
    if setup:
        setup(root)
    status, out = run(root, *args)
    missing = [n for n in needles if n not in out]
    res.check(name, status == want_status and not missing,
              f"  exit {status} (want {want_status}); missing {missing}\n" +
              "".join("  | " + x + "\n" for x in out.splitlines()))


def plant(rel, text, prepend=True):
    def f(root):
        path = os.path.join(root, rel)
        with open(path, encoding="utf-8") as fh:
            old = fh.read()
        write(path, text + old if prepend else text)
    return f


def load_tool():
    spec = importlib.util.spec_from_file_location("check_licenses_tool", TOOL)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default="build/test-output/licenses")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    root = os.path.abspath(os.path.join(args.out, "tree"))
    with open(os.path.join(args.out, "log.txt"), "w", encoding="utf-8") as log:
        res = Results(log)
        copy = "build/cores/fake/wii/src/"

        expect(res, root, "the made-up build passes", None, 0, "OK")
        expect(res, root, "every linked file is listed with its class (-v)", None, 0,
               "src/core/a.c: MIT", "cores/fake/src/core.cpp: GPL-2.0-only",
               "cores/fake/src/core.h: GPL-2.0-only", "cores/fake/libc/shim.h: MIT",
               "a_member_with_a_name_long_enough_to_wrap.cpp: GPL-2.0-only",
               "[system] libsys.a: libsys.txt", args=("-v",))
        expect(res, root, "a GPL-3.0 file in the core's copy that is not linked passes",
               None, 0, "OK")

        # ld translates its section titles (a Portuguese laptop's map once
        # read as "nothing linked" from the core).
        def portuguese(r):
            path = os.path.join(r, "build/wii/fake.elf.map")
            with open(path, encoding="utf-8") as fh:
                text = fh.read()
            text = text.replace("Archive member included to satisfy reference by file (symbol)",
                                "Membro de arquivo incluído para satisfazer referência por "
                                "arquivo (símbolo)")
            text = text.replace("As-needed library included", "Biblioteca conforme necessária "
                                "incluída").replace("Discarded input sections",
                                                     "Seções de entrada descartadas")
            write(path, text)
        expect(res, root, "a map with translated titles is read the same", portuguese, 0,
               "cores/fake/src/core.cpp: GPL-2.0-only", "[system] libsys.a: libsys.txt",
               args=("-v",))

        def no_members(r):
            path = os.path.join(r, "build/wii/fake.elf.map")
            with open(path, encoding="utf-8") as fh:
                text = fh.read()
            write(path, text[text.index("As-needed"):])
        expect(res, root, "a map whose members cannot be read is an error, not a pass",
               no_members, 2, "archives loaded but no member found")

        # Negative controls.
        expect(res, root, "planted GPL-3.0 header in a linked core file fails",
               plant(copy + "core.cpp", GPL3), 1,
               "build/cores/fake/wii/src/core.cpp: GPL-3.0-or-later is not allowed",
               "either version 3 of the License")
        expect(res, root, "planted GPL-3.0 header in a linked file of ours fails",
               plant("src/core/a.c", GPL3), 1,
               "src/core/a.c: GPL-3.0-or-later is not allowed", "libluwii_core.a(a.o)")
        expect(res, root, "planted GPL-3.0 header in an included header fails",
               plant(copy + "core.h", "/* licence: GPLv3 */\n"), 1,
               "core.h: GPL-3.0-only is not allowed", "#include in", "licence: GPLv3")
        expect(res, root, "an SPDX GPL-3.0 tag fails",
               plant("src/core/a.h", "// SPDX-License-Identifier: GPL-3.0-or-later\n"), 1,
               "src/core/a.h: GPL-3.0-or-later is not allowed",
               "SPDX-License-Identifier: GPL-3.0-or-later")
        expect(res, root, "an SPDX MIT OR Apache-2.0 passes",
               plant("src/core/a.h", "// SPDX-License-Identifier: MIT OR Apache-2.0\n"), 0, "OK")
        expect(res, root, "a non-commercial notice fails",
               plant(copy + "a_member_with_a_name_long_enough_to_wrap.cpp",
                     "/* Free for non-commercial use only. */\n"), 1,
               "NonCommercial is not allowed", "non-commercial use")
        expect(res, root, "a member whose object is not in build/ fails", None, 1,
               "libfake_libretro.a(ghost.o): its object is not in build/",
               extra_map="build/lib/wii/libfake_libretro.a(ghost.o)\n"
                         "                              x.o (ghost)\n")
        expect(res, root, "a file with no notice and no default line fails",
               lambda r: write(os.path.join(r, "dist/wii/licenses/fake.allow"),
                               ALLOW.replace("default src/            MIT\n", "")), 1,
               "src/core/a.c: no license notice found")
        expect(res, root, "an unknown system archive fails", None, 1,
               "system archive or object libz.a is not in",
               extra_map="/opt/devkitpro/portlibs/ppc/lib/libz.a(inflate.o)\n"
                         "                              build/wii/libluwii_core.a(a.o) (inflate)\n")
        zlib_map = ("/opt/devkitpro/portlibs/ppc/lib/libz.a(inflate.o)\n"
                    "                              build/wii/libluwii_core.a(a.o) (inflate)\n")
        add_line = lambda r: write(os.path.join(r, "dist/wii/licenses/fake.allow"),
                                   ALLOW + "archive libz.a zlib.txt\n")
        expect(res, root, "a known archive whose license text is missing fails", add_line, 1,
               "its license text zlib.txt is not in", extra_map=zlib_map)

        def add_line_and_text(r):
            add_line(r)
            write(os.path.join(r, "dist/wii/licenses/zlib.txt"), "zlib license\n")
        expect(res, root, "a new archive with its line and its text passes", add_line_and_text, 0,
               "OK", extra_map=zlib_map)
        expect(res, root, "--warn-only reports and exits 0",
               plant(copy + "core.cpp", GPL3), 0, "warning:", "GPL-3.0-or-later",
               args=("--warn-only",))

        # The classifier on the wording of real headers.
        tool = load_tool()
        cases = [
            (GPL2, "GPL-2.0-only"),
            (GPL3, "GPL-3.0-or-later"),
            ("/* licence: GPLv3 */", "GPL-3.0-only"),
            ("/* This program is free software; you can redistribute it and/or modify it "
             "under the terms of the GNU General Public License as published by the Free "
             "Software Foundation; either version 2 of the License, or (at your option) "
             "any later version. */", "GPL-2.0-or-later"),
            ("/* under the terms of the GNU Lesser General Public License as published by "
             "the Free Software Foundation; either version 2.1 of the License, or (at your "
             "option) any later version. */", "LGPL-2.1-or-later"),
            (MIT, "MIT"),
            ("/* This software is provided 'as-is', without any express or implied warranty. "
             "In no event will the authors be held liable. Permission is granted to anyone "
             "to use this software for any purpose */", "zlib"),
            ("/* Redistribution and use in source and binary forms, with or without "
             "modification, are permitted provided that ... Neither the name of the "
             "University nor the names of its contributors may be used to endorse or "
             "promote products */", "BSD-3-Clause"),
            ("// SPDX-License-Identifier: GPL-2.0+", "GPL-2.0-or-later"),
            ("#include <stdio.h>\nint x; /* GNU General Public License version 3 */", None),
        ]
        for text, want in cases:
            path = os.path.join(args.out, "header.c")
            write(path, text + "\n")
            reqs = tool.classify(tool.header_text(path))
            got = sorted(c for choices, _ in reqs for c in choices)
            ok = got == ([want] if want else [])
            res.check(f"classify -> {want or 'no notice (license after the code)'}", ok,
                      f"  got {got} for: {text[:70]!r}")

    if res.failed:
        print(f"check_licenses: {res.failed} check(s) failed (log: {args.out}/log.txt)")
        return 1
    print("check_licenses: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
