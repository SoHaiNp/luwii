#!/usr/bin/env python3
"""Make LuWii's release zip for the Wii (#82): unpacked at the root of an SD
card (or a USB drive), it gives

    apps/luwii/boot.dol, meta.xml, icon.png, licenses/, luwii-source.tar.gz
                         (one program, with every core: GB and NES, #115)
    luwii/roms/<console>/ (empty, one per --rom-folder: roms/gb/, roms/nes/;
                         each console's games go in its own, #113)

The Homebrew Channel lists apps/luwii; LuWii lists luwii/roms/<console> (and
luwii/roms itself, the one folder of v0.1 and v0.2).

Before writing anything it checks what a player would trip on: every file of
the app is there, meta.xml's <version> is the program's (src/core/version.h),
icon.png is a 128x48 PNG, and licenses/SOURCE.txt names a commit. With
--release (CI, from a tag) the source must also be clean: a published .dol
must match its source archive exactly (GPL-2.0, see THIRD_PARTY.md).

Anything else in the app folder (a file left from an older build) stops it:
the zip carries only what a build makes.

The zip is reproducible: entries sorted, times fixed (SOURCE_DATE_EPOCH if
set, else 1 January 1980), so the same app folder gives the same bytes with
the same Python and zlib. (The source archive inside is not reproducible
itself: it is made by tar and gzip at build time.)

    tools/make-release.py --app build/wii/apps/luwii --version 0.1.0 \
        --out build/release/luwii-0.1.0-wii.zip [--release] \
        [--rom-folder gb --rom-folder nes] \
        [--elf build/wii/luwii.elf --elf-out build/release/luwii-0.1.0-wii-elf.zip]

With --elf, a second zip holds the program with its symbols (luwii.elf),
the app's licenses/ and a README.txt: what tools/symbolize.py needs to turn
a player's crash report (#39) into functions and lines. It is the same
program as boot.dol, so it goes out with its licenses and its source
(luwii-source.tar.gz, the app's): CI keeps it as an artifact of its own,
away from the first zip.

Exit status: 0 written, 1 a check failed (named on stderr), 2 bad usage.
Python standard library only.
"""
import argparse
import os
import re
import struct
import sys
import time
import zipfile

REQUIRED = ("boot.dol", "meta.xml", "icon.png", "licenses/SOURCE.txt", "luwii-source.tar.gz")
# What a build puts in the app folder: the files above and licenses/*.txt.
ALLOWED = set(REQUIRED)
ICON_SIZE = (128, 48)


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    if len(head) < 24 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", head[16:24])


def check(app, version, release, require=()):
    """The problems found, in plain words; an empty list when all is well.
    require: more files the app must hold (each core's license, #115)."""
    problems = []
    for rel in REQUIRED + tuple(require):
        if not os.path.isfile(os.path.join(app, rel)):
            problems.append("%s: missing (run `make wii`)" % os.path.join(app, rel))
    if problems:
        return problems
    for root, _dirs, files in os.walk(app):
        for f in files:
            rel = os.path.relpath(os.path.join(root, f), app).replace(os.sep, "/")
            if rel not in ALLOWED and not re.fullmatch(r"licenses/[^/]+\.txt", rel):
                problems.append("%s: not made by the build (left from an older one?): "
                                "`make clean` or remove it" % rel)
    meta = open(os.path.join(app, "meta.xml"), encoding="utf-8").read()
    m = re.search(r"<version>([^<]*)</version>", meta)
    if not m:
        problems.append("meta.xml has no <version>")
    elif m.group(1).strip() != version:
        problems.append("meta.xml says version %s, the program is %s (src/core/version.h)"
                        % (m.group(1).strip(), version))
    size = png_size(os.path.join(app, "icon.png"))
    if size is None:
        problems.append("icon.png is not a PNG")
    elif size != ICON_SIZE:
        problems.append("icon.png is %dx%d; the Homebrew Channel wants %dx%d" % (size + ICON_SIZE))
    source = open(os.path.join(app, "licenses/SOURCE.txt"), encoding="utf-8").read()
    if not re.search(r"^commit [0-9a-f]{40}", source, re.M):
        problems.append("licenses/SOURCE.txt names no commit: the .dol was not built from git")
    elif release and "uncommitted" in source:
        problems.append("licenses/SOURCE.txt: built with uncommitted changes; a release must be "
                        "built from a clean checkout of its tag")
    return problems


def entries(app, rom_folders=()):
    """(name in the zip, path on disk or None for a folder), sorted."""
    out = [("apps/", None), ("apps/luwii/", None), ("luwii/", None), ("luwii/roms/", None)]
    out += [("luwii/roms/%s/" % system, None) for system in rom_folders]
    for root, dirs, files in os.walk(app):
        dirs.sort()
        rel_root = os.path.relpath(root, app)
        for d in dirs:
            out.append(("apps/luwii/" + os.path.normpath(os.path.join(rel_root, d)) + "/", None))
        for f in sorted(files):
            rel = os.path.normpath(os.path.join(rel_root, f))
            out.append(("apps/luwii/" + rel, os.path.join(root, f)))
    return sorted(set(out))


