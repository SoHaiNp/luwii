#!/usr/bin/env python3
"""Tests of tools/make-release.py (#82), on a made-up app folder: no Wii
build needed.

- A good app gives a zip with apps/luwii/ (every file, the licenses folder
  included) and luwii/roms/ with an empty folder per --rom-folder (#113),
  nothing else; the same folder gives the same bytes twice (reproducible);
  a --rom-folder that is not one lowercase word is refused.
- Each thing a player would trip on stops it, named: a missing file, a
  file left from an older build, an
  icon that is not 128x48 or not a PNG, meta.xml's version not the
  program's, a SOURCE.txt with no commit, and, with --release, a build with
  uncommitted changes.
- The real dist/wii/meta.xml carries src/core/version.h's version, and
  dist/wii/icon.png is a 128x48 PNG (what `make release` would check).

    python3 tests/release.py --out build/test-output/release
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
TOOL = os.path.join(REPO, "tools", "make-release.py")
VERSION = "9.8.7"
COMMIT = "commit " + "ab" * 20 + "\n"


def png(w, h):
    raw = b"".join(b"\x00" + b"\x10\x20\x30" * w for _ in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def make_app(root, **change):
    shutil.rmtree(root, ignore_errors=True)
    files = {
        "boot.dol": b"\x00" * 256,
        "meta.xml": ("<app><version>%s</version></app>\n" % VERSION).encode(),
        "icon.png": png(128, 48),
        "licenses/SOURCE.txt": ("Built from here\n" + COMMIT).encode(),
        "licenses/LuWii-MIT.txt": b"MIT\n",
        "luwii-source.tar.gz": b"source",
    }
    files.update(change)
    for rel, data in files.items():
        if data is None:
            continue
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)


def run(app, out, *extra):
    return subprocess.run([sys.executable, TOOL, "--app", app, "--version", VERSION,
                           "--out", out] + list(extra), capture_output=True, text=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="build/test-output/release")
    opts = ap.parse_args()
    os.makedirs(opts.out, exist_ok=True)
    app = os.path.join(opts.out, "app")
    failures = []
    checks = 0

    def check(ok, what):
        nonlocal checks
        checks += 1
        if not ok:
            failures.append(what)
            print("FAIL " + what)

    # A good app, with a folder per console for the games (#113).
    make_app(app)
    out = os.path.join(opts.out, "good.zip")
    p = run(app, out, "--rom-folder", "nes", "--rom-folder", "gb", "--rom-folder", "gb")
    check(p.returncode == 0, "a good app is zipped (%s)" % p.stderr.strip())
    if p.returncode == 0:
        with zipfile.ZipFile(out) as z:
            names = sorted(z.namelist())
            check(names == sorted([
                "apps/", "apps/luwii/", "apps/luwii/boot.dol", "apps/luwii/icon.png",
                "apps/luwii/licenses/", "apps/luwii/licenses/LuWii-MIT.txt",
                "apps/luwii/licenses/SOURCE.txt", "apps/luwii/luwii-source.tar.gz",
                "apps/luwii/meta.xml", "luwii/", "luwii/roms/", "luwii/roms/gb/",
                "luwii/roms/nes/"]),
                  "the zip holds apps/luwii/ and luwii/roms/ with an empty folder per console, "
                  "nothing else: %r" % names)
            check(z.read("apps/luwii/icon.png") == png(128, 48), "the files are copied as they are")
            check(z.testzip() is None, "the zip reads back without a CRC error")
        first = open(out, "rb").read()
        p = run(app, out, "--rom-folder", "gb", "--rom-folder", "nes")
        check(p.returncode == 0 and open(out, "rb").read() == first,
              "the same app gives the same bytes (reproducible)")

    # What stops it, each named.
    bad = [
        ("a missing icon", {"icon.png": None}, (), "icon.png: missing"),
        ("a missing source archive", {"luwii-source.tar.gz": None}, (), "luwii-source.tar.gz: missing"),
        ("an icon of the wrong size", {"icon.png": png(64, 64)}, (), "icon.png is 64x64"),
        ("an icon that is not a PNG", {"icon.png": b"GIF89a....................."}, (),
         "icon.png is not a PNG"),
        ("meta.xml's version not the program's",
         {"meta.xml": b"<app><version>0.0.1</version></app>"}, (), "meta.xml says version 0.0.1"),
        ("a file left from an older build", {"old-boot.dol": b"x"}, (), "not made by the build"),
        ("a SOURCE.txt with no commit", {"licenses/SOURCE.txt": b"Built outside git\n"}, (),
         "names no commit"),
        ("--release with uncommitted changes",
         {"licenses/SOURCE.txt": (COMMIT.strip() + " (with uncommitted changes or untracked files)\n"
                                  ).encode()}, ("--release",), "uncommitted"),
    ]
    for what, change, extra, expected in bad:
        make_app(app, **change)
        out = os.path.join(opts.out, "bad.zip")
        if os.path.exists(out):
            os.remove(out)
        p = run(app, out, *extra)
        check(p.returncode == 1 and expected in p.stderr and not os.path.exists(out),
              "%s stops it, saying '%s' (exit %d: %s)" % (what, expected, p.returncode, p.stderr.strip()))
    # The program with its symbols, in a second zip (--elf, #39).
    make_app(app)
    elf = os.path.join(opts.out, "luwii.elf")
    with open(elf, "wb") as f:
        f.write(b"\x7fELF" + b"\0" * 60)
    out, elf_out = os.path.join(opts.out, "elf-main.zip"), os.path.join(opts.out, "elf.zip")
    p = run(app, out, "--elf", elf, "--elf-out", elf_out)
    check(p.returncode == 0, "--elf writes both zips (%s)" % p.stderr.strip())
    if p.returncode == 0:
        with zipfile.ZipFile(elf_out) as z:
            names = sorted(z.namelist())
            check(names == ["README.txt", "licenses/LuWii-MIT.txt", "licenses/SOURCE.txt",
                            "luwii-source.tar.gz", "luwii.elf"],
                  "the -elf zip holds luwii.elf, its licenses, its source and a README: %r"
                  % names)
            check(z.read("luwii-source.tar.gz") == b"source", "the source is the app's")
            check(z.read("luwii.elf") == open(elf, "rb").read(), "luwii.elf is copied as it is")
            check(("luwii-%s-wii.zip" % VERSION).encode() in z.read("README.txt"),
                  "the README names the release zip with the source")
    with open(elf, "wb") as f:
        f.write(b"not an elf")
    for path in (out, elf_out):
        if os.path.exists(path):
            os.remove(path)
    p = run(app, out, "--elf", elf, "--elf-out", elf_out)
    check(p.returncode == 1 and "is not an ELF file" in p.stderr and not os.path.exists(out)
          and not os.path.exists(elf_out),
          "a file that is no ELF stops both zips (exit %d: %s)" % (p.returncode, p.stderr.strip()))
    p = run(app, out, "--elf", elf)
    check(p.returncode == 2, "--elf without --elf-out is refused (exit %d)" % p.returncode)
    for bad in ("../x", "Game Boy", "NES", ""):
        p = run(app, os.path.join(opts.out, "bad-folder.zip"), "--rom-folder", bad)
        check(p.returncode == 2 and not os.path.exists(os.path.join(opts.out, "bad-folder.zip")),
              "--rom-folder %r is refused (exit %d)" % (bad, p.returncode))

    # A core's license the Makefile requires (--require, #115).
    make_app(app)
    out = os.path.join(opts.out, "bad.zip")
    p = run(app, out, "--require", "licenses/FCEUmm-GPL-2.0.txt")
    check(p.returncode == 1 and "licenses/FCEUmm-GPL-2.0.txt: missing" in p.stderr
          and not os.path.exists(out),
          "a core's license missing (--require) stops it (exit %d: %s)"
          % (p.returncode, p.stderr.strip()))
    make_app(app, **{"licenses/FCEUmm-GPL-2.0.txt": b"GPL\n"})
    p = run(app, os.path.join(opts.out, "cores.zip"), "--require", "licenses/FCEUmm-GPL-2.0.txt")
    check(p.returncode == 0, "with the core's license there, --require passes (%s)" % p.stderr.strip())
    make_app(app, **{"licenses/SOURCE.txt": (COMMIT.strip() + " (with uncommitted changes)\n").encode()})
    p = run(app, os.path.join(opts.out, "dev.zip"))
    check(p.returncode == 0, "without --release, a build with uncommitted changes is zipped (local tests)")

    # tools/release-notes.py: one version's section, dated, for the Release.
    notes_tool = os.path.join(REPO, "tools", "release-notes.py")
    log = os.path.join(opts.out, "CHANGELOG.md")

    def notes(text, version):
        with open(log, "w", encoding="utf-8") as f:
            f.write(text)
        return subprocess.run([sys.executable, notes_tool, "--version", version, "--changelog", log],
                              capture_output=True, text=True)
    two = ("# Changelog\n\n## [0.2.0] - 2027-01-02\n\n- newer\n\n"
           "## [0.1.0] - 2026-12-07\n\n- first\n\n[0.1.0]: https://example/v0.1.0\n")
    p = notes(two, "0.1.0")
    check(p.returncode == 0 and "- first" in p.stdout and "newer" not in p.stdout
          and "https://example" not in p.stdout and "luwii-0.1.0-wii.zip" in p.stdout,
          "release-notes prints only its version's section, with the install line (%r)" % p.stdout)
    p = notes(two.replace("- first", "- first\n[note]: kept, not a link definition at the end"),
              "0.1.0")
    check(p.returncode == 0 and "[note]: kept" in p.stdout and "https://example" not in p.stdout,
          "release-notes removes only the link definitions at the end (%r)" % p.stdout)
    p = notes(two.replace("2026-12-07", "unreleased"), "0.1.0")
    check(p.returncode == 1 and "set its date" in p.stderr,
          "release-notes refuses a section still marked unreleased")
    p = notes(two, "0.3.0")
    check(p.returncode == 1 and "no section for 0.3.0" in p.stderr,
          "release-notes refuses a version the CHANGELOG does not have")
    real = open(os.path.join(REPO, "CHANGELOG.md"), encoding="utf-8").read()

    # The real files make-release would see.
    version = re.search(r'#define LW_VERSION "([^"]+)"',
                        open(os.path.join(REPO, "src/core/version.h")).read()).group(1)
    meta = open(os.path.join(REPO, "dist/wii/meta.xml"), encoding="utf-8").read()
    check(re.search(r"^## \[%s\] - " % re.escape(version), real, re.M) is not None,
          "CHANGELOG.md has a section for version %s" % version)
    check("<version>%s</version>" % version in meta,
          "dist/wii/meta.xml carries version %s (src/core/version.h)" % version)
    icon = open(os.path.join(REPO, "dist/wii/icon.png"), "rb").read(24)
    check(icon[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", icon[16:24]) == (128, 48),
          "dist/wii/icon.png is a 128x48 PNG")

    if failures:
        print("release: %d of %d checks failed" % (len(failures), checks))
        return 1
    print("release: all %d checks passed" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
