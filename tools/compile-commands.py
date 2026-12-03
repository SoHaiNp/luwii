#!/usr/bin/env python3
"""Writes compile_commands.json: for every C file, the exact compiler and
flags it is built with, so editors (VS Code C/C++, clangd) analyse each file
correctly without switching profiles.

Run by `make` (target compile_commands.json); by hand:

    tools/compile-commands.py [--out FILE] MAKE_TARGET...

- Linux files: from a dry run of the Makefile (`make -nB MAKE_TARGET...`), so
  the flags are the ones the build really uses.
- Wii files, with the host copy of devkitPro made by tools/setup-ide.sh
  (skipped if it is missing) and the libogc and portlibs include paths:
  - src/platform/wii: the Makefile's Wii compile (`make -nB core-wii`);
  - spikes/*/source: built by their own devkitPro Makefiles, which cannot be
    dry-run outside Docker (their .d files hold container paths); they get
    the same machine flags (-D, -m) with the devkitPro template's -g -O2 -Wall.

Python standard library only.
"""
import argparse
import glob
import json
import os
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WII_PLATFORM = "src/platform/wii/**/*.c"
WII_SPIKES = "spikes/*/source/**/*.c"
# -MMD/-MP write .d files: meaningless to an editor.
DROP = {"-MMD", "-MP"}


def dry_run(targets, extra=()):
    """Compile commands that `make -nB targets` would run: (args, source)."""
    env = {k: v for k, v in os.environ.items()
           if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    proc = subprocess.run(["make", "-nB", "--no-print-directory", *extra, *targets],
                          cwd=ROOT, env=env, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.exit(f"compile-commands: make -nB {' '.join(targets)} failed:\n{proc.stderr}")
    commands = []
    for line in proc.stdout.splitlines():
        try:
            args = shlex.split(line)
        except ValueError:
            continue
        if "-c" not in args or "-o" not in args:
            continue
        i = args.index("-c")
        if i + 1 >= len(args) or not args[i + 1].endswith((".c", ".cpp")):
            continue
        commands.append(([a for a in args if a not in DROP], args[i + 1]))
    return commands


def entry(args, source):
    return {"directory": ROOT, "file": os.path.join(ROOT, source), "arguments": args}


def wii_entries():
    platform = sorted(glob.glob(WII_PLATFORM, root_dir=ROOT, recursive=True))
    spikes = sorted(glob.glob(WII_SPIKES, root_dir=ROOT, recursive=True))
    sources = platform + spikes
    if not sources:
        return [], None
    dkp = os.path.realpath(os.environ.get(
        "LUWII_DEVKITPRO", os.path.expanduser("~/.local/share/luwii/devkitpro")))
    if not os.path.isfile(os.path.join(dkp, ".image-id")):
        return [], f"{len(sources)} Wii file(s) left out: run tools/setup-ide.sh first"
    commands = dry_run(["core-wii"], [f"DEVKITPPC={dkp}/devkitPPC"])
    if not commands:
        sys.exit("compile-commands: make -nB core-wii printed no compile command")
    template, _ = commands[0]
    i = template.index("-c")
    full = template[:i] + template[i + 4:]  # without "-c <src> -o <obj>"
    full[0] = os.path.realpath(os.path.join(ROOT, full[0]))
    machine = [full[0]] + [a for a in full[1:] if a.startswith(("-D", "-m"))]
    spike = machine + ["-g", "-O2", "-Wall"]
    includes = [f"-I{dkp}/{d}" for d in
                ("libogc/include", "portlibs/wii/include", "portlibs/ppc/include")]
    entries = []
    for source in sources:
        base = full if source in platform else spike
        local = [f"-I{os.path.join(ROOT, os.path.dirname(source))}"]
        entries.append(entry(base + includes + local + ["-c", source], source))
    return entries, None


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--out", default=os.path.join(ROOT, "compile_commands.json"))
    parser.add_argument("targets", nargs="+", help="Linux make targets to dry-run")
    opts = parser.parse_args()

    linux = {}
    for args, source in dry_run(opts.targets):
        linux.setdefault(source, args)  # one entry per file
    entries = [entry(args, source) for source, args in sorted(linux.items())]
    wii, note = wii_entries()
    entries += wii

    tmp = opts.out + ".tmp"
    with open(tmp, "w") as f:
        json.dump(entries, f, indent=2)
        f.write("\n")
    os.replace(tmp, opts.out)
    print(f"{os.path.relpath(opts.out, ROOT)}: {len(linux)} Linux and {len(wii)} Wii files"
          + (f" ({note})" if note else ""))


if __name__ == "__main__":
    main()