def write_zip(out, app, rom_folders=()):
    epoch = int(os.environ.get("SOURCE_DATE_EPOCH") or "315532800")  # 1980-01-01
    stamp = time.gmtime(max(epoch, 315532800))[:6]
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    tmp = out + ".tmp"
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
        for name, path in entries(app, rom_folders):
            info = zipfile.ZipInfo(name, stamp)
            info.create_system = 3  # Unix, so the modes below are read
            if path is None:
                info.external_attr = (0o40755 << 16) | 0x10
                z.writestr(info, b"")
            else:
                info.external_attr = 0o100644 << 16
                with open(path, "rb") as f:
                    z.writestr(info, f.read(), zipfile.ZIP_DEFLATED, 9)
    os.replace(tmp, out)


ELF_README = """This is the LuWii {version} program of luwii-{version}-wii.zip
(apps/luwii/boot.dol) as built, with its symbols: luwii.elf.

It turns a crash report (luwii/crash/<n>.txt on the SD card) into functions
and lines, with tools/symbolize.py from the source:

    tools/symbolize.py <report> luwii.elf

Its licenses are in licenses/, and its source is luwii-source.tar.gz, next
to this file (the same as apps/luwii/luwii-source.tar.gz in
luwii-{version}-wii.zip).

Playing LuWii needs luwii-{version}-wii.zip, not this one.
"""


def write_elf_zip(out, elf, app, version):
    epoch = int(os.environ.get("SOURCE_DATE_EPOCH") or "315532800")
    stamp = time.gmtime(max(epoch, 315532800))[:6]
    # The source too: a CI artifact of this zip travels without the other.
    names = [("luwii.elf", elf), ("README.txt", None),
             ("luwii-source.tar.gz", os.path.join(app, "luwii-source.tar.gz"))]
    lic = os.path.join(app, "licenses")
    names += [("licenses/" + f, os.path.join(lic, f)) for f in sorted(os.listdir(lic))]
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    tmp = out + ".tmp"
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
        for name, path in sorted(names):
            info = zipfile.ZipInfo(name, stamp)
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            if path is None:
                data = ELF_README.format(version=version).encode()
            else:
                with open(path, "rb") as f:
                    data = f.read()
            z.writestr(info, data, zipfile.ZIP_DEFLATED, 9)
    os.replace(tmp, out)


def main(argv):
    ap = argparse.ArgumentParser(description="Make LuWii's release zip for the Wii.")
    ap.add_argument("--app", required=True, help="the built app folder (build/wii/apps/luwii)")
    ap.add_argument("--version", required=True, help="the program's version, e.g. 0.1.0")
    ap.add_argument("--out", required=True, help="the zip to write")
    ap.add_argument("--release", action="store_true",
                    help="also require a clean build (CI, from the tag)")
    ap.add_argument("--require", action="append", default=[], metavar="FILE",
                    help="another file the app must hold, e.g. licenses/FCEUmm-GPL-2.0.txt "
                    "(once per file: the Makefile gives each core's license)")
    ap.add_argument("--rom-folder", action="append", default=[], metavar="CONSOLE",
                    help="an empty luwii/roms/CONSOLE/ in the zip, for that console's games "
                         "(a core's CORE_SYSTEM: gb, nes); more than once for more")
    ap.add_argument("--elf", help="the program with its symbols (build/wii/luwii.elf)")
    ap.add_argument("--elf-out", help="with --elf: the second zip to write")
    args = ap.parse_args(argv)
    if bool(args.elf) != bool(args.elf_out):
        print("make-release: --elf and --elf-out go together", file=sys.stderr)
        return 2
    for system in args.rom_folder:
        if not re.fullmatch(r"[a-z0-9]+", system):
            print("make-release: --rom-folder %r: one lowercase word (a core's CORE_SYSTEM)" % system,
                  file=sys.stderr)
            return 2
    if not os.path.isdir(args.app):
        print("make-release: %s: no such folder (run `make wii`)" % args.app, file=sys.stderr)
        return 1
    problems = check(args.app, args.version, args.release, args.require)
    if args.elf:
        try:
            with open(args.elf, "rb") as f:
                if f.read(4) != b"\x7fELF":
                    problems.append("%s is not an ELF file" % args.elf)
        except OSError as e:
            problems.append("%s: %s" % (args.elf, e.strerror))
    for p in problems:
        print("make-release: " + p, file=sys.stderr)
    if problems:
        return 1
    write_zip(args.out, args.app, sorted(set(args.rom_folder)))
    if args.elf:
        write_elf_zip(args.elf_out, args.elf, args.app, args.version)
        print("make-release: %s: %d bytes" % (args.elf_out, os.path.getsize(args.elf_out)))
    with zipfile.ZipFile(args.out) as z:
        n = len([i for i in z.infolist() if not i.is_dir()])
    print("make-release: %s: %d files, %d bytes" % (args.out, n, os.path.getsize(args.out)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
