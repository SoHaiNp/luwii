#!/usr/bin/env python3
"""Battery saves on Linux (#30), with the counter ROM of tests/battery_rom.py
(MBC3 with a clock: both a .srm and a .rtc):

  - each run adds one to the counter: the save is loaded and written;
  - the clock is kept: a .rtc set by hand is what the next run starts with
    and writes back (not the time of that run);
  - a Reset (the HOME menu's) keeps the clock, as a cartridge's battery
    does: Gambatte's own reset sets it to zero (found on a real Wii, #80);
  - without --save-dir, the headless runner writes nothing;
  - a .srm of another size is kept aside (.srm.kept), untouched, and the
    game starts afresh;
  - an unfinished write: .srm and a cut .srm.tmp -> the .srm is used, the
    .tmp deleted; a whole .srm.tmp alone -> it becomes the .srm;
  - a .srm that cannot be read (a folder in its place) is never written
    over, and the run says so;
  - the SDL2 program writes next to the ROM by default, and in --save-dir
    when given;
  - a game in a .zip (#81): its saves are named after the zip (counter.zip:
    counter.srm, counter.rtc), as RetroArch names them, so the same game
    loose (counter.gb) goes on with them, and back.

The policy (when to write while the game runs) is unit tested in
tests/unit/test_battery.c; the Wii's writer thread in tests/dolphin.py.

    python3 tests/battery.py --runner build/linux/luwii-headless-gambatte \\
        --sdl2 build/linux/luwii-sdl2-gambatte --out build/test-output/battery

Python standard library only.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import time
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battery_rom  # noqa: E402

FRAMES = 30
DAY = 24 * 3600


def run(cmd, env=None):
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=60,
                          env=dict(os.environ, **(env or {})))
    return proc.returncode, proc.stderr


def headless(runner, rom, save_dir=None, extra=()):
    cmd = [runner, "--frames", str(FRAMES)] + list(extra)
    if save_dir:
        cmd += ["--save-dir", save_dir]
    return run(cmd + [rom])


def read(path):
    with open(path, "rb") as f:
        return f.read()


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)


def count_in(path):
    return battery_rom.counter(read(path)) if os.path.isfile(path) else None


def fresh(tmp, name):
    """An empty folder with the counter ROM; returns (folder, rom, srm, rtc)."""
    d = os.path.join(tmp, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    rom = os.path.join(d, "counter.gb")
    write(rom, battery_rom.make_rom())
    return d, rom, os.path.join(d, "counter.srm"), os.path.join(d, "counter.rtc")


def case_counter(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "counter")
    problems = []
    for n in (1, 2, 3):
        code, err = headless(runner, rom, d)
        if code != 0:
            return [f"run {n} failed ({code}):\n{err}"]
        if count_in(srm) != n:
            problems.append(f"after run {n} the counter is {count_in(srm)}")
    if not os.path.isfile(rtc) or len(read(rtc)) != 8:
        problems.append("no 8-byte .rtc (Gambatte's clock: a 64-bit time)")
    else:
        t = struct.unpack("<Q", read(rtc))[0]
        if abs(t - time.time()) > DAY:
            problems.append(f"the .rtc holds {t}, not near now ({int(time.time())})")
    leftovers = sorted(set(os.listdir(d)) - {"counter.gb", "counter.srm", "counter.rtc"})
    if leftovers:
        problems.append(f"files left over: {leftovers}")
    return problems or "three runs: the counter went 1, 2, 3; .srm and .rtc, nothing else"


def case_clock(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "clock")
    old = int(time.time()) - 1000 * DAY
    write(rtc, struct.pack("<Q", old))
    code, err = headless(runner, rom, d)
    if code != 0:
        return [f"the run failed ({code}):\n{err}"]
    got = struct.unpack("<Q", read(rtc))[0]
    if got != old:
        return [f"the .rtc holds {got}, not the {old} set before the run: the clock was "
                "not loaded (or not kept)"]
    if "loaded " not in err or "counter.rtc (8 bytes)" not in err:
        return ["no 'loaded ...counter.rtc' line"]
    return "a clock set 1000 days back is loaded and kept"


def case_no_dir(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "no-dir")
    code, err = headless(runner, rom)
    if code != 0:
        return [f"the run failed ({code}):\n{err}"]
    if os.listdir(d) != ["counter.gb"]:
        return [f"the headless runner wrote without --save-dir: {os.listdir(d)}"]
    if "no save directory" not in err:
        return ["no 'no save directory' line"]
    return "without --save-dir, nothing written"


def case_wrong_size(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "wrong-size")
    odd = bytes(range(100))
    write(srm, odd)
    code, err = headless(runner, rom, d)
    if code != 0:
        return [f"the run failed ({code}):\n{err}"]
    problems = []
    kept = srm + ".kept"
    if not os.path.isfile(kept) or read(kept) != odd:
        problems.append("the 100-byte .srm was not kept aside untouched as .srm.kept")
    if count_in(srm) != 1:
        problems.append(f"the new .srm counter is {count_in(srm)}, expected 1 (a fresh start)")
    if "has 100 bytes, the game 8192: kept aside as" not in err:
        problems.append("no warning about the size")
    return problems or "a .srm of 100 bytes kept aside as .srm.kept; the game started afresh"


def case_unfinished(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "unfinished")
    five = bytearray(battery_rom.SAVE_RAM_SIZE)
    five[0:3] = b"\x05LW"
    nine = bytearray(five)
    nine[0] = 9
    problems = []
    # Stopped while writing the .tmp: the .srm stands.
    write(srm, five)
    write(srm + ".tmp", b"cut short")
    code, err = headless(runner, rom, d)
    if code != 0:
        return [f"the run failed ({code}):\n{err}"]
    if count_in(srm) != 6:
        problems.append(f".srm and a cut .tmp: counter {count_in(srm)}, expected 6")
    if os.path.exists(srm + ".tmp"):
        problems.append("the cut .tmp is still there")
    # Stopped between the delete and the rename (the Wii's order): the
    # whole .tmp becomes the save.
    os.remove(srm)
    write(srm + ".tmp", nine)
    code, err = headless(runner, rom, d)
    if code != 0:
        return [f"the second run failed ({code}):\n{err}"]
    if count_in(srm) != 10:
        problems.append(f"a whole .tmp alone: counter {count_in(srm)}, expected 10")
    if "recovered from" not in err:
        problems.append("no 'recovered from' line")
    return problems or "a cut .tmp dropped (5 -> 6); a whole .tmp alone recovered (9 -> 10)"


def case_unreadable(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "unreadable")
    os.makedirs(srm)
    code, err = headless(runner, rom, d)
    problems = []
    if code != 0:
        problems.append(f"the run failed ({code}): the game should still run")
    if not os.path.isdir(srm) or os.path.exists(srm + ".tmp"):
        problems.append("something was written in place of the unreadable .srm")
    if "will not be saved this time" not in err:
        problems.append("no 'will not be saved this time' line")
    return problems or "an unreadable .srm left alone; the game ran without saving it"


def case_sdl2(runner, sdl2, tmp):
    if not sdl2:
        return "skipped (no --sdl2)"
    env = {"SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"}
    base = [sdl2, "--fast", "--frames", str(FRAMES), "--no-audio", "--no-achievements"]
    d, rom, srm, rtc = fresh(tmp, "sdl2")
    code, err = run(base + [rom], env)
    problems = []
    if code != 0:
        return [f"the SDL2 program failed ({code}):\n{err}"]
    if count_in(srm) != 1:
        problems.append(f"no save next to the ROM (counter {count_in(srm)})")
    other = os.path.join(tmp, "sdl2-saves")
    shutil.rmtree(other, ignore_errors=True)
    os.makedirs(other)
    code, err = run(base + ["--save-dir", other, rom], env)
    if code != 0:
        return [f"the SDL2 program failed with --save-dir ({code}):\n{err}"]
    if count_in(os.path.join(other, "counter.srm")) != 1:
        problems.append("no save in --save-dir")
    if count_in(srm) != 1:
        problems.append("with --save-dir, the save next to the ROM changed")
    return problems or "next to the ROM by default, in --save-dir when given"


def case_reset_clock(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "reset-clock")
    old = int(time.time()) - 1000 * DAY
    write(rtc, struct.pack("<Q", old))
    code, err = headless(runner, rom, d, ["--test-reset-frame", str(FRAMES // 2)])
    if code != 0:
        return [f"the run failed ({code}):\n{err}"]
    if "game reset at frame" not in err:
        return ["no 'game reset at frame' line: the Reset did not happen"]
    got = struct.unpack("<Q", read(rtc))[0]
    if got != old:
        return [f"after a Reset the .rtc holds {got} ({(got - old) // DAY} days later), not the "
                f"{old} set before the run: the Reset moved the game's clock"]
    return "a Reset keeps a clock set 1000 days back"


def case_zip(runner, sdl2, tmp):
    d, rom, srm, rtc = fresh(tmp, "zip")
    zipped = os.path.join(d, "counter.zip")
    with zipfile.ZipFile(zipped, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "The counter ROM, zipped by tests/battery.py.\n")
        z.write(rom, "inside.gb")  # another name inside: the zip's is the save's
    loose = os.path.join(tmp, "zip-loose.gb")
    os.replace(rom, loose)
    problems = []
    code, err = headless(runner, zipped, d)
    if code != 0:
        return [f"the zipped game failed ({code}):\n{err}"]
    if count_in(srm) != 1 or not os.path.isfile(rtc):
        problems.append(f"no counter.srm (counter {count_in(srm)}) or counter.rtc after the zipped "
                        f"game: {sorted(os.listdir(d))}")
    os.replace(loose, os.path.join(d, "counter.gb"))
    code, err = headless(runner, os.path.join(d, "counter.gb"), d)
    if code != 0 or count_in(srm) != 2:
        problems.append(f"the loose game did not go on with the zip's save (exit {code}, "
                        f"counter {count_in(srm)})")
    code, err = headless(runner, zipped, d)
    if code != 0 or count_in(srm) != 3:
        problems.append(f"the zipped game did not go on with the loose game's save (exit {code}, "
                        f"counter {count_in(srm)})")
    leftovers = sorted(set(os.listdir(d)) - {"counter.gb", "counter.zip", "counter.srm",
                                             "counter.rtc"})
    if leftovers:
        problems.append(f"files left over: {leftovers}")
    return problems or "counter.zip saves to counter.srm/.rtc, shared with counter.gb (1, 2, 3)"


CASES = [case_counter, case_clock, case_reset_clock, case_no_dir, case_wrong_size, case_unfinished,
         case_unreadable, case_sdl2, case_zip]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--runner", required=True, help="build/linux/luwii-headless-gambatte")
    ap.add_argument("--sdl2", help="build/linux/luwii-sdl2-gambatte")
    ap.add_argument("--out", required=True, help="a folder for the test's files")
    opts = ap.parse_args()
    os.makedirs(opts.out, exist_ok=True)
    failed = 0
    for case in CASES:
        name = case.__name__[len("case_"):].replace("_", "-")
        result = case(opts.runner, opts.sdl2, opts.out)
        if isinstance(result, str):
            print(f"PASS battery {name}: {result}")
        else:
            failed += 1
            print(f"FAIL battery {name}:")
            for p in result:
                print("  - " + p)
    print(f"battery: {len(CASES) - failed}/{len(CASES)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
