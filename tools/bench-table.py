#!/usr/bin/env python3
"""The benchmark bench's reports (#18, docs/benchmark.md) as one table.

    tools/bench-table.py <report or folder>...

Each report is a luwii/bench/<core>-<game>-<n>.txt written by --bench on
the console; a folder means every .txt in it. Prints a Markdown table, a
row per report, sorted by game, then core, then file: the pass (average,
median, p99, worst), the core's average, the passes over the TV's budget,
the frames and buttons, and the build, so that runs of different builds
or cores on the same game sit together. Reports that do not parse are
named on stderr, and the exit status is 1.

Python standard library only.
"""
import os
import sys

ROWS = ("core", "picture", "sound", "pass")


def read_report(path):
    """The report's "name: value" lines and its table (part -> [average,
    median, p99, worst] in ms, as text); None if it is not a report."""
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    if not lines or not lines[0].startswith("LuWii benchmark"):
        return None
    fields, table = {}, {}
    for line in lines[1:]:
        words = line.split()
        if len(words) == 5 and words[0] in ROWS:
            table[words[0]] = words[1:]
        elif ": " in line:
            key, value = line.split(": ", 1)
            fields[key] = value
    if sorted(table) != sorted(ROWS) or "frames" not in fields:
        return None
    return fields, table


def reports(args):
    for arg in args:
        if os.path.isdir(arg):
            for name in sorted(os.listdir(arg)):
                if name.endswith(".txt"):
                    yield os.path.join(arg, name)
        else:
            yield arg


def main():
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help"):
        print(__doc__.strip())
        return 0 if len(sys.argv) > 1 else 2
    rows, bad = [], []
    for path in reports(sys.argv[1:]):
        try:
            report = read_report(path)
        except OSError as e:
            report = None
            print(f"bench-table: {path}: {e.strerror}", file=sys.stderr)
        if report is None:
            bad.append(path)
            continue
        fields, table = report
        rows.append((fields.get("game", "?"), fields.get("core", "?"), os.path.basename(path),
                     fields, table))
    if bad:
        for path in bad:
            print(f"bench-table: not a benchmark report: {path}", file=sys.stderr)
    if not rows:
        print("bench-table: no reports", file=sys.stderr)
        return 1
    rows.sort(key=lambda r: (r[0].lower(), r[1].lower(), r[2]))
    print("| game | core | pass avg | median | p99 | worst | core avg | over budget | frames "
          "| input | build | file |")
    print("|---|---|--:|--:|--:|--:|--:|--:|--:|---|---|---|")
    for game, core, name, fields, table in rows:
        p = table["pass"]
        print(f"| {game} | {core} | {p[0]} | {p[1]} | {p[2]} | {p[3]} | {table['core'][0]} "
              f"| {fields.get('passes over budget', '?')} | {fields['frames']} "
              f"| {fields.get('input', '?')} | {fields.get('build', '?')} | {name} |")
    budgets = sorted({f"{r[3].get('budget', '?')} at {r[3].get('tv refresh', '?')}"
                      for r in rows})
    print(f"\nTimes in ms. The budget is one refresh of the TV: {'; '.join(budgets)}.")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
