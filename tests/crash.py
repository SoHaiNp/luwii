#!/usr/bin/env python3
"""The PC's crash report (#39): a planted null-pointer write gives a
readable report, which tools/symbolize.py turns into the right function
and line.

    tests/crash.py --runner build/linux/luwii-headless --out DIR \
        [--rom GAME --core CORE] [--sanitized]

The headless runner with --test-crash 10 writes to address 0 after frame
10 of a game (dmg-acid2 with Gambatte, or --rom and its --core for a
program without Gambatte). Checked:

  - it ends by SIGSEGV (the handler gives the signal back), and its stderr
    holds the report: the version, the platform, the core, what happened,
    address 0, the pc, the load address, the stack, the registers and the
    log's last lines (the game loaded);
  - symbolize.py names the planted line (lw_crash_posix_test, the line of
    crash_posix.c that says "the planted crash") and main as its caller.

Negative controls: without --test-crash there is no report; symbolize.py
refuses a program of another build (the SDL2 program's next to it), and
a file that is no report.

--sanitized (make SANITIZE=1): no handler of ours is installed, and the
sanitizers' own report must show instead (UBSan's null store, or ASan's).

Python standard library only (and addr2line).
"""
import argparse
import os
import re
import resource
import signal
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.join(ROOT, "tests", "roms", "dmg-acid2", "dmg-acid2.gb")
SYMBOLIZE = os.path.join(ROOT, "tools", "symbolize.py")
PLANTED = os.path.join(ROOT, "src", "platform", "common", "crash_posix.c")


def planted_line():
    with open(PLANTED) as f:
        for n, line in enumerate(f, 1):
            if "the planted crash" in line and "=" in line:
                return n
    raise SystemExit("crash: no planted line in crash_posix.c")


def run(runner, rom, *args):
    # No core file for the planted crash.
    return subprocess.run([runner, "--frames", "20", *args, rom], capture_output=True,
                          text=True, errors="replace", timeout=60,
                          preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CORE, (0, 0)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--runner", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--rom", default=ROM)
    ap.add_argument("--core", default="gambatte")
    ap.add_argument("--sanitized", action="store_true")
    opts = ap.parse_args()
    os.makedirs(opts.out, exist_ok=True)
    problems = []

    p = run(opts.runner, opts.rom, "--test-crash", "10")
    report = os.path.join(opts.out, "report.txt")
    with open(report, "w") as f:
        f.write(p.stderr)

    if opts.sanitized:
        if "LuWii stopped working" in p.stderr:
            problems.append("with the sanitizers, our handler wrote a report")
        # UBSan sees the null store first; ASan would see the fault.
        if p.returncode == 0 or not ("runtime error: store to null pointer" in p.stderr
                                     or "AddressSanitizer" in p.stderr):
            problems.append(f"with the sanitizers, no report of theirs (status {p.returncode})")
        return finish(problems, "the sanitizers report the planted crash themselves")

    if p.returncode != -signal.SIGSEGV:
        problems.append(f"--test-crash ended with {p.returncode}, not SIGSEGV")
    for want in ("LuWii stopped working", "\nversion: ", "\nbuild: ", "\nplatform: linux\n",
                 f"\ncore: {opts.core}\n", "\nwhat: SIGSEGV (a bad memory access)\n",
                 "\naddress: 0000000000000000\n", "\npc: ", "\nbase: ", "\nstack: ",
                 "\nregisters:\n", "  rip  ", "] I loaded ", "end of the report\n"):
        if want not in p.stderr:
            problems.append(f"the report has no {want.strip()!r}")

    s = subprocess.run([sys.executable, SYMBOLIZE, report, opts.runner], capture_output=True,
                       text=True)
    with open(os.path.join(opts.out, "symbolized.txt"), "w") as f:
        f.write(s.stdout + s.stderr)
    line = planted_line()
    pc = next((l for l in s.stdout.splitlines() if l.startswith("pc ")), "")
    if s.returncode != 0:
        problems.append(f"symbolize.py failed: {s.stderr.strip()}")
    elif not re.search(rf"\blw_crash_posix_test\s+src/platform/common/crash_posix\.c:{line}\b",
                       pc):
        problems.append(f"symbolize.py's pc is not crash_posix.c:{line}: {pc!r}")
    elif not re.search(r"^#1 \S+\s+main\s+src/platform/headless/main\.c:\d+", s.stdout, re.M):
        problems.append("symbolize.py's first caller is not the runner's main")

    # Negative controls.
    p = run(opts.runner, opts.rom)
    if p.returncode != 0 or "LuWii stopped working" in p.stderr:
        problems.append(f"without --test-crash: status {p.returncode} or a report")
    other = os.path.join(os.path.dirname(opts.runner),
                         os.path.basename(opts.runner).replace("-headless", "-sdl2"))
    if os.path.exists(other):
        s = subprocess.run([sys.executable, SYMBOLIZE, report, other], capture_output=True,
                           text=True)
        if s.returncode != 1 or "give the .elf of the report's build" not in s.stderr:
            problems.append("symbolize.py took a program of another build")
    else:
        problems.append(f"no {other} for the wrong-build control")
    s = subprocess.run([sys.executable, SYMBOLIZE, PLANTED, opts.runner], capture_output=True,
                       text=True)
    if s.returncode != 1:
        problems.append("symbolize.py took a file that is no report")
    return finish(problems, f"the planted crash reported and found at crash_posix.c:{line}; "
                            "no report without it; a wrong build refused")


def finish(problems, ok):
    for p in problems:
        print(f"crash: {p}")
    if problems:
        return 1
    print(f"crash: ok ({ok})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
