#!/usr/bin/env python3
"""Print one version's notes from CHANGELOG.md, for its GitHub Release (#82).

    tools/release-notes.py --version 0.1.0 [--changelog CHANGELOG.md]

The section is everything between `## [0.1.0] - <date>` and the next `## `
heading. It must carry a date (YYYY-MM-DD): a section still marked
"unreleased" stops the release, so the date is set on purpose, before the
tag. A short line about the zip is added at the top.

Exit status: 0 printed, 1 no such section or no date. Standard library only.
"""
import argparse
import re
import sys

INSTALL = ("**Install:** unpack `luwii-{v}-wii.zip` at the root of the SD card (or a USB "
           "drive), put your Game Boy games in `luwii/roms/`, and start LuWii from the "
           "Homebrew Channel. The full guide is in the README.\n\n")


def section(text, version):
    m = re.search(r"^## \[%s\] - (.*)$" % re.escape(version), text, re.M)
    if not m:
        return None, None
    rest = text[m.end():]
    end = re.search(r"^## ", rest, re.M)
    body = rest[:end.start()] if end else rest
    body = re.sub(r"^\[[^\]]+\]: .*$", "", body, flags=re.M)  # link definitions
    return m.group(1).strip(), body.strip() + "\n"


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--changelog", default="CHANGELOG.md")
    args = ap.parse_args(argv)
    date, body = section(open(args.changelog, encoding="utf-8").read(), args.version)
    if body is None:
        print("release-notes: CHANGELOG has no section for %s" % args.version, file=sys.stderr)
        return 1
    if not re.fullmatch(r"\d{4}-\d{2}-\d{2}", date):
        print("release-notes: %s is marked '%s' in the CHANGELOG: set its date (YYYY-MM-DD) "
              "before tagging" % (args.version, date), file=sys.stderr)
        return 1
    sys.stdout.write(INSTALL.format(v=args.version) + body)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
