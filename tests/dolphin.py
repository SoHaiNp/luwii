#!/usr/bin/env python3
"""Runs the Wii program in Dolphin (the Flatpak) and checks it against the PC
and the acid2 references:

  - the same frame: the hash of frame 300 equals the headless runner's on
    Linux (core, frontend and byte order on a big-endian machine);
  - the picture: the GPU framebuffer (read back by the program) holds the
    game at the core's shape on the Wii's pixels (#106: 528x432 for the
    Game Boy's square pixels, 3 lines per line, 3.3 columns per pixel),
    centred on black, every Game Boy pixel one colour wherever it fills a
    whole Wii pixel, equal to the acid2 reference; at the width before
    #106 (480) it must fail; and what the TV gets (the XFB, back to RGB)
    has the same colours in the middle of each game pixel, so the copy to
    the TV framebuffer is in place too;
  - the scalers (#106, --test-scaler): linear and sharp draw the same
    place, the same colours wherever a game pixel's neighbours across are
    its colour, blended colours where two meet (nearest has none), and each
    game line's screen lines alike (no two lines blended);
  - the log: no warning or error from LuWii, the log file on the SD card
    written, a refresh for every frame;
  - with no game on the card, the program says so and exits;
  - achievements (#57): with an account file on the card and the fake
    RetroAchievements server of tests/cheevos_live.py (invented
    achievements for dmg-acid2), the program logs in over the network,
    identifies the game, earns the two achievements whose conditions hold
    (one reads 16- and 32-bit values in the Game Boy's little-endian order:
    a byte-order bug on the big-endian Wii would lose it, and its swapped
    twin would fire) and sends them with our Wii User-Agent; the unlock's
    popup is in the framebuffer, pixel for pixel as test_osd draws it
    (tests/osd/unlock-test-640x480.ppm), and no secret is in the logs.
    Without an account (the acid2 cases), the network never starts and no
    popup shows;
  - a missed refresh (#67): with one frame made slow on purpose
    (--test-slow-frame), the log has one line for it, at that frame, with
    the time in the core's part, and the same count as the exit summary;
  - a controller dropout (#75): Wii Remote 1 made unreadable for a few
    polls (--test-pad-dropout), shorter than a disconnection: one line for
    it, the exit summary counting it; then the Wii closing its link
    (--test-pad-disconnect): the reason and the disconnection logged, no
    dropout for it; the link's status round trips timed, none slow; and in
    the normal runs, no dropout;
  - the health overlay (#13): with --overlay, its panel in the framebuffer
    (top left: gold border, dark panel, white text), and with
    --test-health-log the health line in the log every 2 s (FPS near
    59.94, no missed refresh, memory);
  - a slow card (#73): with every sync of the log made slow on purpose
    (--test-slow-card), the game misses no refresh (the log is written by a
    thread of its own), and the log on the card is whole;
  - battery saves (#30), with the counter ROM of tests/battery_rom.py (save
    RAM and a clock), twice on the same card: first cut off by a power cut
    (--test-power-cut), the card slow on purpose: the save written while
    the game ran, on the save writer's thread, is on the card (counter 1)
    and no refresh was missed, in luwii/saves/gb/gambatte (#109); then a
    normal run, with both files put back where v0.1.0 kept them
    (luwii/saves): they move to the core's folder (logged), another game's
    save there stays untouched, the counter goes to 2, written at exit, and
    a clock set by hand on the card (in the Wii's big-endian order) is
    loaded and kept. Negative control: a third run
    with the same slow card but the save written by the game's thread
    (--test-save-no-thread) must miss refreshes;
  - a big achievement set (#87): the fake server's big made-up set
    (hundreds of achievements, leaderboards, a long rich presence script)
    is built on the loader thread: no refresh missed, the two achievements
    that hold still earned. Negative control: the same set built on the
    game's thread (--test-set-inline) must miss refreshes (its time is the
    baseline measurement). Then a loader made slow on purpose
    (--test-slow-set, a busy wait longer than the run): the game misses no
    refresh while it works, and the exit waits for it and ends cleanly;
  - the game list (#78), started with no game, three Game Boy games and
    a NES one on the card, the last one picked written in v0.1.0's
    last-game.dat: the consoles screen comes first, pixel for pixel
    test_console_list's (tests/osd/consoles-640x480.ppm), the A held at
    start (as from the Homebrew Channel) picks nothing there; the Game Boy
    list starts on that game, its screen pixel for pixel test_game_list's
    (tests/osd/list-640x480.ppm), a press moves it, and the game picked
    runs, its picture as in the dmg-acid2 case (the GPU started by the
    list, then the game's texture), and is remembered in
    last-game/gb.dat and last-console.dat (#115). A second run with 20
    games and no last game starts on the first and takes, in the
    carousel (#16), right, right, down (ten games), left, up (ten): any
    key that did nothing would pick another game. A ROM in args.txt starts directly, without the screens,
    and writes no last game. With no game on the card, the error screen
    says "No game found" as before, the consoles screen never shown.
  - the covers (#16): the game list in the carousel with a .cmp cover
    (made by tools/covers.py's encoder), a player's .png and a game
    without one; where the screen is opaque, pixel for pixel
    test_game_list's covers-dolphin-640x480.ppm; the middle cover, drawn
    1:1, exactly the texels tests/covers.py's independent GX reading gives
    (a negative control: not the picture before CMPR); the .png's side
    cover its colour dimmed by the screen's alpha.
  - the consoles (#115): consoles -> NES -> its game -> Quit game -> the
    NES list -> HOME -> the consoles, on the NES -> Game Boy -> its game,
    each step in the log in order, each game in its core, and each
    console's last game and the last console written. A second run with
    no NES game and last-console.dat naming the NES: it starts on the Game
    Boy, picking the NES says why and opens nothing, and HOME on the
    consoles leaves the program. A third with a NES game, last-console.dat
    naming the NES and both last-game/gb.dat and v0.1.0's last-game.dat:
    it starts on the NES, and the Game Boy list on its own record's game.
  - a folder per console (#113): games in luwii/roms/gb, in a NES folder
    set in settings.cfg and in luwii/roms; a name in two listed once, from
    the console's folder; another console's games left out of a console's
    folder; luwii/roms/nes not read once a NES folder is set; each game
    opened from its folder. Then a NES folder that cannot be read: its card
    says so, pixel for pixel test_console_list's
    consoles-problem-640x480.ppm, and the NES games of luwii/roms still
    play.
  - the HOME menu (#79), opened by --test-menu after frame 30: over the
    paused game, pixel for pixel test_menu's
    (tests/osd/menu-dmg-acid2-640x480.ppm) where opaque and the game
    dimmed elsewhere; after Resume (by HOME), the game's picture as
    without it. Reset restarts the game (the counter ROM counts a second
    boot). Quit game writes the battery save, goes back to the list, and
    the next game picked runs, its achievements loaded with the same login
    (the fake server).
  - save states (#103), through the HOME menu, three times: Save state
    (slot 1) after frame 30, Reset after frame 90, Load state after frame
    150. The counter ROM's battery save at exit counts one boot (the
    state's), not the Reset's second; the state is RetroArch's format and
    its picture a PNG of the game's size, in luwii/states/gb/gambatte/;
    the slot box's screenshot after the save is kept.
  - games in .zip files (#81), through the game list: a zip with no game
    in it, picked, says so on the error screen (waiting as for a player,
    --test-error-home: closed by a HOME still held when the list comes
    back, which must not leave the list) and the list comes back, on the
    last game that loaded (the broken zip is not remembered); then
    dmg-acid2 zipped (deflate, a readme first in the zip) is picked and
    runs, drawn by the GPU again after the error's text screen, its
    framebuffer the same as the dmg-acid2 case's, and is remembered.
  - network retries (#92): the first bring-up made to fail
    (--test-net-fail), the first request for the game's set dropped by the
    fake server; the Achievements screen says "Login failed: trying again"
    (tests/osd/account-retrying-dmg-acid2-640x480.ppm), then the network,
    the login and the set come with the retries, mid-game, and the unlocks
    reach the server.
  - the benchmark bench (#18): --bench runs dmg-acid2 300 frames without
    waiting for the TV, with a button script (which acid2 ignores), and its
    last frame is Linux's; the report in luwii/bench/
    names the build (the commit), the game's size and CRC32, the script,
    the TV's budget and the memory, and its table holds together (the
    parts inside the pass, median <= p99 <= worst); a second run takes the
    next number. Negative control: a bad --bench-keys is refused, with no
    report.

Every run, any case: Dolphin's log must have no invalid memory access by
the program ("Invalid read from ...", logged instead of a dialog: see
tools/run-dolphin.sh). One is known and only noted: a read after the
program's last log line, in libogc's last reset pass (__call_resetfuncs),
with Dolphin's JIT at one exact moment; it cannot happen on a real Wii
(#84). Positive control: a read of address 0 in the middle of a game
(--test-null-read) must fail the check.

Negative controls show the picture checks can fail: one changed pixel in
the framebuffer, the TV picture compared one block off, and a changed
popup reference.

Dolphin runs with a profile of its own, inside the Flatpak's folder
(~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-test): its virtual SD card
is emptied for each case, so nothing of the development profile (or of
yours) is touched. Not part of `make test` (it needs Dolphin and takes several
minutes): run it with `make test-dolphin`, or

    python3 tests/dolphin.py --dol build/wii/luwii.dol \\
        --runner build/linux/luwii-headless --out build/test-output/dolphin

Python standard library only.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
import zipfile
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tests"))
import acid2  # noqa: E402  (read_ppm, read_png, find_shaped, shrink, compare)
import battery_rom  # noqa: E402  (the counter ROM, #30)
import cheevos_live  # noqa: E402  (the fake RetroAchievements server)
import nes_rom  # noqa: E402  (a NES game of ours, #15)
from http.server import ThreadingHTTPServer  # noqa: E402

APP = "org.DolphinEmu.dolphin-emu"
PROFILE = os.path.expanduser(f"~/.var/app/{APP}/data/luwii-test")
FRAMES = 300
DOLPHIN_SECONDS = 120
TV_TOLERANCE = 12  # per channel: YUV 4:2:2 and back loses a little
FILL_RANGE = (0.5, 1.5)  # of the target, at the end (measured: 1.19 and 1.23); gross errors only
OUR_MODULES = ("wii", "gx", "aud", "pad", "fe", "ra", "net", "http", "pace", "save", "list",
               "home", "zip", "cli")
POWER_CUT_FRAMES = 480  # 8 s: past the first 5 s sync
SLOW_FRAME, SLOW_MS = 60, 40  # main.c's SLOW_FRAME; 40 ms: 2 or 3 refreshes missed
DROPOUT_POLLS = 12  # 200 ms: below input.c's half second, so no disconnection
SLOW_CARD_FRAMES, SLOW_CARD_MS = 660, 300  # 11 s: a slow sync at the start, then every 5 s
BATTERY_CUT_FRAMES, BATTERY_FRAMES, BATTERY_SLOW_MS = 420, 120, 300  # 7 s, then 2 s
ACH_FRAMES = 240  # 4 s: the unlock (after 60 frames) shows from ~1 s for 4 s
WII_UA_RE = re.compile(r"^LuWii/\d+\.\d+\.\d+ \(Wii\) gambatte_libretro/[A-Za-z0-9._-]+ "
                       r"rcheevos/\d+\.\d+(\.\d+)?$")
POPUP_LEFT, POPUP_BOTTOM, POPUP_H = 40, 32, 66  # core/osd.h on 640x480
# Not 60: with 60, the run that picks cgb-acid2.gbc at once ends in a fault
# after the last log line, at one exact moment, with Dolphin's JIT only (the
# interpreter, and 59 or 61 frames, are clean): #84's Dolphin defect.
LIST_FRAMES = 90
LIST_SHOT_FRAMES = 240  # the achievements case's: the picture still by then
# The game-list case's first run: not 240 since the details (#16) added a
# press: with 240, it ends in writes inside memset after the last log line,
# with Dolphin's JIT only (the interpreter, 239 and 241 are clean): #84 again.
GAME_LIST_FRAMES = 241
LIST_LAST_BYTES = 256  # list.c's LAST_BYTES: the name, NUL-padded
LIST_CONSOLE_BYTES = 32  # list.c's CONSOLE_BYTES: the console's system, NUL-padded
MENU_FRAMES = 90
MENU_FRAME = 30  # main.c's MENU_TEST_FRAME
MENU_DIM = (36, 36, 36)  # test_menu's dimming over its grey stand-in (0x80)
MENU_DIM_ALPHA = 0xB8  # core/menu.c's DIM
MENU_TOLERANCE = 2  # per channel: the GPU's blending rounds its own way
WII_PIXEL = 10 / 11  # a Wii pixel's width over its height on a 4:3 TV (480i, #106)

# tests/acid2.py's two matching cases, with its core options. The TV check
# is for the grey one only: 4:2:2 shares colour between pixel pairs.
CASES = [dict(c, tv=c["name"] == "dmg-acid2",
              options=dict(acid2.COMMON_OPTIONS, **c["options"]))
         for c in acid2.CASES if c["name"] in ("dmg-acid2", "cgb-acid2")]


def sd_image():
    """Dolphin's virtual SD card image, made from the sd folder at start and
    written back to it at a normal stop (not when Dolphin is interrupted)."""
    return os.path.join(PROFILE, "user", "Load", "WiiSD.raw")


# Gambatte's battery saves on the card, under luwii/ (#109: a folder per
# console and core); v0.1.0 kept them all in luwii/saves.
SAVES = os.path.join("saves", "gb", "gambatte")
SAVES_LOG = "sd:/luwii/saves/gb/gambatte"


def fresh_card():
    """The test profile's SD card, empty, with luwii/roms; returns luwii/.
    The old image goes too: after an interrupted run Dolphin would reuse it
    instead of the folder."""
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    sd = os.path.join(PROFILE, "sd")
    if os.path.realpath(sd).startswith(os.path.realpath(PROFILE) + os.sep) and os.path.isdir(sd):
        shutil.rmtree(sd)
    base = os.path.join(sd, "luwii")
    os.makedirs(os.path.join(base, "roms"))
    return base


# Invalid memory accesses seen in the runs of the case being run (see
# invalid_accesses); main() moves them into the case's result.
RUN_ACCESSES = {"problems": [], "known": []}
# Dolphin's panic text, logged as a MASTER warning; English is asked for
# (tools/run-dolphin.sh), the address and PC are matched in any language.
INVALID_RE = re.compile(r"W\[MASTER\]: .*?(0x[0-9a-f]{8}), PC = (0x[0-9a-f]{8})")
# libogc's last reset pass, where the known exit fault of #84 lands.
KNOWN_EXIT_FAULT_FN = "__call_resetfuncs"


def elf_function(elf, name):
    """(start, end) of a function in a 32-bit big-endian ELF's symbol
    table, or None."""
    with open(elf, "rb") as f:
        data = f.read()
    if data[:6] != b"\x7fELF\x01\x02":
        return None
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", data, 0x2e)
    sections = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    for sh in sections:
        if sh[1] != 2:  # SHT_SYMTAB
            continue
        strtab = sections[sh[6]]  # sh_link
        for off in range(sh[4], sh[4] + sh[5], 16):
            st_name, value, size = struct.unpack_from(">III", data, off)
            start = strtab[4] + st_name
            if data[start:data.index(b"\0", start)] == name.encode():
                return value, value + size
    return None


def dolphin_log():
    return os.path.join(PROFILE, "user", "Logs", "dolphin.log")


def access_kind(line):
    if re.search(r"Invalid read|Leitura inv", line):
        return "read"
    if re.search(r"Invalid write|Escrita inv", line):
        return "write"
    return "access"


def invalid_accesses(dol):
    """Sorts the last run's invalid memory accesses (Dolphin's full log)
    into RUN_ACCESSES: the known exit fault of #84 (a read after the
    program's last log line, in libogc's last reset pass; a power cut has no
    'exit:' line, so the last line is the anchor) or a problem."""
    path = dolphin_log()
    if not os.path.isfile(path):
        RUN_ACCESSES["problems"].append("Dolphin wrote no log: invalid accesses not checked")
        return
    lines = open(path, errors="replace").read().splitlines()
    last = max((i for i, l in enumerate(lines) if "OSREPORT" in l), default=None)
    elf = os.path.splitext(dol)[0] + ".elf"
    fn = elf_function(elf, KNOWN_EXIT_FAULT_FN) if os.path.isfile(elf) else None
    for i, line in enumerate(lines):
        m = INVALID_RE.search(line)
        if not m:
            continue
        kind = access_kind(line)
        what = f"invalid {kind} of {m.group(1)} at PC {m.group(2)}"
        pc = int(m.group(2), 16)
        after = last is not None and i > last
        if after and kind == "read" and fn and fn[0] <= pc < fn[1]:
            RUN_ACCESSES["known"].append(what)
        else:
            where = "after the program's last log line" if after else "while the program logged"
            RUN_ACCESSES["problems"].append(f"Dolphin: {what}, {where}"
                                            + ("" if fn else f" (no {KNOWN_EXIT_FAULT_FN} in {elf})"))


def run_dolphin(dol, seconds=DOLPHIN_SECONDS, mmu=False):
    env = dict(os.environ, LUWII_DOLPHIN_PROFILE=PROFILE, LUWII_DOLPHIN_MMU="1" if mmu else "0")
    if os.path.exists(dolphin_log()):
        os.remove(dolphin_log())  # never the last run's accesses
    proc = subprocess.run([os.path.join(REPO, "tools", "run-dolphin.sh"), dol, str(seconds)],
                          capture_output=True, text=True, env=env, timeout=seconds + 60)
    out = proc.stdout
    log = out.split("== program log (OSREPORT)\n", 1)[-1].split("== Dolphin warnings", 1)[0]
    invalid_accesses(dol)
    return proc, log


def option_args(options):
    return [w for k, v in options.items() for w in ("--option", f"{k}={v}")]


def headless_hash(runner, rom, options):
    proc = subprocess.run([runner, "--frames", str(FRAMES)] + option_args(options) + [rom],
                          capture_output=True, text=True, timeout=120)
    lines = proc.stdout.strip().splitlines()
    if proc.returncode != 0 or not lines:
        raise RuntimeError(f"headless runner failed: {proc.stderr}")
    return lines[-1]


def ours_noisy(log):
    """LuWii's own warnings and errors (not the core's)."""
    noisy = []
    for line in log.splitlines():
        m = re.match(r"\[\s*\d+ ms\] \[(\w+)\s*\] ([EW]) ", line)
        if m and m.group(1) in OUR_MODULES:
            noisy.append(line)
    return noisy


def audio_problems(log):
    """The DSP played the game's sound at the game's speed: FRAMES frames
    make FRAMES / 59.7275 s of sound, less what was still buffered at the
    end (the 62 ms target, give or take a block); none dropped, next to
    none missing, the buffer never refilled, and its fill at the end near
    the target (FILL_RANGE)."""
    m = re.search(r"audio played (\d+) ms, dropped (\d+) ms, missing \(silence\) (\d+) ms; "
                  r"(\d+) refills; buffer at (\d+) of (\d+) frames", log)
    if not m:
        return ["no audio statistics in the log"]
    played, dropped, missing, refills, fill, target = map(int, m.groups())
    produced = FRAMES / 59.7275 * 1000
    problems = []
    if not produced - 150 <= played <= produced - 20:
        problems.append(f"audio: played {played} ms of the {produced:.0f} ms the game made")
    if dropped or missing > 5 or refills:
        problems.append(f"audio: {dropped} ms dropped, {missing} ms missing, {refills} refills")
    if not FILL_RANGE[0] * target <= fill <= FILL_RANGE[1] * target:
        problems.append(f"audio: buffer at {fill} frames at the end, target {target}")
    return problems


def tv_mismatches(tv, efb, rect, game_w, game_h, shift=0):
    """Game pixels whose middle in the TV picture differs from the
    framebuffer's colour (shift: compare one game pixel off, for the
    control). rect: acid2.picture_rect's (x, y, w, h, rows)."""
    x0, y0, w, _, rows = rect
    centre = [x0 + int((gx + 0.5) * w / game_w) for gx in range(game_w)]
    bad = []
    for gy in range(game_h):
        for gx in range(game_w - shift):
            ex, ey = centre[gx], y0 + gy * rows + rows // 2
            want = efb[ey][centre[gx + shift]]
            got = tv[ey][ex]
            if any(abs(a - b) > TV_TOLERANCE for a, b in zip(got, want)):
                bad.append((gx, gy, got, want))
    return bad


def exit_problems(log, want):
    """The log's start and end lines for validation on a real Wii (#60, #61):
    where it was started from, its arguments, the controllers and why it
    closed (want: the start of the reason)."""
    problems = []
    for line in ("I started from ", "I loader arguments: ", "I args.txt arguments: "):
        if line not in log:
            problems.append(f"no '{line.strip()}' line in the log")
    m = re.search(r"\] I exit: (.*)", log)
    if not m:
        problems.append("no 'exit:' line in the log")
    elif not m.group(1).startswith(want) or not m.group(1).endswith("; back to the loader"):
        problems.append(f"exit reason '{m.group(1)}', expected '{want}...; back to the loader'")
    if "[pad ] I no controller was used" not in log:
        problems.append("no 'no controller was used' line (nobody pressed anything)")
    return problems


def seed_old_logs(base):
    """Five earlier logs: after a run, the four latest moved up one, the
    oldest gone."""
    for n in range(5):
        name = "luwii.log" if n == 0 else f"luwii.{n}.log"
        with open(os.path.join(base, name), "w") as f:
            f.write(f"old run {n}\n")


def rotation_problems(base):
    problems = []
    for n in range(1, 5):
        path = os.path.join(base, f"luwii.{n}.log")
        got = open(path).read() if os.path.isfile(path) else None
        if got != f"old run {n - 1}\n":
            problems.append(f"luwii.{n}.log holds {got!r}, expected the run before's")
    if os.path.exists(os.path.join(base, "luwii.5.log")):
        problems.append("luwii.5.log exists: only 5 logs are kept")
    return problems


def run_case(case, dol, runner, outdir):
    rom = os.path.join(acid2.ROMS, case["rom"])
    acid2.check_sha256(case["rom"])
    acid2.check_sha256(case["reference"])
    expected = headless_hash(runner, rom, case["options"])

    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"# written by tests/dolphin.py\n--frames {FRAMES} --screenshot sd:/luwii/shot.ppm\n")
        f.write(" ".join(option_args(case["options"])) + "\n")
    if case["tv"]:
        seed_old_logs(base)
    else:
        # Rotation that fails (the oldest name is a folder that cannot be
        # deleted): the last run's log must survive, this run added to it.
        with open(os.path.join(base, "luwii.log"), "w") as f:
            f.write("old run 0\n")
        os.makedirs(os.path.join(base, "luwii.4.log", "in-the-way"))
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, case["name"] + ".log"), "w") as f:
        f.write(log)
    problems = []
    if proc.returncode != 0:
        return [f"run-dolphin.sh failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}"]
    if "timed out" in proc.stderr:
        problems.append("the program did not exit by itself")
    m = re.search(r"\] I frame (\d+ \S+ \S+ \S+)", log)
    if not m:
        return ["no frame line in the program's log:\n" + log]
    if "frame " + m.group(1) != expected:
        problems.append(f"frame differs from Linux: Wii '{m.group(1)}', Linux '{expected}'")
    expected_warning = "older logs not moved up"
    noisy = [l for l in ours_noisy(log) if case["tv"] or expected_warning not in l]
    if noisy:
        problems.append("warnings or errors from LuWii:\n" + "\n".join(noisy))
    card_log = os.path.join(base, "luwii.log")
    if not case["tv"]:
        text = open(card_log).read() if os.path.isfile(card_log) else ""
        if not text.startswith("old run 0\n") or expected_warning not in text:
            problems.append("failed rotation: luwii.log should keep the last run and add this one "
                            "after a warning")
    if not os.path.isfile(card_log) or "I frame " + m.group(1) not in open(card_log).read():
        problems.append("luwii.log on the SD card is missing or lacks the frame line")
    problems += exit_problems(log, f"--frames {FRAMES} done")
    if os.path.isfile(card_log) and "I exit: --frames" not in open(card_log).read():
        problems.append("luwii.log on the SD card lacks the exit line (what a real Wii session reads)")
    if case["tv"]:
        problems += rotation_problems(base)
        # Dolphin's default controllers (the test profile sets none): an
        # emulated Wii Remote 1 and a GameCube controller in port 1.
        for line in ("[pad ] I Wii Remote 1 connected, with ", "[pad ] I GameCube controller in port 1 connected"):
            if line not in log:
                problems.append(f"no '{line}' line: controllers not logged")
    m2 = re.search(r"(\d+) refreshes, (\d+) missed", log)
    if not m2:
        problems.append("no refresh count in the log")
    elif int(m2.group(1)) < FRAMES - 2:
        problems.append(f"only {m2.group(1)} refreshes for {FRAMES} frames")
    problems += audio_problems(log)
    # No account on the card: not logged in, the network never started
    # (#80: it waits for a login from the HOME menu).
    if "not logged in (log in from the HOME menu" not in log or "[net " in log:
        problems.append("without an account: expected 'not logged in' and no network at all")

    efb_path, tv_path = os.path.join(base, "shot.ppm"), os.path.join(base, "shot.ppm.tv.ppm")
    if not os.path.isfile(efb_path) or not os.path.isfile(tv_path):
        return problems + ["the screenshots were not written"]
    efb, tv = acid2.read_ppm(efb_path), acid2.read_ppm(tv_path)
    acid2.write_png(os.path.join(outdir, case["name"] + "-efb.png"), efb)
    shutil.copy(efb_path, os.path.join(outdir, case["name"] + "-efb.ppm"))  # for the achievements case
    acid2.write_png(os.path.join(outdir, case["name"] + "-tv.png"), tv)
    reference = acid2.read_png(os.path.join(acid2.ROMS, case["reference"]))
    game_w, game_h = len(reference[0]), len(reference)
    # The core's shape on the Wii's pixels (#106): Gambatte's square
    # pixels, 528x432 on 640x480, not the 480 of a whole 3x.
    rect = acid2.picture_rect(game_w, game_h, game_w / game_h, len(efb[0]), len(efb), WII_PIXEL)
    try:
        game = acid2.shrink(acid2.find_shaped(efb, game_w, game_h, game_w / game_h, WII_PIXEL),
                            game_w, game_h)
    except ValueError as e:
        return problems + [f"framebuffer: {e}"]
    want = f"-> {rect[2]}x{rect[3]} at ({rect[0]},{rect[1]}) on {len(efb[0])}x{len(efb)}"
    if not re.search(r"\] I picture: .*%s .*, nearest$" % re.escape(want), log, re.M):
        problems.append(f"no 'picture: ... {want} ..., nearest' line in the log")
    try:  # negative control: the width before #106 (square Wii pixels) must not pass
        old = acid2.shrink(acid2.find_shaped(efb, game_w, game_h, game_w / game_h, 1.0),
                           game_w, game_h)
        if not acid2.compare(old, reference, case["compare"])[0]:
            problems.append("negative control: the picture also passed at the width before #106")
    except ValueError:
        pass
    bad, first, _ = acid2.compare(game, reference, case["compare"])
    if bad:
        problems.append(f"framebuffer: {bad} pixels differ from the reference; first: " + "; ".join(first))
    else:
        mutated, (x, y) = acid2.mutate_one_pixel(game, reference, case["compare"])
        mbad, _, _ = acid2.compare(mutated, reference, case["compare"])
        if mbad != 1:
            problems.append(f"negative control: a one-pixel change gave {mbad} mismatches, not 1")
    if cheevos_live.popup_pixels(efb_path)[0]:
        problems.append("a popup's gold pixels in the framebuffer, without achievements")
    if case["tv"]:
        if len(tv) != len(efb) or len(tv[0]) != len(efb[0]):
            problems.append(f"TV picture {len(tv[0])}x{len(tv)}, framebuffer {len(efb[0])}x{len(efb)}")
        else:
            off = tv_mismatches(tv, efb, rect, game_w, game_h)
            if off:
                gx, gy, got, want = off[0]
                problems.append(f"TV picture: {len(off)} game pixels off; first ({gx},{gy}) "
                                f"got {got} want {want}")
            elif not tv_mismatches(tv, efb, rect, game_w, game_h, shift=1):
                problems.append("negative control: the TV picture matched one block off")
    summary = (f"frame hash as on Linux, sound played at the game's speed, framebuffer {len(efb[0])}x{len(efb)} with a "
               f"{rect[2]}x{rect[3]} picture (the core's shape) equal to the reference, not at the old width" + (", TV picture in place, older logs moved up" if case["tv"]
                  else ", a failed log rotation keeping the last log")
               + "; exit reason logged")
    return problems or summary


def run_scalers(dol, outdir):
    """dmg-acid2 with --test-scaler linear, then sharp, against the nearest
    picture of the dmg-acid2 case (run it first)."""
    case = next(c for c in CASES if c["name"] == "dmg-acid2")
    plain = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if not os.path.isfile(plain):
        return ["no dmg-acid2-efb.ppm: run the dmg-acid2 case first"]
    efb = acid2.read_ppm(plain)
    gw, gh = 160, 144
    try:
        nearest = acid2.shrink(acid2.find_shaped(efb, gw, gh, gw / gh, WII_PIXEL), gw, gh)
    except ValueError as e:
        return [f"the nearest picture: {e}"]
    colours = {px for row in nearest for px in row}
    flat = [(gx, gy) for gy in range(gh) for gx in range(1, gw - 1)
            if nearest[gy][gx - 1] == nearest[gy][gx] == nearest[gy][gx + 1]]
    problems, notes = [], []
    if acid2.blended(acid2.find_shaped(efb, gw, gh, gw / gh, WII_PIXEL), colours):
        problems.append("control: the nearest picture has blended colours")
    for name in ("linear", "sharp"):
        rom = os.path.join(acid2.ROMS, case["rom"])
        base = fresh_card()
        shutil.copy(rom, os.path.join(base, "roms"))
        with open(os.path.join(base, "args.txt"), "w") as f:
            f.write(f"--frames {FRAMES} --screenshot sd:/luwii/shot.ppm --no-achievements "
                    f"--test-scaler {name}\n" + " ".join(option_args(case["options"])) + "\n")
        proc, log = run_dolphin(dol)
        with open(os.path.join(outdir, f"scaler-{name}.log"), "w") as f:
            f.write(log)
        if proc.returncode != 0 or "timed out" in proc.stderr:
            problems.append(f"{name}: run-dolphin.sh failed ({proc.returncode}) or no exit")
            continue
        problems += [f"{name}: unexpected: {n}" for n in ours_noisy(log)]
        if not re.search(r"\] I picture: 160x144 at aspect 1\.1111 -> 528x432 at \(56,24\) "
                         r"on 640x480 .*, %s$" % name, log, re.M):
            problems.append(f"{name}: no 'picture: ... 528x432 at (56,24) ..., {name}' line")
        shot = os.path.join(base, "shot.ppm")
        if not os.path.isfile(shot):
            problems.append(f"{name}: no screenshot")
            continue
        rows = acid2.read_ppm(shot)
        acid2.write_png(os.path.join(outdir, f"scaler-{name}.png"), rows)
        try:
            picture = acid2.find_shaped(rows, gw, gh, gw / gh, WII_PIXEL)
        except ValueError as e:
            problems.append(f"{name}: {e}")
            continue
        # Each game line a band of whole screen lines: the filter never
        # blends two lines. Within MENU_TOLERANCE: the GPU interpolates the
        # texture coordinate over each quad's two triangles, so a blend can
        # round one step apart from one screen line to the next; two lines
        # blended differ by far more.
        rows_per = len(picture) // gh

        def apart(a, b):
            return any(abs(p - q) > MENU_TOLERANCE for pa, pb in zip(a, b) for p, q in zip(pa, pb))

        bands = [gy for gy in range(gh) for dy in range(1, rows_per)
                 if apart(picture[gy * rows_per + dy], picture[gy * rows_per])]
        if bands:
            problems.append(f"{name}: the screen lines of game line {bands[0]} differ "
                            f"({len(bands)} in all): two lines blended")
        # Negative control: a screen line made the mean of two game lines
        # is caught.
        gy = next((g for g in range(1, gh) if apart(picture[g * rows_per], picture[(g - 1) * rows_per])),
                  None)
        if gy is not None:
            mixed = [tuple((p + q) // 2 for p, q in zip(pa, pb))
                     for pa, pb in zip(picture[gy * rows_per], picture[(gy - 1) * rows_per])]
            if not apart(mixed, picture[gy * rows_per]):
                problems.append(f"{name}: negative control: two lines blended were not caught")
        got = acid2.sample_flat(picture, gw, gh)
        off = [(x, y) for x, y in flat if got[y][x] != nearest[y][x]]
        if off:
            x, y = off[0]
            problems.append(f"{name}: {len(off)} of {len(flat)} flat game pixels differ from "
                            f"nearest's; first ({x},{y}) {got[y][x]} want {nearest[y][x]}")
        # Negative control: compared two game pixels off across (one is
        # within a flat pixel's own run), some must differ.
        if not [1 for x, y in flat if x + 2 < gw and got[y][x] != nearest[y][x + 2]]:
            problems.append(f"{name}: negative control: two pixels off matched too")
        n = acid2.blended(picture, colours)
        if not n:
            problems.append(f"{name}: no blended colour: the filter did not apply")
        notes.append(f"{name} {n} blended pixels")
    return problems or ("linear and sharp: the same 528x432 place, the flat game pixels "
                        f"({len(flat)}) as nearest's, two pixels off caught; " + ", ".join(notes)
                        + ", nearest none")


def run_achievements(dol, outdir):
    rom = cheevos_live.ROM
    state = cheevos_live.FakeRA(cheevos_live.rom_hash(rom))
    server = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(state))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://127.0.0.1:%d" % server.server_address[1]
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "retroachievements.cfg"), "w") as f:
        # As the PC's --ra-login writes it (a made-up token for the fake server).
        f.write("# LuWii: RetroAchievements login.\nuser=%s\ntoken=%s\n"
                % (cheevos_live.USER, cheevos_live.TOKEN))
    # The dmg-acid2 case's core options: the rest of the screen is compared
    # with its framebuffer (a still picture by frame 240 as by 300).
    dmg = next(c for c in CASES if c["name"] == "dmg-acid2")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"# written by tests/dolphin.py\n--frames {ACH_FRAMES} --screenshot sd:/luwii/shot.ppm\n"
                f"--ra-host {host} --log-level debug\n" + " ".join(option_args(dmg["options"])) + "\n")
    try:
        proc, log = run_dolphin(dol)
    finally:
        server.shutdown()
    with open(os.path.join(outdir, "achievements.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0:
        return [f"run-dolphin.sh failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}"]
    problems = []
    if "timed out" in proc.stderr:
        problems.append("the program did not exit by itself")
    with state.lock:
        granted = sorted(state.granted)
        everything = list(state.everything)
    want = sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE])
    if granted != want:
        problems.append(f"unlocks sent: {granted}, expected {want} (the 'never' and byte-swapped "
                        "ones must not fire)")
    kinds = [form.get("r") for form, _ in everything]
    for r in ("login2", "achievementsets", "startsession", "awardachievement"):
        if r not in kinds:
            problems.append(f"the server never got r={r} (got {kinds})")
    for form, headers in everything:
        ua = headers.get("User-Agent", "")
        if not WII_UA_RE.match(ua):
            problems.append(f"User-Agent {ua!r} on r={form.get('r')}")
            break
    if form_bad := [f for f, _ in everything if f.get("r") == "awardachievement" and f.get("h") != "0"]:
        problems.append(f"an unlock not in casual mode (h != 0): {form_bad[0]}")
    if "Unlocked: Test unlock (5 points)" not in log:
        problems.append("no 'Unlocked: Test unlock' line in the log")
    if "network up" not in log:
        problems.append("the log does not show the network coming up")
    noisy = ours_noisy(log)
    if noisy:
        problems.append("warnings or errors from LuWii:\n" + "\n".join(noisy))
    problems += exit_problems(log, f"--frames {ACH_FRAMES} done")
    card_log_path = os.path.join(base, "luwii.log")
    card_log = open(card_log_path, errors="replace").read() if os.path.isfile(card_log_path) else ""
    for name, text in (("the program's log", log), ("luwii.log", card_log)):
        for secret in cheevos_live.secrets_in(text):
            problems.append(f"{name} shows a secret: {secret}")
    if "t=[redacted]" not in log:
        problems.append("no redacted request in the debug log")

    efb_path = os.path.join(base, "shot.ppm")
    if not os.path.isfile(efb_path):
        return problems + ["the screenshot was not written"]
    efb = acid2.read_ppm(efb_path)
    acid2.write_png(os.path.join(outdir, "achievements-efb.png"), efb)
    w, h = len(efb[0]), len(efb)
    ref = os.path.join(REPO, "tests", "osd", "unlock-test-640x480.ppm")
    y0 = h - POPUP_BOTTOM - POPUP_H
    bad = cheevos_live.popup_matches(efb_path, ref, POPUP_LEFT, y0)
    if bad:
        problems.append(f"the unlock popup is not in the framebuffer ({bad} pixels differ)")
    gold = cheevos_live.popup_pixels(efb_path)[0]
    if not gold or not all(POPUP_LEFT <= x < POPUP_LEFT + 300 and y0 <= y < y0 + POPUP_H
                           for x, y in gold):
        problems.append("gold pixels missing or outside the popup's box")
    # Around the popup, and in its transparent corners, the game as without
    # achievements: the same ROM's framebuffer from the dmg-acid2 case (a
    # still picture by then). Catches a lost alpha (black corners) or a
    # popup drawn elsewhere.
    plain_path = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if os.path.isfile(plain_path):
        plain = acid2.read_ppm(plain_path)
        rw, rh, rpx = cheevos_live.read_ppm(ref)
        standin = bytes((0x20, 0x30, 0x40))

        def in_popup(x, y):
            if not (POPUP_LEFT <= x < POPUP_LEFT + rw and y0 <= y < y0 + rh):
                return False
            i = ((y - y0) * rw + x - POPUP_LEFT) * 3
            return rpx[i:i + 3] != standin
        off = [(x, y) for y in range(h) for x in range(w)
               if efb[y][x] != plain[y][x] and not in_popup(x, y)]
        if off:
            problems.append(f"{len(off)} pixels outside the popup (or in its transparent corners) "
                            f"differ from the game without it; first {off[0]}")
    else:
        problems.append("no dmg-acid2 framebuffer to compare the rest of the screen with")
    # Negative control: a changed reference does not compare equal.
    changed = os.path.join(outdir, "changed-popup.ppm")
    rw, rh, rpx = cheevos_live.read_ppm(ref)
    with open(changed, "wb") as f:
        f.write(b"P6\n%d %d\n255\n" % (rw, rh) + rpx[:len(rpx) // 2] + bytes(len(rpx) - len(rpx) // 2))
    if cheevos_live.popup_matches(efb_path, changed, POPUP_LEFT, y0) == 0:
        problems.append("negative control: a changed popup compared equal")
    return problems or (f"logged in over the network, game identified, {len(granted)} unlocks sent "
                        f"(byte order right), popup on screen as on the PC, no secret in the logs")


def log_times(log, pattern):
    """The ms stamp of the first line matching pattern, or None."""
    m = re.search(r"\[\s*(\d+) ms\] [^\n]*" + pattern, log)
    return int(m.group(1)) if m else None


def run_power_cut(dol, outdir):
    """The Wii turned off in the middle of a game, the log never closed
    (--test-power-cut), as a Wii forced off (#63): the log on the card must
    hold what was logged until the last 5 s sync, including a line from
    after the game started (the Wii Remote, ~0.5 s in, after the write
    made before the game loop), and no exit line."""
    base = fresh_card()
    shutil.copy(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {POWER_CUT_FRAMES} --test-power-cut\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "power-cut.log"), "w") as f:
        f.write(log)
    if "timed out" in proc.stderr:
        return ["Dolphin did not stop when the program turned the Wii off"]
    card_log = os.path.join(base, "luwii.log")
    text = open(card_log).read() if os.path.isfile(card_log) else ""
    problems = []
    if not text:
        problems.append("luwii.log on the card is empty after the power cut")
    late = "[pad ] I Wii Remote 1 connected"  # logged ~0.5 s in, after the load's write
    if late not in log:
        problems.append("the program did not log the Wii Remote (Dolphin's default controller)")
    elif late not in text:
        problems.append("luwii.log lacks the lines logged after the game started (no 5 s sync)")
    if "exit:" in text or "exit:" in log:
        problems.append("an exit line: the program was not cut off")
    return problems or f"after a power cut mid-game, luwii.log holds {len(text.splitlines())} lines"


def run_net_stall(dol, outdir):
    """A network worker stuck in libogc (--test-net-stall: the login's DNS
    lookup never comes back) does not stop the exit (#63): achievements wait
    their 5 s for the login, then the worker is left behind after 3 s, with
    a warning saying what it was doing."""
    rom = cheevos_live.ROM
    state = cheevos_live.FakeRA(cheevos_live.rom_hash(rom))
    server = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(state))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://localhost:%d" % server.server_address[1]  # a name: a lookup
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "retroachievements.cfg"), "w") as f:
        f.write("user=%s\ntoken=%s\n" % (cheevos_live.USER, cheevos_live.TOKEN))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames 120 --test-net-stall 600000 --ra-host {host} --log-level info,net=debug\n")
    try:
        proc, log = run_dolphin(dol)
    finally:
        server.shutdown()
    with open(os.path.join(outdir, "net-stall.log"), "w") as f:
        f.write(log)
    problems = []
    if "timed out" in proc.stderr:
        return ["the program did not exit by itself: a stuck network worker hangs the exit"]
    if state.everything:
        problems.append("requests reached the server: the worker was not stalled")
    t_ra, t_core = (log_times(log, "I closing: achievements and the network"),
                    log_times(log, "I closing: the core"))
    if t_ra is None or t_core is None:
        problems.append("no 'closing:' lines in the log")
    elif not 7900 <= t_core - t_ra <= 9000:
        problems.append(f"stopping achievements took {t_core - t_ra} ms, expected ~8000 "
                        f"(5 s for the login, 3 s for the worker)")
    if "network up" not in log:
        problems.append("the network did not come up")
    for want in ("W the network worker is still looking up a name",
                 "leaving without it",
                 "W leaving with requests unfinished (no answer in time)"):
        if want not in log:
            problems.append(f"no '{want}' line")
    problems += exit_problems(log, "--frames 120 done")
    card_log = os.path.join(base, "luwii.log")
    if not os.path.isfile(card_log) or "leaving without it" not in open(card_log).read():
        problems.append("luwii.log on the card lacks the warning")
    return problems or ("a DNS lookup that never returns: the worker is left behind after 3 s, "
                        "saying what it was doing; the exit goes on")


def run_slow_frame(dol, outdir):
    """One frame made SLOW_MS longer (--test-slow-frame): its pass misses
    refreshes, and core/missed.c logs it with its parts (#67)."""
    rom = cheevos_live.ROM
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames 120 --test-slow-frame {SLOW_MS}\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "slow-frame.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    lines = re.findall(r"\[pace\] I (missed .*)", log)
    m = re.search(r"(\d+) refreshes, (\d+) missed", log)
    if not m:
        return ["no refresh count in the log"]
    total = int(m.group(2))
    if len(lines) != 1:
        return [f"{len(lines)} 'missed' lines, expected 1 (the slow frame):"] + lines
    d = re.match(r"missed (\d+) refresh(?:es)? at [\d.]+ s, frame (\d+): pass ([\d.]+) ms = "
                 r"log ([\d.]+), save ([\d.]+), server ([\d.]+), core ([\d.]+), "
                 r"achievements ([\d.]+), "
                 r"sound ([\d.]+), popup ([\d.]+), draw ([\d.]+), copy ([\d.]+); "
                 r"card writes ([\d.]+); (\d+) frames?$", lines[0])
    if not d:
        return [f"the line is not as expected: {lines[0]}"]
    missed, frame, pass_ms = int(d.group(1)), int(d.group(2)), float(d.group(3))
    parts = [float(d.group(i)) for i in range(4, 13)]  # log, save, server, core, ...
    if not 2 <= missed <= 3:
        problems.append(f"{missed} refreshes missed for {SLOW_MS} ms more, expected 2 or 3")
    if missed != total:
        problems.append(f"the line says {missed} missed, the exit summary {total}")
    if frame != SLOW_FRAME:
        problems.append(f"at frame {frame}, expected {SLOW_FRAME}")
    if parts[3] < SLOW_MS:
        problems.append(f"core {parts[3]} ms, expected at least {SLOW_MS}")
    if not pass_ms - 1 <= sum(parts) <= pass_ms + 1:
        problems.append(f"the parts add up to {sum(parts):.1f} ms, the pass is {pass_ms}")
    if int(d.group(14)) != 1:
        problems.append(f"{d.group(14)} frames in the pass, expected 1")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    card_log = os.path.join(base, "luwii.log")
    if not os.path.isfile(card_log) or lines[0] not in open(card_log).read():
        problems.append("luwii.log on the card lacks the line")
    return problems or (f"a frame {SLOW_MS} ms slow: one line, {missed} missed at frame {frame}, "
                        f"core {parts[3]} ms of a {pass_ms} ms pass, as the exit summary")


def run_slow_card(dol, outdir):
    """Every sync of the log SLOW_CARD_MS slower (--test-slow-card), as a
    real card at times (#73): the game must not wait for it."""
    rom = cheevos_live.ROM
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {SLOW_CARD_FRAMES} --test-slow-card {SLOW_CARD_MS}\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "slow-card.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    m = re.search(r"(\d+) refreshes, (\d+) missed", log)
    if not m:
        return ["no refresh count in the log"]
    if int(m.group(2)) != 0:
        problems.append(f"{m.group(2)} refreshes missed with a slow card: the game waited for it")
        problems += re.findall(r"\[pace\] I .*", log)
    t_sound, t_core = log_times(log, "I closing: the sound"), log_times(log, "I closing: the core")
    if t_sound is None or t_core is None:
        problems.append("no 'closing:' lines in the log")
    elif t_core - t_sound < SLOW_CARD_MS:
        problems.append(f"the closing steps took {t_core - t_sound} ms: they did not wait for "
                        f"their lines to be synced ({SLOW_CARD_MS} ms each)")
    # Each slow sync logs a line ("slow card: ..."), so the next one has
    # lines to sync: they fall during the game (between the pacing line and
    # the frame count), every 5 s, whatever else the program logs.
    t_start, t_end = log_times(log, "I pacing: "), log_times(log, r"I \d+ frames in ")
    slow = [int(t) for t in re.findall(r"\[\s*(\d+) ms\] \[wii \] I slow card: the log sync took", log)]
    during = [t for t in slow if t_start is not None and t_end is not None and t_start < t < t_end]
    if len(during) < 2:
        problems.append(f"{len(during)} slow syncs during the game, expected at least 2: "
                        f"the test did not slow the card while the game ran")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {SLOW_CARD_FRAMES} done")
    card_log = os.path.join(base, "luwii.log")
    text = open(card_log).read() if os.path.isfile(card_log) else ""
    for want in ("I started from ", "refreshes, 0 missed", "I closing: the core", "I exit: "):
        if want not in text:
            problems.append(f"luwii.log on the card lacks '{want.strip()}'")
    return problems or (f"{len(during)} log syncs {SLOW_CARD_MS} ms slower during the game: 0 "
                        f"refreshes missed in {SLOW_CARD_FRAMES} frames, the closing steps still "
                        f"wait for their lines, the log on the card whole")


def run_battery(dol, outdir):
    """Battery saves on the Wii (#30): see the module's docstring."""
    base = fresh_card()
    rom = os.path.join(base, "roms", "counter.gb")
    with open(rom, "wb") as f:
        f.write(battery_rom.make_rom())
    srm = os.path.join(base, SAVES, "counter.srm")
    rtc = os.path.join(base, SAVES, "counter.rtc")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {BATTERY_CUT_FRAMES} --test-power-cut "
                f"--test-slow-card {BATTERY_SLOW_MS}\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "battery-cut.log"), "w") as f:
        f.write(log)
    if "timed out" in proc.stderr:
        return ["Dolphin did not stop when the program turned the Wii off"]
    problems = []
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 1:
        problems.append(f"after a power cut, counter.srm holds {count}, expected 1: the save "
                        f"written while the game ran is not on the card")
    if not re.search(r"\[save\] I wrote \S*counter\.srm \(8192 bytes\) in \d+ ms, on the save "
                     r"writer thread", log):
        problems.append("no 'wrote ...counter.srm ... on the save writer thread' line")
    problems += re.findall(r"\[pace\] I missed .*", log)
    if not os.path.isfile(rtc) or os.path.getsize(rtc) != 8:
        problems.append("no 8-byte counter.rtc")
    else:
        t = struct.unpack(">Q", open(rtc, "rb").read())[0]  # the Wii's byte order
        if abs(t - time.time()) > 2 * 24 * 3600:
            problems.append(f"counter.rtc read big-endian is {t}, not near now: the clock is "
                            f"not the core's 64-bit time in the Wii's order")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    if problems:
        return problems

    # A normal run on the same card, with a clock set 1000 days back, and
    # the two files where v0.1.0 kept them (luwii/saves): they move to the
    # core's folder (#109). Another game's save there stays.
    old = int(time.time()) - 1000 * 24 * 3600
    with open(rtc, "wb") as f:
        f.write(struct.pack(">Q", old))
    flat = os.path.join(base, "saves")
    os.replace(srm, os.path.join(flat, "counter.srm"))
    os.replace(rtc, os.path.join(flat, "counter.rtc"))
    other = os.path.join(flat, "other.srm")
    with open(other, "wb") as f:
        f.write(b"another game")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {BATTERY_FRAMES}\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())  # made again from the folder, with the new clock
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "battery.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 2:
        problems.append(f"after the second run, counter.srm holds {count}, expected 2")
    got = struct.unpack(">Q", open(rtc, "rb").read())[0] if os.path.isfile(rtc) else None
    if got != old:
        problems.append(f"counter.rtc holds {got}, not the {old} set before the run")
    for want in ("I moved sd:/luwii/saves/counter.srm to " + SAVES_LOG + "/counter.srm",
                 "I moved sd:/luwii/saves/counter.rtc to " + SAVES_LOG + "/counter.rtc",
                 "I loaded " + SAVES_LOG + "/counter.srm (8192 bytes)",
                 "I loaded " + SAVES_LOG + "/counter.rtc (8 bytes)",
                 "I closing: the battery save", "battery save: 1 write handed over, 0 failed"):
        if want not in log:
            problems.append(f"no '{want}' line")
    closing = log.find("I closing: the battery save")
    wrote = log.find("I wrote " + SAVES_LOG + "/counter.srm")
    if closing < 0 or wrote < closing:
        problems.append("the second run's save was not written at exit (after 'closing: the "
                        "battery save')")
    m = re.search(r"(\d+) refreshes, (\d+) missed", log)
    if not m or int(m.group(2)) != 0:
        problems.append(f"refreshes missed: {m.group(0) if m else 'no count'}")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {BATTERY_FRAMES} done")
    leftovers = sorted(set(os.listdir(os.path.join(base, SAVES))) -
                       {"counter.srm", "counter.rtc"})
    if leftovers:
        problems.append(f"files left over in {SAVES}: {leftovers}")
    # Every core's folder is made at the start (#115): gb/ and nes/.
    if sorted(os.listdir(flat)) != ["gb", "nes", "other.srm"]:
        problems.append(f"luwii/saves holds {sorted(os.listdir(flat))}, expected gb/, nes/ and "
                        f"the other game's other.srm")
    elif os.listdir(os.path.join(flat, "nes", "fceumm")):
        problems.append("a Game Boy game wrote to luwii/saves/nes/fceumm")
    elif open(other, "rb").read() != b"another game":
        problems.append("the other game's save in luwii/saves was changed")
    if problems:
        return problems

    # Negative control: the same slow card, the save written by the game's
    # thread: refreshes are missed, so the first run's 0 means something.
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {BATTERY_CUT_FRAMES} --test-power-cut "
                f"--test-slow-card {BATTERY_SLOW_MS} --test-save-no-thread\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "battery-no-thread.log"), "w") as f:
        f.write(log)
    if "timed out" in proc.stderr:
        return ["the negative control: Dolphin did not stop when the program turned the Wii off"]
    missed = re.findall(r"\[pace\] I missed .*card writes ([\d.]+)", log)
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if "the save writer is off" not in log:
        problems.append("the negative control: no 'the save writer is off' line")
    if not missed or max(float(m) for m in missed) < BATTERY_SLOW_MS * 0.9:
        problems.append(f"the negative control: the save written by the game's thread on a card "
                        f"{BATTERY_SLOW_MS} ms slower missed no refresh, or none for the card "
                        f"({missed}): the first run's 0 proves nothing")
    if count != 3:
        problems.append(f"the negative control: counter.srm holds {count}, expected 3")
    return problems or (f"a save written while the game ran survives a power cut (counter 1, "
                        f"card {BATTERY_SLOW_MS} ms slower, 0 missed; written by the game's "
                        f"thread instead: {len(missed)} [pace] line(s), card writes up to "
                        f"{max(float(m) for m in missed):.0f} ms); the next run loads it and "
                        f"writes 2 at exit; a clock set by hand is kept")


def run_pad_dropout(dol, outdir):
    """Wii Remote 1 unreadable for DROPOUT_POLLS polls (--test-pad-dropout),
    as a brief Bluetooth dropout (#75): one line, counted at exit; no
    disconnection logged. The normal runs before it (their logs in outdir)
    must show no dropout at all."""
    rom = cheevos_live.ROM
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames 600 --test-pad-dropout {DROPOUT_POLLS} --test-pad-disconnect\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "pad-dropout.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    lines = re.findall(r"\[pad \] I (Wii Remote 1 not readable .*)", log)
    want = rf"Wii Remote 1 not readable for {DROPOUT_POLLS} polls \((\d+) ms\) from [\d.]+ s: test: not ready$"
    if len(lines) != 1 or not re.match(want, lines[0]):
        problems.append(f"{len(lines)} dropout lines, expected one for the {DROPOUT_POLLS} polls:")
        problems += lines
    elif not 150 <= int(re.match(want, lines[0]).group(1)) <= 260:
        problems.append(f"the dropout lasted {re.match(want, lines[0]).group(1)} ms, expected about 200")
    if not re.search(r"Wii Remote 1: 1 dropout, the longest \d+ ms; 0 blips of one poll", log):
        problems.append("the exit summary does not count the dropout")
    # A reason libogc names: Dolphin answers the Wii's closing with 0x13
    # ("its sync button"), a real Wii with 0x16 ("closed by the Wii").
    closed = log.find("I Wii Remote 1 link closed: ")
    gone = log.find("I Wii Remote 1 disconnected")
    if closed < 0 or gone < closed or "link closed (reason 0x" in log:
        problems.append("the closed link was not logged with its reason, then the disconnection")
    m = re.search(r"Wii Remote 1 link: (\d+) status round trips, the slowest (\d+) ms; (\d+) of "
                  r"100 ms or more, (\d+) unanswered", log)
    if not m:
        problems.append("no link summary at exit")
    elif int(m.group(1)) < 3 or int(m.group(3)) or int(m.group(4)):
        problems.append(f"link: {m.group(0)}; expected 3 or more round trips, none slow or lost")
    if "slow link" in log:
        problems.append("a slow link was logged in Dolphin")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, "--frames 600 done")
    for name in ("dmg-acid2", "slow-card"):
        path = os.path.join(outdir, f"{name}.log")
        other = open(path).read() if os.path.isfile(path) else ""
        if "Wii Remote 1: no dropouts; 0 blips of one poll" not in other:
            problems.append(f"{name}: no 'no dropouts' summary in a normal run")
    return problems or (f"Wii Remote 1 unreadable for {DROPOUT_POLLS} polls: one line, counted "
                        f"at exit; the link closed by the Wii: its reason, then the "
                        f"disconnection, no dropout; {m.group(1)} status round trips, the "
                        f"slowest {m.group(2)} ms; the normal runs had no dropout")


HEALTH_FRAMES, HEALTH_LOG_MS = 420, 2000  # 7 s: three health lines in the log
GOLD, PANEL, WHITE = (0xFC, 0xA0, 0x44), (0x1A, 0x0A, 0x06), (0xFC, 0xFC, 0xFC)


def run_overlay(dol, outdir):
    """The health overlay on from the start (--overlay): its panel over the
    picture, top left (core/osd.c: 40 px in, 32 down; 264 px wide); and the
    health line in the log (--test-health-log, every 2 s)."""
    rom = cheevos_live.ROM
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {HEALTH_FRAMES} --overlay --test-health-log {HEALTH_LOG_MS} "
                f"--screenshot sd:/luwii/shot.ppm\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "overlay.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    lines = re.findall(r"I health over the last 2 s: (.*)", log)
    if len(lines) < 3:
        problems.append(f"{len(lines)} health lines in the log, expected 3 or more")
    for line in lines[1:]:  # the first may hold the start
        m = re.match(r"FPS ([\d.]+) missed (\d+); core ([\d.]+) ms max [\d.]+; video [\d.]+ ms "
                     r"max [\d.]+; pass ([\d.]+) ms max [\d.]+; free MEM1 \d+ MEM2 \d+ KB; "
                     r"heap \d+ KB used; net off", line)
        if not m:
            problems.append(f"health line not as expected: {line}")
        elif not 59.0 <= float(m.group(1)) <= 61.0 or int(m.group(2)):
            problems.append(f"health line: FPS {m.group(1)}, missed {m.group(2)}")
        elif not 0 < float(m.group(3)) <= float(m.group(4)):
            # The parts must reach health before lw_missed_end clears them.
            problems.append(f"health line: core {m.group(3)} ms, pass {m.group(4)} ms")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {HEALTH_FRAMES} done")
    efb_path = os.path.join(base, "shot.ppm")
    if not os.path.isfile(efb_path):
        return problems + ["the screenshot was not written"]
    efb = acid2.read_ppm(efb_path)
    acid2.write_png(os.path.join(outdir, "overlay-efb.png"), efb)
    x0, y0, w = 40, 32, 264
    if efb[y0 + 1][x0 + w // 2] != GOLD or efb[y0 + 6][x0 + w // 2] != PANEL:
        problems.append(f"no panel at the top left: border {efb[y0 + 1][x0 + w // 2]}, "
                        f"inside {efb[y0 + 6][x0 + w // 2]}")
    white = sum(1 for y in range(y0 + 8, y0 + 24) for x in range(x0 + 12, x0 + w - 12)
                if efb[y][x] == WHITE)
    if white < 50:
        problems.append(f"{white} white pixels on the panel's first line: no text")
    if efb[y0 - 4][x0 + w // 2] == GOLD:
        problems.append("gold above the panel: drawn in the wrong place")
    return problems or (f"the panel at the top left with its text; {len(lines)} health lines "
                        f"in the log, FPS {re.match(r'FPS ([\d.]+)', lines[-1]).group(1)}")


SET_FRAMES = 600  # 10 s: the big set built (Dolphin: ~1 s) and 60 frames for the unlock
SLOW_SET_MS = 20000  # longer than the run (and the 5 s the exit waits for requests)


def run_set(dol, outdir, name, extra, big):
    """A session with the fake server; returns (problems, log, granted,
    missed refreshes, [pace] lines)."""
    rom = cheevos_live.ROM
    state = cheevos_live.FakeRA(cheevos_live.rom_hash(rom))
    state.reset(big=big)
    server = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(state))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://127.0.0.1:%d" % server.server_address[1]
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "retroachievements.cfg"), "w") as f:
        f.write("user=%s\ntoken=%s\n" % (cheevos_live.USER, cheevos_live.TOKEN))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {SET_FRAMES} --ra-host {host} {extra}\n")
    try:
        proc, log = run_dolphin(dol)
    finally:
        server.shutdown()
    with open(os.path.join(outdir, name + ".log"), "w") as f:
        f.write(log)
    with state.lock:
        granted = sorted(state.granted)
    problems = []
    if proc.returncode != 0 or "timed out" in proc.stderr:
        problems.append(f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit")
    problems += exit_problems(log, f"--frames {SET_FRAMES} done")
    m = re.search(r"(\d+) refreshes, (\d+) missed", log)
    if not m:
        problems.append("no refresh count in the log")
    missed = int(m.group(2)) if m else -1
    return problems, log, granted, missed, re.findall(r"\[pace\] I (missed .*)", log)


def set_problems(log, granted, where):
    """The big set built on `where` ("loader thread" or "game's thread"),
    all of it, and the achievements that hold still earned."""
    problems = []
    want = sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE])
    if granted != want:
        problems.append(f"unlocks sent: {granted}, expected {want}")
    m = re.search(r"achievement set prepared in (\d+) ms on the " + re.escape(where) +
                  r" \((\d+) KB\)", log)
    if not m or int(m.group(2)) < 100:
        problems.append(f"no 'achievement set prepared ... on the {where}' line for 100 KB or more")
    noisy = ours_noisy(log)
    if noisy:
        problems.append("warnings or errors from LuWii:\n" + "\n".join(noisy))
    return problems, int(m.group(1)) if m else None


def run_big_set(dol, outdir):
    problems, log, granted, missed, pace = run_set(dol, outdir, "big-set", "", True)
    more, ms = set_problems(log, granted, "loader thread")
    problems += more
    if missed != 0 or pace:
        problems.append(f"{missed} refreshes missed with the set built on the loader thread:")
        problems += pace
    live = re.search(r"achievement set made live in (\d+) ms on the game's thread", log)
    if not live:
        problems.append("no 'achievement set made live' line (the last step on the game's thread)")
    return problems or (f"a {cheevos_live.BIG_ACHIEVEMENTS}-achievement set built on the loader "
                        f"thread in {ms} ms while the game ran, made live on the game's thread in "
                        f"{live.group(1)} ms: 0 refreshes missed, both unlocks sent")


def run_big_set_inline(dol, outdir):
    """Negative control of big-set, and the measurement of the time the
    game's thread spends building it (as before #87)."""
    problems, log, granted, missed, pace = run_set(dol, outdir, "big-set-inline",
                                                   "--test-set-inline", True)
    more, ms = set_problems(log, granted, "game's thread")
    # The game's thread stopped that long: Wii Remote reports pile up in
    # libogc's queue and some are dropped (logged at exit). Expected here.
    problems += [p for p in more if not re.fullmatch(
        r"warnings or errors from LuWii:\n[^\n]*\[pad \] W Wii Remote 1: \d+ reports dropped "
        r"\(libogc's queue was full\)", p)]
    server = [float(x) for x in re.findall(r"server ([\d.]+),", "\n".join(pace))]
    if missed < 1 or not server or max(server) < 50:
        problems.append(f"{missed} refreshes missed (server part at most {max(server or [0])} ms) "
                        "with the set built on the game's thread: the check above is blind")
    return problems or (f"built on the game's thread in {ms} ms: {missed} refreshes missed, "
                        f"one pass with {max(server)} ms in 'server' (the check can fail)")


def run_slow_set(dol, outdir):
    """The loader thread busy for longer than the whole run: the game does
    not wait for it, and neither does anything but the very end of the exit.
    (The busy wait comes before the build: this checks the priorities and
    the exit's wait, not two threads contending for a lock.)"""
    problems, log, granted, missed, pace = run_set(
        dol, outdir, "slow-set", f"--test-slow-set {SLOW_SET_MS}", True)
    if missed != 0 or pace:
        problems.append(f"{missed} refreshes missed while the loader thread worked:")
        problems += pace
    if "I waiting for the achievement set being prepared" not in log:
        problems.append("the exit did not wait for the loader thread")
    if "achievement set prepared in" not in log:
        problems.append("the loader thread never finished")
    t_wait = log_times(log, "I waiting for the achievement set being prepared")
    t_done = log_times(log, "I achievement set prepared in")
    if granted:
        problems.append(f"unlocks sent: {granted}, expected none (the set never went live)")
    # Expected at exit: the requests the set would make were never sent.
    noisy = [n for n in ours_noisy(log) if "leaving with requests unfinished" not in n]
    if noisy:
        problems.append("warnings or errors from LuWii:\n" + "\n".join(noisy))
    return problems or (f"a loader busy {SLOW_SET_MS} ms: 0 refreshes missed in {SET_FRAMES} "
                        f"frames; the exit waited for it from {t_wait} to {t_done} ms")


def run_no_game(dol, outdir):
    base = fresh_card()
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {FRAMES}\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "no-game.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0:
        return [f"run-dolphin.sh failed ({proc.returncode})"]
    if "No game found" not in log:
        return ["no 'No game found' line:\n" + log]
    if "timed out" in proc.stderr:
        return ["the program did not exit by itself"]
    problems = exit_problems(log, 'after the error "No game found')
    if "test mode: no wait" not in log:
        problems.append("the exit line does not say the error did not wait (test mode)")
    if problems:
        return problems
    # The same through the game list (what a player gets).
    base = fresh_card()
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {FRAMES} --test-consoles a --test-list a,a\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "no-game-list.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"through the list: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems = exit_problems(log, 'after the error "No game found')
    if "consoles: no games" not in log:
        problems.append("no 'consoles: no games' line (were the consoles asked?)")
    # Where the games go (#113): each console's folder, made at start.
    if "No game found: put games in luwii/roms/gb or luwii/roms/nes." not in log:
        problems.append("the error does not name luwii/roms/gb and luwii/roms/nes")
    for system in ("gb", "nes"):
        if not os.path.isdir(os.path.join(base, "roms", system)):
            problems.append(f"luwii/roms/{system} was not made")
    return problems or ("says 'No game found' and exits, saying why in the log (with and "
                        "without the game list), naming each console's folder, made at start")


def read_version():
    """LW_VERSION from src/core/version.h."""
    text = open(os.path.join(REPO, "src", "core", "version.h")).read()
    return re.search(r'#define LW_VERSION "([^"]+)"', text).group(1)


BENCH_KEYS = "100:start,200-260:right+a"  # acid2 ignores them: the frame stays Linux's


def run_bench(dol, outdir, runner):
    """--bench (#18): FRAMES frames of dmg-acid2 without waiting for the TV,
    then the report on the card. The last frame is Linux's at that frame
    count (acid2 ignores the buttons: a script reaching a game is checked on
    a real Wii); a second run takes the next number; a bad --bench-keys is
    refused, with no report."""
    dmg = next(c for c in CASES if c["name"] == "dmg-acid2")
    src = os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb")
    expected = headless_hash(runner, src, dmg["options"])
    base = fresh_card()
    shutil.copy(src, os.path.join(base, "roms"))
    args = (f"--bench {FRAMES} --bench-keys {BENCH_KEYS}\n"
            + " ".join(option_args(dmg["options"])) + "\n")
    bench_dir = os.path.join(base, "bench")
    problems = []
    for n in (1, 2):
        with open(os.path.join(base, "args.txt"), "w") as f:
            f.write(args)
        if os.path.exists(sd_image()):
            os.remove(sd_image())  # made again from the folder: the first report in it
        proc, log = run_dolphin(dol)
        with open(os.path.join(outdir, f"bench-{n}.log"), "w") as f:
            f.write(log)
        if proc.returncode != 0 or "timed out" in proc.stderr:
            return [f"run {n}: run-dolphin.sh failed ({proc.returncode}) or no exit"]
        name = f"gambatte-dmg-acid2-{n}.txt"
        for line in ("--bench: achievements off",
                     f"bench: {FRAMES} frames without waiting for the TV, buttons {BENCH_KEYS}",
                     f"bench: report written to sd:/luwii/bench/{name}"):
            if line not in log:
                problems.append(f"run {n}: no '{line}' line")
        m = re.search(r"\] I frame (\d+ \S+ \S+ \S+)", log)
        if not m or "frame " + m.group(1) != expected:
            problems.append(f"run {n}: last frame '{m and m.group(1)}', Linux '{expected}'")
        problems += [f"run {n}: " + p for p in exit_problems(log, f"--bench {FRAMES} done")]
        problems += [f"run {n}: unexpected: " + x for x in ours_noisy(log)]
        if problems:
            return problems
    reports = sorted(os.listdir(bench_dir)) if os.path.isdir(bench_dir) else []
    if reports != ["gambatte-dmg-acid2-1.txt", "gambatte-dmg-acid2-2.txt"]:
        return [f"luwii/bench holds {reports}, expected the two reports"]
    text = open(os.path.join(bench_dir, reports[1])).read()
    with open(os.path.join(outdir, "bench-report.txt"), "w") as f:
        f.write(text)
    fields = dict(line.split(": ", 1) for line in text.splitlines() if ": " in line)
    build = subprocess.run(["git", "describe", "--always", "--dirty", "--abbrev=12"], cwd=REPO,
                           capture_output=True, text=True).stdout.strip()
    rom = open(src, "rb").read()
    want = {"build": f"{read_version()} ({build})", "platform": "wii",
            "game": "dmg-acid2.gb", "game bytes": str(len(rom)),
            "game crc32": f"{zlib.crc32(rom):08x}", "input": BENCH_KEYS, "frames": str(FRAMES),
            "tv refresh": "59.94 Hz", "budget": "16.683 ms",
            "last frame": " ".join(expected.split()[2:4])}
    for key, value in want.items():
        if fields.get(key) != value:
            problems.append(f"report '{key}': '{fields.get(key)}', expected '{value}'")
    if not fields.get("core", "").startswith("Gambatte "):
        problems.append(f"report 'core': '{fields.get('core')}'")
    for key in ("mem1 free", "mem2 free", "program code and data", "program bss"):
        if not re.fullmatch(r"\d+ KB", fields.get(key, "")):
            problems.append(f"report '{key}': '{fields.get(key)}'")
    rows = {line.split()[0]: line.split()[1:] for line in text.splitlines()
            if line.split()[:1] in (["core"], ["picture"], ["sound"], ["pass"])
            and len(line.split()) == 5}
    if sorted(rows) != ["core", "pass", "picture", "sound"]:
        problems.append(f"the table's rows: {sorted(rows)}")
    else:
        avg = {k: float(v[0]) for k, v in rows.items()}
        # The parts are inside the pass; a pass is real work (not 0).
        if not 0 < avg["core"] + avg["picture"] + avg["sound"] <= avg["pass"] + 0.003:
            problems.append(f"the parts' averages {avg} do not fit in the pass's")
        for k, (a, med, p99, worst) in rows.items():
            if not float(med) <= float(p99) <= float(worst):
                problems.append(f"{k}: median {med}, p99 {p99}, worst {worst} out of order")
    if problems:
        return problems

    # A bad script: refused before the game, no third report.
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--bench {FRAMES} --bench-keys 100:jump\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "bench-bad.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"bad keys: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    if "Bad --bench-keys" not in log:
        problems.append("bad keys: no 'Bad --bench-keys' error")
    if len(os.listdir(bench_dir)) != 2:
        problems.append(f"bad keys: luwii/bench now holds {sorted(os.listdir(bench_dir))}")
    return problems or (f"{FRAMES} frames timed, Linux's last frame; reports -1 and -2 with "
                        f"the build, the game's CRC32, the script and a consistent table "
                        f"(pass average {rows['pass'][0]} ms); a bad --bench-keys refused")


def list_card(last, many=0):
    """A card with three games (as test_game_list's list-640x480.ppm names
    them), or many copies of dmg-acid2 (game-00.gb...), and, if last,
    v0.1.0's last-game.dat naming it (the Game Boy list starts on it while
    it has no last game of its own, #115)."""
    base = fresh_card()
    roms = os.path.join(base, "roms")
    dmg = os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb")
    if many:
        for i in range(many):
            shutil.copy(dmg, os.path.join(roms, "game-%02d.gb" % i))
    else:
        shutil.copy(dmg, roms)
        shutil.copy(os.path.join(acid2.ROMS, "cgb-acid2", "cgb-acid2.gbc"), roms)
        with open(os.path.join(roms, "counter.gb"), "wb") as f:
            f.write(battery_rom.make_rom())
    if last:
        with open(os.path.join(base, "last-game.dat"), "wb") as f:
            f.write(last.encode().ljust(LIST_LAST_BYTES, b"\0"))
    return base


def read_record(path, size):
    if not os.path.isfile(path):
        return None
    data = open(path, "rb").read()
    return data.split(b"\0", 1)[0].decode() if len(data) == size else f"{len(data)} bytes"


def read_last(base, system="gb"):
    """A console's last game (#115: luwii/last-game/<system>.dat)."""
    return read_record(os.path.join(base, "last-game", system + ".dat"), LIST_LAST_BYTES)


def read_last_console(base):
    return read_record(os.path.join(base, "last-console.dat"), LIST_CONSOLE_BYTES)


def read_old_last(base):
    """v0.1.0's last-game.dat: read, never written since #115."""
    return read_record(os.path.join(base, "last-game.dat"), LIST_LAST_BYTES)


def list_run_problems(log, proc, start, picked, frames, games=3):
    problems = []
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    if f"game list: {games} games, starting on {start}" not in log:
        problems.append(f"no 'game list: {games} games, starting on {start}' line")
    if f"game list: picked {picked}" not in log:
        problems.append(f"no 'game list: picked {picked}' line")
    if f": sd:/luwii/roms/{picked}, " not in log:
        problems.append(f"the game loaded is not sd:/luwii/roms/{picked}")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {frames} done")
    return problems


def screen_problems(shot, ref, outdir):
    """A screen's screenshot (shot) against its reference, pixel for pixel,
    with a negative control (a changed reference must not compare equal)."""
    name = os.path.basename(shot)
    if not os.path.isfile(shot):
        return [f"the screenshot {name} was not written"]
    problems = []
    acid2.write_png(os.path.join(outdir, "game-list-" + name.replace(".ppm", ".png")),
                    acid2.read_ppm(shot))
    sw, sh, _ = cheevos_live.read_ppm(shot)
    bad = cheevos_live.popup_matches(shot, ref, 0, 0)
    if (sw, sh) != (640, 480) or bad:
        problems.append(f"the screen {name} ({sw}x{sh}) differs from {ref} in {bad} pixels")
    changed = os.path.join(outdir, "changed-" + name)
    rw, rh, rpx = cheevos_live.read_ppm(ref)
    with open(changed, "wb") as f:
        f.write(b"P6\n%d %d\n255\n" % (rw, rh) + rpx[:len(rpx) // 2] +
                bytes(len(rpx) - len(rpx) // 2))
    if cheevos_live.popup_matches(shot, changed, 0, 0) == 0:
        problems.append(f"negative control: a changed {name} reference compared equal")
    return problems


def run_game_list(dol, outdir):
    # Starts on counter.gb (the last picked); A held from the start must
    # not pick it; down, A picks dmg-acid2.gb, run with the dmg-acid2
    # case's options for its picture.
    base = list_card("counter.gb")
    # One NES game, for its card's count (never opened).
    with open(os.path.join(base, "roms", "nestest.nes"), "wb") as f:
        f.write(b"NES\x1a" + bytes(12))
    dmg = next(c for c in CASES if c["name"] == "dmg-acid2")
    with open(os.path.join(base, "args.txt"), "w") as f:
        # --no-achievements: no "Not logged in" popup over the game's picture.
        f.write(f"--frames {GAME_LIST_FRAMES} --test-consoles held-a,a "
                f"--test-consoles-shot sd:/luwii/consoles.ppm --test-list held-a,down,a,a "
                f"--no-achievements "
                f"--test-list-shot sd:/luwii/list.ppm --screenshot sd:/luwii/shot.ppm\n"
                + " ".join(option_args(dmg["options"])) + "\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "game-list.log"), "w") as f:
        f.write(log)
    problems = list_run_problems(log, proc, "counter.gb", "dmg-acid2.gb", GAME_LIST_FRAMES)
    if "game list: picked counter.gb" in log:
        problems.append("the A held at start picked the first game shown")
    for line in ("consoles: Game Boy, 3 games", "consoles: NES, 1 game",
                 "consoles: starting on Game Boy", "consoles: picked Game Boy"):
        if line not in log:
            problems.append(f"no '{line}' line")
    last = read_last(base)
    if last != "dmg-acid2.gb":
        problems.append(f"last-game/gb.dat holds {last!r}, expected 'dmg-acid2.gb'")
    if read_last_console(base) != "gb":
        problems.append(f"last-console.dat holds {read_last_console(base)!r}, expected 'gb'")
    if read_old_last(base) != "counter.gb":
        problems.append(f"v0.1.0's last-game.dat was written: {read_old_last(base)!r}")
    for name, ref_name in (("consoles.ppm", "consoles-640x480.ppm"),
                           ("list.ppm", "list-640x480.ppm")):
        problems += screen_problems(os.path.join(base, name),
                                    os.path.join(REPO, "tests", "osd", ref_name), outdir)
    # The game after the list: the same framebuffer as the dmg-acid2 case's.
    game = os.path.join(base, "shot.ppm")
    plain = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if not os.path.isfile(game):
        problems.append("the game's screenshot was not written")
    elif not os.path.isfile(plain):
        problems.append("no dmg-acid2 framebuffer to compare the game after the list with")
    else:
        efb = acid2.read_ppm(game)
        acid2.write_png(os.path.join(outdir, "game-list-game.png"), efb)
        ref = acid2.read_ppm(plain)
        off = [(x, y) for y in range(min(len(efb), len(ref))) for x in range(len(efb[0]))
               if efb[y][x] != ref[y][x]]
        if len(efb) != len(ref) or off:
            problems.append(f"the game after the list differs from the dmg-acid2 case's "
                            f"framebuffer ({len(off)} pixels; first {off[:1]})")
    if problems:
        return problems

    # 20 games, no last-game.dat, the carousel (the default look, #16):
    # starts on game-00; right, right, down (ten games), left, up: 0, 1, 2,
    # 12, 11, 1. Any one key doing nothing ends elsewhere (0, 0, 0, 2 or 11).
    base = list_card(None, many=20)
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --test-consoles a "
                f"--test-list right,right,down,left,up,a,a\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "game-list-keys.log"), "w") as f:
        f.write(log)
    problems = list_run_problems(log, proc, "game-00.gb", "game-01.gb", LIST_FRAMES, games=20)
    last = read_last(base)
    if last != "game-01.gb":
        problems.append(f"without a last game, last-game/gb.dat holds {last!r}, expected "
                        "'game-01.gb'")
    if problems:
        return problems

    # A ROM given in args.txt: no list, that game, last-game.dat untouched.
    base = list_card("counter.gb")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} sd:/luwii/roms/dmg-acid2.gb\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "game-list-rom-given.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"ROM given: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    if ("game list:" in log or "consoles:" in log
            or ": sd:/luwii/roms/dmg-acid2.gb, " not in log):
        problems.append("with a ROM in args.txt, a screen showed or another game was loaded")
    if read_last(base) is not None or read_last_console(base) is not None:
        problems.append(f"a ROM given wrote a last game ({read_last(base)!r}) or console "
                        f"({read_last_console(base)!r})")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {LIST_FRAMES} done")
    return problems or ("the consoles screen first, pixel for pixel as on the PC, the A held at "
                        "start ignored; the Game Boy list on v0.1.0's last game, pixel for pixel "
                        "as on the PC; the game picked run (picture as the dmg-acid2 case's) and "
                        "remembered per console; with 20 games and no last game, on the first, "
                        "each of up, down, left and right moving it; a ROM in args.txt starts "
                        "directly and writes no last game")


def load_module(name, path):
    """A Python file of the repository as a module (tools/covers.py and
    tests/covers.py share their name)."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# Where test_game_list says the covers of the "covers" case go (x, y, w, h).
COVER_MIDDLE = (236, 108, 168, 240)  # cgb-acid2: its .cmp, 1:1, selected
COVER_SIDE = (422, 167, 73, 122)     # counter: its .png (120 x 200), smaller, dimmed
COVER_PNG_COLOR = (200, 100, 50)
DIM_ALPHA = 140                      # LW_GAME_LIST_DIM_ALPHA
PANEL = (0x1A, 0x0A, 0x06)


def run_covers(dol, outdir):
    """The game list's covers (#16), drawn by the GPU under the screen."""
    tool = load_module("covers_tool", os.path.join(REPO, "tools", "covers.py"))
    checks = load_module("covers_checks", os.path.join(REPO, "tests", "covers.py"))
    base = list_card(None)
    folder = os.path.join(base, "covers", "gb")
    os.makedirs(folder)
    # A picture with something everywhere: gradients and a checkerboard.
    w, h = 168, 240
    rgb = bytearray()
    for y in range(h):
        for x in range(w):
            rgb += bytes((x * 255 // (w - 1), y * 255 // (h - 1),
                          200 if (x // 21 + y // 30) % 2 else 30))
    cmp_data = tool.encode_cmpr(w, h, bytes(rgb))
    with open(os.path.join(folder, "cgb-acid2.cmp"), "wb") as f:
        f.write(cmp_data)
    with open(os.path.join(folder, "counter.png"), "wb") as f:
        f.write(checks.rgb_png(120, 200, lambda x, y: COVER_PNG_COLOR))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --test-consoles a --test-list a,a --no-achievements "
                f"--test-list-shot sd:/luwii/list.ppm\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "covers.log"), "w") as f:
        f.write(log)
    problems = list_run_problems(log, proc, "cgb-acid2.gbc", "cgb-acid2.gbc", LIST_FRAMES)
    for line in ("game list: shown as carousel",
                 "covers: 2 read, 1 game without one, 0 could not be read"):
        if line not in log:
            problems.append(f"no '{line}' line")
    shot = os.path.join(base, "list.ppm")
    if not os.path.isfile(shot):
        return problems + ["the list's screenshot was not written"]
    acid2.write_png(os.path.join(outdir, "covers-list.png"), acid2.read_ppm(shot))
    # The screen where it is opaque: pixel for pixel the PC's.
    problems += screen_problems(shot, os.path.join(REPO, "tests", "osd",
                                                   "covers-dolphin-640x480.ppm"), outdir)
    sw, sh, spx = cheevos_live.read_ppm(shot)

    def at(x, y):
        return tuple(spx[(y * sw + x) * 3:(y * sw + x) * 3 + 3])
    # The middle cover, drawn 1:1: the texels as GX reads CMPR, exactly.
    want = checks.gx_decode(cmp_data)
    x0, y0, cw, ch = COVER_MIDDLE
    off = [(x, y) for y in range(ch) for x in range(cw)
           if at(x0 + x, y0 + y) != tuple(want[(y * cw + x) * 3:(y * cw + x) * 3 + 3])]
    if off:
        problems.append(f"the middle cover differs from the .cmp's texels in {len(off)} pixels "
                        f"(first at {off[0]})")
    # Negative control: the picture before CMPR is not what was drawn.
    if all(at(x0 + x, y0 + y) == tuple(rgb[(y * cw + x) * 3:(y * cw + x) * 3 + 3])
           for y in range(ch) for x in range(cw)):
        problems.append("negative control: the middle cover equals the picture before CMPR")
    # The side cover: the .png's colour, dimmed by the screen's alpha (the
    # GPU's blend: give or take 3); its middle, away from the filtered edge.
    x0, y0, cw, ch = COVER_SIDE
    dim = tuple((c * (255 - DIM_ALPHA) + p * DIM_ALPHA) / 255 for c, p in zip(COVER_PNG_COLOR, PANEL))
    bad = [(x, y, at(x, y)) for y in range(y0 + 3, y0 + ch - 3) for x in range(x0 + 3, x0 + cw - 3)
           if any(abs(a - b) > 3 for a, b in zip(at(x, y), dim))]
    if bad:
        problems.append(f"the dimmed .png cover is not {tuple(round(d) for d in dim)} in "
                        f"{len(bad)} pixels (first {bad[0]})")
    return problems or ("the list's covers drawn by the GPU under the screen: the .cmp 1:1 "
                        "exactly as GX reads CMPR, the player's .png shrunk and dimmed, a game "
                        "without one in its box; the rest of the screen pixel for pixel the PC's")


def run_consoles(dol, outdir):
    """The consoles screen (#115): each console's list, HOME back to the
    consoles, the last console and each console's last game."""
    nes = os.path.join(outdir, "consoles-nestest.nes")
    with open(nes, "wb") as f:
        f.write(nes_rom.make_rom())
    base = fresh_card()
    roms = os.path.join(base, "roms")
    shutil.copy(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), roms)
    shutil.copy(nes, os.path.join(roms, "nestest.nes"))
    # Consoles: right, A (the NES); its list: A (nestest.nes); its HOME
    # menu: Quit game; the NES list again: HOME; the consoles, on the NES:
    # left, A (the Game Boy); its list: A (dmg-acid2.gb), run to the end.
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --no-achievements --test-consoles \"right,a|left,a\" "
                f"--test-list \"a,a|home|a,a\" --test-menu down,down,down,down,down,a\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "consoles.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = in_order(log, [
        "consoles: Game Boy, 1 game", "consoles: NES, 1 game", "consoles: starting on Game Boy",
        "consoles: picked NES", "game list: 1 games, starting on nestest.nes",
        "game list: picked nestest.nes", "with fceumm", "[home] I chosen: Quit game",
        "game list: 1 games, starting on nestest.nes", "game list: left without a game",
        "consoles: starting on NES", "consoles: picked Game Boy",
        "game list: 1 games, starting on dmg-acid2.gb", "game list: picked dmg-acid2.gb",
        "with gambatte", f"] I frame {LIST_FRAMES} "], "the consoles")
    if read_last(base, "nes") != "nestest.nes" or read_last(base, "gb") != "dmg-acid2.gb":
        problems.append(f"last games: NES {read_last(base, 'nes')!r}, Game Boy "
                        f"{read_last(base, 'gb')!r}; expected nestest.nes, dmg-acid2.gb")
    if read_last_console(base) != "gb":
        problems.append(f"last-console.dat holds {read_last_console(base)!r}, expected 'gb'")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {LIST_FRAMES} done")
    if problems:
        return problems

    # No NES game, the NES the last console: it starts on the Game Boy;
    # right, A on the NES says why and opens nothing; HOME leaves.
    base = fresh_card()
    shutil.copy(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), os.path.join(base, "roms"))
    with open(os.path.join(base, "last-console.dat"), "wb") as f:
        f.write(b"nes".ljust(LIST_CONSOLE_BYTES, b"\0"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --test-consoles right,a,home --test-list a,a\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "consoles-no-nes.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"no NES game: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems = in_order(log, ["consoles: NES, 0 games", "consoles: starting on Game Boy",
                              "consoles: NES has no games", "consoles: left without a console"],
                        "no NES game")
    if "game list:" in log:
        problems.append("no NES game: a list was opened")
    problems += ["no NES game, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, "left the consoles screen")
    if problems:
        return problems

    # The NES the last console, with a game: it starts on the NES. The
    # Game Boy list starts on its own record (dmg-acid2.gb), not on
    # v0.1.0's last-game.dat (counter.gb), which stays as it was.
    base = fresh_card()
    roms = os.path.join(base, "roms")
    shutil.copy(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), roms)
    shutil.copy(nes, os.path.join(roms, "nestest.nes"))
    with open(os.path.join(roms, "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    os.makedirs(os.path.join(base, "last-game"))
    for path, text, size in (("last-console.dat", "nes", LIST_CONSOLE_BYTES),
                             (os.path.join("last-game", "gb.dat"), "dmg-acid2.gb", LIST_LAST_BYTES),
                             ("last-game.dat", "counter.gb", LIST_LAST_BYTES)):
        with open(os.path.join(base, path), "wb") as f:
            f.write(text.encode().ljust(size, b"\0"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --no-achievements --test-consoles left,a --test-list a,a\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "consoles-last.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"last console: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems = in_order(log, ["consoles: starting on NES", "consoles: picked Game Boy",
                              "game list: 2 games, starting on dmg-acid2.gb",
                              "game list: picked dmg-acid2.gb"], "last console")
    if read_old_last(base) != "counter.gb":
        problems.append(f"last console: last-game.dat was written: {read_old_last(base)!r}")
    problems += ["last console, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {LIST_FRAMES} done")
    return problems or ("consoles -> NES -> its game in FCEUmm -> Quit game -> the NES list -> "
                        "HOME -> the consoles on the NES -> Game Boy -> its game in Gambatte, in "
                        "order; each console's last game and the last console written; with no "
                        "NES game, the NES (last used) passed over, its pick refused, HOME "
                        "leaves; the last console read from the card, and a console's own last "
                        "game before v0.1.0's")


def run_zip_game(dol, outdir):
    # Three games, sorted: Broken.zip (cut in half), cgb-acid2.gbc,
    # dmg-acid2.zip; left out (#114), two zips without a Game Boy game: a
    # NES game's, and one with only a readme. The list starts on
    # cgb-acid2.gbc (last-game.dat): up, A picks Broken.zip, which stays
    # listed so that opening it says why; the error screen, closed by HOME;
    # the list again,
    # still on cgb-acid2.gbc; down, A: dmg-acid2.zip, run with the
    # dmg-acid2 case's options.
    base = list_card("cgb-acid2.gbc")
    for name in os.listdir(os.path.join(base, "roms")):
        os.remove(os.path.join(base, "roms", name))
    roms = os.path.join(base, "roms")
    # A real zip cut in half (longer than an end record: the end record is
    # looked for in its last 22 bytes, then in the last 64 KB).
    broken = os.path.join(roms, "Broken.zip")
    with zipfile.ZipFile(broken, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), "dmg-acid2.gb")
    with open(broken, "r+b") as f:
        f.truncate(os.path.getsize(broken) // 2)
    with zipfile.ZipFile(os.path.join(roms, "Readme.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "No game in this zip.\n")
    with zipfile.ZipFile(os.path.join(roms, "Another console.zip"), "w") as z:
        # A console no core of the program plays (the NES is one since #115).
        z.writestr("Another console.sfc", bytes(512 * 1024))
    with zipfile.ZipFile(os.path.join(roms, "dmg-acid2.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "dmg-acid2, zipped by tests/dolphin.py.\n")
        z.write(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), "dmg-acid2.gb")
    shutil.copy(os.path.join(acid2.ROMS, "cgb-acid2", "cgb-acid2.gbc"), roms)
    dmg = next(c for c in CASES if c["name"] == "dmg-acid2")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_SHOT_FRAMES} --test-consoles a --test-list up,a,a|down,a,a --test-error-home "
                f"--no-achievements "
                f"--test-list-shot sd:/luwii/list.ppm --screenshot sd:/luwii/shot.ppm\n"
                + " ".join(option_args(dmg["options"])) + "\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "zip-game.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    said = "Broken.zip: The zip file is damaged."
    # Each zip left out is named (in the folder's order).
    for name in ("Another console.zip", "Readme.zip"):
        if f"left out: {name} (no game for any core inside)" not in log:
            problems.append(f"no 'left out: {name}' line")
    for line in ("2 zips left out: no game for any core inside",
                 "game list: 3 games, starting on cgb-acid2.gbc", "game list: picked Broken.zip",
                 said, "error screen closed by HOME",
                 "game list: 3 games, starting on cgb-acid2.gbc",
                 "game list: picked dmg-acid2.zip",
                 "dmg-acid2.zip: dmg-acid2.gb, 32768 bytes"):
        at = log.find(line)
        if at < 0:
            problems.append(f"no '{line}' line (in this order)")
            break
        log = log[at + len(line):]
    log = open(os.path.join(outdir, "zip-game.log")).read()
    problems += ["unexpected: " + n for n in ours_noisy(log)
                 if "Broken.zip" not in n and "[zip ] E not a zip" not in n]
    problems += exit_problems(log, f"--frames {LIST_SHOT_FRAMES} done")
    if "game list: left without a game" in log:
        problems.append("the HOME that closed the error screen left the list")
    if read_last(base) != "dmg-acid2.zip":
        problems.append(f"last-game.dat holds {read_last(base)!r}, expected 'dmg-acid2.zip'")
    shot = os.path.join(base, "list.ppm")
    if os.path.isfile(shot):
        acid2.write_png(os.path.join(outdir, "zip-game-list.png"), acid2.read_ppm(shot))
    else:
        problems.append("the list's screenshot was not written")
    game = os.path.join(base, "shot.ppm")
    plain = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if not os.path.isfile(game):
        problems.append("the game's screenshot was not written")
    elif not os.path.isfile(plain):
        problems.append("no dmg-acid2 framebuffer to compare the zipped game with (run dmg-acid2 too)")
    else:
        efb = acid2.read_ppm(game)
        acid2.write_png(os.path.join(outdir, "zip-game.png"), efb)
        ref = acid2.read_ppm(plain)
        off = [(x, y) for y in range(min(len(efb), len(ref))) for x in range(len(efb[0]))
               if efb[y][x] != ref[y][x]]
        if len(efb) != len(ref) or off:
            problems.append(f"the zipped game differs from the dmg-acid2 case's framebuffer "
                            f"({len(off)} pixels; first {off[:1]})")
    problems += zip_index_problems(dol, base, outdir, log)
    return problems or ("zips without a game the program plays (a SNES one, a readme) left out "
                        "of the list "
                        "(#114); a damaged zip, kept and picked, says so on the error screen; "
                        "the HOME that closes it, still held, does not leave the list, which "
                        "comes back on the last game loaded; dmg-acid2.zip, shown in the list, "
                        "runs with the dmg-acid2 case's framebuffer and is remembered; "
                        "luwii/cache/zips.txt keeps what each zip holds: the list shown again "
                        "opens no zip; the next run loads it and lists the zip changed")


ZIP_INDEX = "cache/zips.txt"


def zip_index_problems(dol, base, outdir, log):
    """#114: what each zip holds is kept in luwii/cache/zips.txt. The
    consoles screen, the first to read the folder (#115), reads the 4 zips
    and writes it; the list after it, and the list shown again in the same
    run, open none. A second run loads the file and, Readme.zip having got
    a Game Boy game, lists it. (Dolphin builds its card image anew at each
    run, every file with that moment's time, so the second run reads every
    zip again: that a zip the same size and time is not read again across
    runs is test_zip_index's, and the real Wii's log.)"""
    problems = []
    problems += in_order(log, ["zips: 0 known, 4 read", "consoles: picked Game Boy",
                               "zips: 4 known, 0 read", "game list: picked Broken.zip",
                               "zips: 4 known, 0 read"], "the index of the zips")
    path = os.path.join(base, ZIP_INDEX)
    if not os.path.isfile(path):
        return problems + [f"{ZIP_INDEX} was not written"]
    lines = open(path).read().splitlines()
    want = {"Another console.zip": "- sfc", "Readme.zip": "- txt", "Broken.zip": "? -",
            "dmg-acid2.zip": "- txt|gb"}
    for name, kinds in want.items():
        if not any(l.endswith(" " + name) and l.split(" ", 4)[2:4] == kinds.split() for l in lines):
            problems.append(f"{ZIP_INDEX} has no '{kinds} {name}' line: {lines}")
    if lines[:1] != ["luwii zip index 1"] or len(lines) != 5:
        problems.append(f"{ZIP_INDEX} is not a header and 4 zips: {lines}")
    with zipfile.ZipFile(os.path.join(base, "roms", "Readme.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "Now with a game.\n")
        z.write(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), "Readme game.gb")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_SHOT_FRAMES} --test-consoles a --test-list a,a --no-achievements\n")
    proc, again = run_dolphin(dol)
    with open(os.path.join(outdir, "zip-game-2.log"), "w") as f:
        f.write(again)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return problems + [f"second run: run-dolphin.sh failed ({proc.returncode}) or did not exit"]
    for line in (f"sd:/luwii/{ZIP_INDEX}: 4 zips", "game list: 4 games",
                 "1 zip left out: no game for any core inside"):
        if line not in again:
            problems.append(f"second run: no '{line}' line")
    if not any(l.endswith(" Readme.zip") and l.split(" ", 4)[3] == "txt|gb"
               for l in open(path).read().splitlines()):
        problems.append(f"second run: {ZIP_INDEX} does not say Readme.zip now holds a game")
    problems += ["second run: " + p for p in exit_problems(again, f"--frames {LIST_SHOT_FRAMES} done")]
    return problems


def menu_shot_problems(shot, game, ref):
    """The menu over the paused game: where test_menu's reference is opaque,
    its pixels; elsewhere the game dimmed (its alpha)."""
    efb, base, ref_px = acid2.read_ppm(shot), acid2.read_ppm(game), acid2.read_ppm(ref)
    if (len(efb), len(efb[0])) != (len(ref_px), len(ref_px[0])) or len(base) != len(efb):
        return [f"the menu's screen is {len(efb[0])}x{len(efb)}, expected "
                f"{len(ref_px[0])}x{len(ref_px)}"]
    opaque_bad = dim_bad = 0
    first = None
    keep = 255 - MENU_DIM_ALPHA
    for y, (row, grow, rrow) in enumerate(zip(efb, base, ref_px)):
        for x, (p, g, r) in enumerate(zip(row, grow, rrow)):
            if tuple(r) != MENU_DIM:
                ok = tuple(p) == tuple(r)
                opaque_bad += not ok
            else:
                ok = all(abs(pc - gc * keep / 255) <= MENU_TOLERANCE for pc, gc in zip(p, g))
                dim_bad += not ok
            if not ok and first is None:
                first = (x, y, tuple(p), tuple(r) if tuple(r) != MENU_DIM else tuple(g))
    if opaque_bad or dim_bad:
        return [f"the menu over the game: {opaque_bad} of its own pixels and {dim_bad} of the "
                f"dimmed game differ; first {first}"]
    return []


# core/keyboard.c's first page, and where its cursor starts (on q).
KEYBOARD_ROWS = ["1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_.@"]
KEYBOARD_START = (1, 0)
# The password typed on the Wii's keyboard: short (each key is a few moves).
WII_PASSWORD = "wii-1"


def keyboard_keys(text, at=KEYBOARD_START):
    """The --test-menu words typing text (first page only) from at; returns
    (words, where the cursor ends)."""
    words = []
    row, col = at
    for ch in text:
        r = next(i for i, keys in enumerate(KEYBOARD_ROWS) if ch in keys)
        c = KEYBOARD_ROWS[r].index(ch)
        words += ["down"] * max(r - row, 0) + ["up"] * max(row - r, 0)
        words += ["right"] * max(c - col, 0) + ["left"] * max(col - c, 0)
        words.append("a")
        row, col = r, c
    return words, (row, col)


def ra_session(dol, args, account, settings=None, frames=ACH_FRAMES, drop=None):
    """A run of dmg-acid2 with the fake server: args (with {host}); account:
    write the PC's account file; settings: settings.cfg's text; drop: the
    fake server's requests answered by a closed connection (FakeRA.drop).
    Returns (proc, log, state, base)."""
    dmg = next(c for c in CASES if c["name"] == "dmg-acid2")
    state = cheevos_live.FakeRA(cheevos_live.rom_hash(cheevos_live.ROM))
    state.password = WII_PASSWORD
    state.drop = dict(drop or {})
    server = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(state))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://127.0.0.1:%d" % server.server_address[1]
    base = fresh_card()
    shutil.copy(cheevos_live.ROM, os.path.join(base, "roms"))
    if account:
        with open(os.path.join(base, "retroachievements.cfg"), "w") as f:
            f.write("# LuWii: RetroAchievements login.\nuser=%s\ntoken=%s\n"
                    % (cheevos_live.USER, cheevos_live.TOKEN))
    if settings is not None:
        with open(os.path.join(base, "settings.cfg"), "w") as f:
            f.write(settings)
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {frames} " + args.format(host=host) +
                " sd:/luwii/roms/dmg-acid2.gb\n" + " ".join(option_args(dmg["options"])) + "\n")
    try:
        proc, log = run_dolphin(dol)
    finally:
        server.shutdown()
    return proc, log, state, base


def in_order(log, lines, what):
    at = 0
    for line in lines:
        i = log.find(line, at)
        if i < 0:
            return [f"{what}: no '{line}' line in its place"]
        at = i + len(line)
    return []


def secret_problems(log, base, what):
    problems = []
    texts = [log]
    for root, _, files in os.walk(base):
        for name in files:
            if name.endswith((".txt", ".log")):
                with open(os.path.join(root, name), errors="replace") as f:
                    texts.append(f.read())
    for secret in cheevos_live.SECRETS + [WII_PASSWORD]:
        if any(secret in t for t in texts):
            problems.append(f"{what}: a secret ({len(secret)} characters) shows in the log")
    return problems


def run_home_login(dol, outdir):
    """#80: the login on the Wii's keyboard, log out, achievements off and
    on, through the HOME menu (--test-menu) and the fake server."""
    problems = []
    plain = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if not os.path.isfile(plain):
        return ["no dmg-acid2 framebuffer to compare with (the dmg-acid2 case runs first)"]

    # 1. No account: Achievements, Log in; the user name, +; a wrong
    # password, +; the right one, +; logged in: back (HOME), Resume. The
    # game's achievements load then, and unlock.
    user, at = keyboard_keys(cheevos_live.USER)
    wrong, at = keyboard_keys("q", at)
    right, at = keyboard_keys(WII_PASSWORD, at)
    keys = (["down", "down", "down", "a", "down", "a"] + user + ["plus"] + wrong + ["plus"] +
            right + ["plus", "home", "up", "up", "up", "a"])  # (after the login, the cursor on Log out)
    proc, log, state, base = ra_session(
        dol, "--test-menu " + ",".join(keys) + " --test-menu-shot sd:/luwii/menu.ppm "
        "--ra-host {host} --log-level info,ra=debug", account=False)
    with open(os.path.join(outdir, "home-login.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"login: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems += in_order(log, [
        "not logged in (log in from the HOME menu",
        "[home] I Achievements screen opened", "[home] I login keyboard opened",
        "[home] I logging in as tester from the keyboard",
        "[home] I the keyboard's login failed: Wrong user name or password.",
        "[home] I logging in as tester from the keyboard",
        "token saved to", "[home] I logged in from the keyboard",
        "[home] I HOME menu closed"], "login")
    # The popup at the game's start (no account, achievements on); the
    # menu's screens below are compared while it is up: it waits under them.
    if "not logged in: this game's achievements wait for a login" not in log:
        problems.append("login: no 'not logged in' popup at the game's start")
    with state.lock:
        logins = [(r.get("u"), r.get("p"), r.get("t")) for r, _ in state.requests
                  if r.get("r") == "login2"]
        granted = sorted(state.granted)
    if logins != [("tester", "q", None), ("tester", WII_PASSWORD, None)]:
        problems.append(f"login: the logins sent were not the two typed (got {len(logins)}, "
                        f"users {[u for u, _, _ in logins]})")
    if granted != sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE]):
        problems.append(f"login: unlocks sent {granted} (the game's achievements did not load "
                        "after the login?)")
    account = os.path.join(base, "retroachievements.cfg")
    if not os.path.isfile(account):
        problems.append("login: no account file written")
    else:
        with open(account) as f:
            text = f.read()
        if f"user={cheevos_live.USER}\n" not in text or f"token={cheevos_live.TOKEN}\n" not in text:
            problems.append("login: the account file has not the user and the token")
        if WII_PASSWORD in text:
            problems.append("login: the password was stored")
    if os.path.exists(account + ".tmp"):
        problems.append("login: the account file's temporary copy was left")
    problems += secret_problems(log, base, "login")
    for name, ref in (("keyboard-1", "keyboard-empty-640x480.ppm"),
                      ("account-1", "account-dmg-acid2-640x480.ppm")):
        shot = os.path.join(base, f"menu-{name}.ppm")
        if not os.path.isfile(shot):
            problems.append(f"login: no {name} screenshot")
            continue
        acid2.write_png(os.path.join(outdir, f"home-login-{name}.png"), acid2.read_ppm(shot))
        problems += [f"login, {name}: " + p for p in
                     menu_shot_problems(shot, plain, os.path.join(REPO, "tests", "osd", ref))]
    for name in ("account-2",):  # for the eye: logged in
        shot = os.path.join(base, f"menu-{name}.ppm")
        if os.path.isfile(shot):
            acid2.write_png(os.path.join(outdir, f"home-login-{name}.png"), acid2.read_ppm(shot))
        else:
            problems.append(f"login: no {name} screenshot")
    # The wrong password's refusal is expected.
    problems += ["login, unexpected: " + n for n in ours_noisy(log)
                 if "login failed: Invalid User/Password" not in n]
    problems += exit_problems(log, f"--frames {ACH_FRAMES} done")

    # 2. The PC's account file: Achievements, Log out, then Achievements
    # off (up, A); back, Resume. The file is deleted, the setting saved, and
    # nothing goes to the server after the log out.
    proc, log, state, base = ra_session(
        dol, "--test-menu down,down,down,a,down,a,up,a,home,home --test-menu-frame 120 "
        "--ra-host {host}",
        account=True)
    with open(os.path.join(outdir, "home-logout.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return problems + [f"logout: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems += in_order(log, ["[home] I Achievements screen opened", "logging tester out",
                               "logged out: ", "settings saved: achievements off",
                               "[home] I achievements turned off", "[home] I HOME menu closed"],
                         "logout")
    if "not logged in: this game's achievements wait" in log:
        problems.append("logout: the 'not logged in' popup with an account on the card")
    after = log[log.find("logged out: "):]
    if "logged out: " in log and re.search(r"\] [IW] (POST|GET) ", after):
        problems.append("logout: a request went to the server after the log out")
    for name in ("retroachievements.cfg", "retroachievements.cfg.tmp"):
        if os.path.exists(os.path.join(base, name)):
            problems.append(f"logout: {name} is still on the card")
    settings = os.path.join(base, "settings.cfg")
    if not os.path.isfile(settings) or "achievements=off\n" not in open(settings).read():
        problems.append("logout: settings.cfg does not say achievements=off")
    problems += secret_problems(log, base, "logout")
    problems += ["logout, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {ACH_FRAMES} done")

    # 3. Off in settings.cfg, the account on the card: nothing goes to the
    # server; turned on in the menu (Achievements, A), the game's
    # achievements load with the account's token and unlock.
    proc, log, state, base = ra_session(
        dol, "--test-menu down,down,down,a,a,home,home --ra-host {host}", account=True,
        settings="# LuWii settings\nachievements=off\n")
    with open(os.path.join(outdir, "home-turn-on.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return problems + [f"turn on: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems += in_order(log, ["achievements off", "settings saved: achievements on",
                               "[home] I achievements turned on", "[home] I HOME menu closed"],
                         "turn on")
    if "not logged in: this game's achievements wait" in log:
        problems.append("turn on: the 'not logged in' popup with achievements off")
    before = log[:log.find("settings saved: achievements on")]
    if re.search(r"\] [IW] (POST|GET) ", before):
        problems.append("turn on: a request went to the server while achievements were off")
    with state.lock:
        granted = sorted(state.granted)
    if granted != sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE]):
        problems.append(f"turn on: unlocks sent {granted}")
    if "achievements=on\n" not in open(os.path.join(base, "settings.cfg")).read():
        problems.append("turn on: settings.cfg does not say achievements=on")
    problems += secret_problems(log, base, "turn on")
    problems += ["turn on, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {ACH_FRAMES} done")
    return problems or ("the login on the Wii's keyboard: a wrong password refused, the right "
                        "one logs in, the token saved (not the password, never in the log), the "
                        "game's achievements loaded then and unlocked; the keyboard and the "
                        "Achievements screen as test_menu draws them; log out deletes the "
                        "account file and nothing more is sent; off is saved, and nothing is "
                        "sent while off; turned on in the menu, the achievements start")


NET_RETRY_FRAMES = 1200  # 20 s: two 4 s pauses, then the unlock after 60 frames
NET_RETRY_MS = 4000


def run_net_retry(dol, outdir):
    """#92: the first network bring-up fails (--test-net-fail 1, -24 at
    once, as on a real Wii) and the fake server drops the first request for
    the game's set. The HOME menu's Achievements screen, opened meanwhile,
    says "Login failed: trying again" (pixel for pixel test_menu's
    account-retrying reference); after the pause (--test-retry-ms) the
    network comes up with the login's retry, in the middle of the game, the
    set's request is tried again, and both unlocks reach the server."""
    plain = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if not os.path.isfile(plain):
        return ["no dmg-acid2 framebuffer to compare with (the dmg-acid2 case runs first)"]
    problems = []
    proc, log, state, base = ra_session(
        dol, f"--test-net-fail 1 --test-retry-ms {NET_RETRY_MS} --test-menu down,down,down,a,home,home "
        "--test-menu-shot sd:/luwii/menu.ppm --ra-host {host} --log-level info,net=debug",
        account=True, frames=NET_RETRY_FRAMES, drop={"achievementsets": 1})
    with open(os.path.join(outdir, "net-retry.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems += in_order(log, [
        "--test-net-fail: this bring-up fails (-24)",
        "[net ] W network unavailable (-24)",
        "RetroAchievements login failed: could not connect: trying again in 4 s",
        "[home] I Achievements screen opened", "[home] I HOME menu closed",
        # In the game, after the menu: the network and the login...
        "[ra  ] I trying the RetroAchievements login again (retry 1)",
        "[net ] I bringing the network up again (retry 1)", "[net ] I network up: ",
        "[ra  ] I login retry 1 answered: logged in",
        # ...then the game's set, its first answer cut.
        "the game's achievements got no answer",
        "[ra  ] I loading the game's achievements again (retry 1 of 3)",
        "achievement set made live", "Unlocked: Test unlock (5 points)"], "net retry")
    for line in ("trying the RetroAchievements login again", "bringing the network up again",
                 "loading the game's achievements again"):
        if log.count(line) != 1:
            problems.append(f"'{line}' {log.count(line)} times, expected once")
    with state.lock:
        kinds = [f.get("r") for f, _ in state.requests]
        granted = sorted(state.granted)
    if kinds.count("login2") != 1 or kinds.count("achievementsets") != 2:
        problems.append(f"the server got {kinds.count('login2')} logins and "
                        f"{kinds.count('achievementsets')} set requests, expected 1 and 2")
    if granted != sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE]):
        problems.append(f"unlocks sent {granted}")
    shot = os.path.join(base, "menu-account-1.ppm")
    if os.path.isfile(shot):
        acid2.write_png(os.path.join(outdir, "net-retry-account-1.png"), acid2.read_ppm(shot))
        problems += ["account screen: " + p for p in menu_shot_problems(
            shot, plain, os.path.join(REPO, "tests", "osd", "account-retrying-dmg-acid2-640x480.ppm"))]
    else:
        problems.append("no account screenshot")
    problems += secret_problems(log, base, "net retry")
    expected = ("network unavailable (-24)", "login failed: could not connect",
                "Login failed: could not connect", "-> could not connect",
                "-> connection closed without a response",
                "Load failed (-28): Login required",  # the game waited for the login
                "Load failed (-32): connection closed")  # the set's request cut: retried
    problems += ["unexpected: " + n for n in ours_noisy(log) if not any(e in n for e in expected)]
    problems += exit_problems(log, f"--frames {NET_RETRY_FRAMES} done")
    return problems or ("the first bring-up failed (-24), the Achievements screen said "
                        "'Login failed: trying again' (as test_menu draws it); after the pause "
                        "the network came up with the login's retry mid-game, the set's cut "
                        "request was tried again, both unlocks sent")


def run_home_menu(dol, outdir):
    dmg = next(c for c in CASES if c["name"] == "dmg-acid2")
    plain = os.path.join(outdir, "dmg-acid2-efb.ppm")
    if not os.path.isfile(plain):
        return ["no dmg-acid2 framebuffer to compare with (the dmg-acid2 case runs first)"]

    # 1. Opened after frame 30: down, up, HOME. The menu over the paused
    # game, then the game as without the menu.
    base = list_card(None)
    with open(os.path.join(base, "args.txt"), "w") as f:
        # --no-achievements: no "Not logged in" popup over the game's picture.
        f.write(f"--frames {MENU_FRAMES} --test-menu down,up,home --no-achievements "
                f"--test-menu-shot sd:/luwii/menu.ppm --screenshot sd:/luwii/shot.ppm "
                "sd:/luwii/roms/dmg-acid2.gb\n" + " ".join(option_args(dmg["options"])) + "\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "home-menu.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    for line in ("[home] I HOME menu opened", "the game goes on"):
        if line not in log:
            problems.append(f"no '{line}' line")
    # HOME held at the start opens nothing; pressed after frame 30, the
    # menu, once: the HOME that closed it (still held a few polls) does
    # not open it again.
    opened = re.findall(r"\] I HOME menu at frame (\d+) \(HOME \(a test's\)\)", log)
    if len(opened) != 1 or not MENU_FRAME <= int(opened[0]) <= MENU_FRAME + 3:
        problems.append(f"the menu opened at frames {opened}, expected once, just after "
                        f"{MENU_FRAME}")
    if "[home] I chosen:" in log:
        problems.append("an item was chosen: HOME must only resume")
    m = re.search(r"\[home\] I HOME menu closed after (\d+) ms", log)
    if not m or int(m.group(1)) < 500:
        problems.append("the menu did not stay open for its keys (half a second at least)")
    if not re.search(r"\] I frame %d [0-9a-f]{16} " % MENU_FRAMES, log):
        problems.append(f"no 'frame {MENU_FRAMES}' line: the game did not go on to the end")
    if not re.search(r"s in the HOME menu", log) or re.search(r"; 0\.0 s in the HOME menu", log):
        problems.append("the frames line does not count the time in the menu")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {MENU_FRAMES} done")
    shot = os.path.join(base, "menu.ppm")
    ref = os.path.join(REPO, "tests", "osd", "menu-dmg-acid2-640x480.ppm")
    if not os.path.isfile(shot):
        problems.append("the menu's screenshot was not written")
    else:
        acid2.write_png(os.path.join(outdir, "home-menu.png"), acid2.read_ppm(shot))
        problems += menu_shot_problems(shot, plain, ref)
        # Negative control: the plain game is not the menu over it.
        if not menu_shot_problems(plain, plain, ref):
            problems.append("negative control: the game without the menu passed as the menu")
    game = os.path.join(base, "shot.ppm")
    if not os.path.isfile(game):
        problems.append("the game's screenshot was not written")
    elif acid2.read_ppm(game) != acid2.read_ppm(plain):
        problems.append("after Resume, the game's picture differs from the dmg-acid2 case's "
                        "(the menu left on screen?)")
    if problems:
        return problems

    # 2. Reset (down x4, A) in the counter ROM: it boots a second time,
    # counting it in its save, written at exit; its clock (a .rtc set 1000
    # days back, big-endian as the Wii writes it) is kept, not started over
    # (Gambatte's own reset zeroes it: found on a real Wii, #80).
    base = fresh_card()
    with open(os.path.join(base, "roms", "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    srm = os.path.join(base, SAVES, "counter.srm")
    rtc = os.path.join(base, SAVES, "counter.rtc")
    old_clock = int(time.time()) - 1000 * 86400
    os.makedirs(os.path.dirname(rtc), exist_ok=True)
    with open(rtc, "wb") as f:
        f.write(struct.pack(">Q", old_clock))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {MENU_FRAMES} --test-menu down,down,down,down,a\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "home-menu-reset.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"reset: run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    if "[home] I chosen: Reset" not in log or not re.search(r"\] I game reset at frame \d+", log):
        problems.append("no 'chosen: Reset' and 'game reset at frame' lines")
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 2:
        problems.append(f"after a Reset, counter.srm holds {count}, expected 2 (two boots; a "
                        "run without the Reset counts 1, see the battery case)")
    clock = struct.unpack(">Q", open(rtc, "rb").read())[0] if os.path.isfile(rtc) else None
    if clock != old_clock:
        problems.append(f"after a Reset, counter.rtc holds {clock}, not the {old_clock} set "
                        "before: the Reset moved the game's clock")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {MENU_FRAMES} done")
    if problems:
        return problems

    # 3. Quit game, with achievements (the fake server): the counter ROM
    # (unknown to the server) picked, quit from the menu (down x5, A), its
    # save written; the list again, on it; down, A: dmg-acid2, identified
    # and its achievements earned with the same login.
    state = cheevos_live.FakeRA(cheevos_live.rom_hash(cheevos_live.ROM))
    server = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(state))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://127.0.0.1:%d" % server.server_address[1]
    base = fresh_card()
    roms = os.path.join(base, "roms")
    shutil.copy(cheevos_live.ROM, roms)
    with open(os.path.join(roms, "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    with open(os.path.join(base, "retroachievements.cfg"), "w") as f:
        f.write("# LuWii: RetroAchievements login.\nuser=%s\ntoken=%s\n"
                % (cheevos_live.USER, cheevos_live.TOKEN))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {ACH_FRAMES} --test-consoles a --test-list \"a,a|down,a,a\" "
                f"--test-menu down,down,down,down,down,a "
                f"--ra-host {host} --screenshot sd:/luwii/shot.ppm\n"
                + " ".join(option_args(dmg["options"])) + "\n")
    try:
        proc, log = run_dolphin(dol)
    finally:
        server.shutdown()
    with open(os.path.join(outdir, "home-menu-quit.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"quit: run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    order = ["game list: picked counter.gb", "[home] I chosen: Quit game",
             "closing: the battery save", "[ra  ] I game unloaded", "game list: 2 games, starting on counter.gb",
             "game list: picked dmg-acid2.gb", f"] I frame {ACH_FRAMES} "]
    at = 0
    for line in order:
        i = log.find(line, at)
        if i < 0:
            problems.append(f"no '{line}' line after '{order[order.index(line) - 1]}'"
                            if order.index(line) else f"no '{line}' line")
            break
        at = i + len(line)
    srm = os.path.join(base, SAVES, "counter.srm")
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 1:
        problems.append(f"after Quit game, counter.srm holds {count}, expected 1")
    if read_last(base) != "dmg-acid2.gb":
        problems.append(f"last-game/gb.dat holds {read_last(base)!r}, expected 'dmg-acid2.gb'")
    with state.lock:
        granted = sorted(state.granted)
        kinds = [form.get("r") for form, _ in state.everything]
    if kinds.count("login2") != 1:
        problems.append(f"{kinds.count('login2')} logins, expected 1 (the login lasts from game "
                        "to game)")
    if kinds.count("achievementsets") != 2:
        problems.append(f"{kinds.count('achievementsets')} achievement set requests, expected 2 "
                        "(one per game)")
    if granted != sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE]):
        problems.append(f"unlocks sent: {granted}: the second game's achievements did not run")
    if "No achievements for this game" not in log and "has no achievements" not in log:
        problems.append("the counter ROM was not reported as having no achievements")
    # Its two warnings are expected (an unknown game); nothing else.
    problems += ["unexpected: " + n for n in ours_noisy(log)
                 if "Unknown game" not in n and "has no achievements" not in n]
    problems += exit_problems(log, f"--frames {ACH_FRAMES} done")
    game = os.path.join(base, "shot.ppm")
    if not os.path.isfile(game) or acid2.read_ppm(game)[:380] != acid2.read_ppm(plain)[:380]:
        problems.append("the second game's picture (above the popup) differs from the dmg-acid2 "
                        "case's")
    if problems:
        return problems

    # 4. The last achievements' answers late (3 s), saying the game is
    # completed, after Quit game and while the program ends from the list:
    # rc_client reads the current game in that answer, and there is none
    # (cheevos.c keeps the answer: without it, a read near address 0).
    state = cheevos_live.FakeRA(cheevos_live.rom_hash(cheevos_live.ROM))
    state.award_delay, state.award_remaining = 3.0, 0
    server = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(state))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://127.0.0.1:%d" % server.server_address[1]
    base = fresh_card()
    roms = os.path.join(base, "roms")
    shutil.copy(cheevos_live.ROM, roms)
    with open(os.path.join(roms, "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    with open(os.path.join(base, "retroachievements.cfg"), "w") as f:
        f.write("# LuWii: RetroAchievements login.\nuser=%s\ntoken=%s\n"
                % (cheevos_live.USER, cheevos_live.TOKEN))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {ACH_FRAMES} --test-consoles \"a|home\" --test-list \"down,a,a|home\" "
                f"--test-menu down,down,down,down,down,a "
                f"--test-menu-frame 120 --ra-host {host}\n")
    try:
        proc, log = run_dolphin(dol)
    finally:
        server.shutdown()
    with open(os.path.join(outdir, "home-menu-late-unlock.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"late unlock: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    order = ["game list: picked dmg-acid2.gb", "] I POST ", "[home] I chosen: Quit game",
             "[ra  ] I game unloaded", "game list: left without a game",
             "consoles: left without a console", "closing: achievements and the network"]
    at = 0
    for line in order:
        i = log.find(line, at)
        if i < 0:
            problems.append(f"late unlock: no '{line}' line in its place")
            break
        at = i + len(line)
    with state.lock:
        granted = sorted(state.granted)
    if granted != sorted([cheevos_live.ACH_OK, cheevos_live.ACH_WIDE]):
        problems.append(f"late unlock: unlocks sent {granted}")
    if not re.search(r"awardachievement.* -> 200", log[log.find("game list: left without"):]):
        problems.append("late unlock: the unlocks' answers did not come after the game was gone "
                        "(the case tests nothing)")
    problems += ["late unlock, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, "left the consoles screen")
    return problems or ("the menu over the paused game as on the PC, the game dimmed under it, "
                        "untouched after Resume, opened once by HOME (not by one held at the "
                        "start, nor again by the one that closed it); Reset boots the game again; "
                        "Quit game writes the save, goes back to the list, and the next game runs "
                        "with its achievements, logged in once; an unlock answered after its game "
                        "is gone does no harm")


STATES = os.path.join("states", "gb", "gambatte")
STATE_FRAMES = 240
# The details' newer battery save: the HOME menus 7 s apart (the battery
# save then reaches the card well after the state, on FAT's 2 s times).
DETAILS_GAP = 420
DETAILS_FRAMES = 30 + 2 * DETAILS_GAP + 60
HELD_FRAMES = 30 + 3 * DETAILS_GAP + 60


def run_save_states(dol, outdir):
    """Save state, Reset, Load state (#103), each from the HOME menu."""
    base = fresh_card()
    with open(os.path.join(base, "roms", "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    # Opened after frames 30, 90 and 150 (main.c's MENU_TEST_GAP: 60):
    # Save state (down, A, then B: resume); Reset (down x4, A); Load state
    # (down, down, A: the game goes on from the state).
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {STATE_FRAMES} --no-achievements "
                "--test-menu \"down,a,b|down,down,down,down,a|down,down,a\" "
                "--test-menu-shot sd:/luwii/menu.ppm\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "save-states.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = in_order(log, ["[home] I chosen: Save state", "[state] I saved slot 1: ",
                              "[home] I chosen: Reset", "] I game reset at frame",
                              "[home] I chosen: Load state", "[state] I loaded slot 1: ",
                              "] I state loaded at frame"], "save states")
    opened = re.findall(r"\] I HOME menu at frame (\d+)", log)
    if len(opened) != 3:
        problems.append(f"the menu opened {len(opened)} times, expected 3")
    srm = os.path.join(base, SAVES, "counter.srm")
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 1:
        problems.append(f"counter.srm holds {count} at exit, expected 1: the state saved before "
                        "the Reset (a Reset without the load counts 2, see home-menu)")
    state_path = os.path.join(base, STATES, "counter.state1")
    if not os.path.isfile(state_path):
        problems.append(f"no {STATES}/counter.state1 on the card")
    else:
        data = open(state_path, "rb").read()
        size = int.from_bytes(data[12:16], "little") if len(data) >= 16 else 0
        if data[:8] != b"RASTATE\x01" or data[8:12] != b"MEM " or not size or \
                data[16 + ((size + 7) & ~7):][:4] != b"END ":
            problems.append("counter.state1 is not RetroArch's format (RASTATE, MEM, END: no "
                            "achievements here)")
    png = os.path.join(base, STATES, "counter.state1.png")
    if not os.path.isfile(png):
        problems.append("no counter.state1.png: the state has no picture")
    else:
        head = open(png, "rb").read(24)
        w, h = struct.unpack(">II", head[16:24]) if len(head) == 24 else (0, 0)
        if head[:8] != b"\x89PNG\r\n\x1a\n" or (w, h) != (160, 144):
            problems.append(f"counter.state1.png is not a 160x144 PNG ({w}x{h})")
    shot = os.path.join(base, "menu-slot-1.ppm")
    if not os.path.isfile(shot):
        problems.append("the slot box's screenshot (menu-slot-1.ppm) was not written")
    else:
        acid2.write_png(os.path.join(outdir, "save-states-slot.png"), acid2.read_ppm(shot))
        # The box's middle row holds the game's picture (the counter ROM's
        # white screen), not the empty box's dark fill.
        rows = acid2.read_ppm(shot)
        row = rows[120 + 105]
        box = [row[x] for x in range(380, 580)]
        if sum(1 for p in box if p == (0x11, 0x11, 0x11)) > len(box) // 2:
            problems.append("the slot box shows no picture after Save state")
    if not re.search(r"\[save\] I wrote \S+counter\.state1 \(\d+ bytes\) in \d+ ms, on the save "
                     r"writer thread", log):
        problems.append("the state was not written on the save writer's thread")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {STATE_FRAMES} done")
    problems += save_state_no_battery(dol, outdir)
    return problems or ("Save state, Reset, Load state: the save at exit is the state's; the "
                        "state written on the save writer's thread, a game without a battery's "
                        "too")


def run_details(dol, outdir):
    """A game's details (#16, part 2): A in the list opens them; B, HOME and
    Back go back to the list; Play starts the game; Last state starts it from
    its newest save state, before its first frame."""
    base = fresh_card()
    with open(os.path.join(base, "roms", "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    # The list's first showing: the details opened and left by B, by HOME
    # and by Back, then Play. In the game: Save state into slot 1 (frame
    # 30), Quit game (frame 90). The list again: the details, Last state.
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {STATE_FRAMES} --no-achievements --test-consoles a "
                "--test-list \"a,b,a,home,a,right,right,a,a,a|a,right,a\" "
                "--test-menu \"down,a,b|down,down,down,down,down,a\"\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "details.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    none = "game list: details of counter.gb: battery save none, save states 0x000 (newest slot 0)"
    problems = in_order(log, [none, none, "game list: details closed by HOME", none, none,
                              "game list: picked counter.gb", "[home] I chosen: Save state",
                              "[state] I saved slot 1: ", "[home] I chosen: Quit game",
                              "game list: details of counter.gb: battery save yes, save states "
                              "0x001 (newest slot 1)",
                              "game list: Last state, from its save state in slot 1",
                              "[state] I loaded slot 1: ", "last state: Loaded slot 1",
                              "pacing: "], "details")
    # Before the game's first frame: the load comes before the pacing's
    # line (the last before the game's loop) of the second game.
    if log.count("game list: details of counter.gb") != 5:
        problems.append(f"the details opened {log.count('game list: details of counter.gb')} "
                        "times, expected 5 (four in the first showing, one after Quit game)")
    if log.count("game list: picked counter.gb") != 2:
        problems.append("the game was not picked twice (Play, then Last state)")
    # The counter ROM counts each start in its save: Play counts 1, saved
    # in the state; Last state loads the state before the game's first frame,
    # so its start is not counted again (from its beginning: 2).
    srm = os.path.join(base, SAVES, "counter.srm")
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 1:
        problems.append(f"counter.srm holds {count} at exit, expected 1: the state's (2 if "
                        "Last state started the game from its beginning)")
    if "Last state asks first" in log:
        problems.append("Last state asked, though the battery save was not newer than the state")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {STATE_FRAMES} done")
    if problems:
        return problems

    # A battery save newer than the state: Play counts 1; Save state (the
    # battery save written first, so not newer); after DETAILS_GAP frames
    # Reset counts 2, written seconds after the state; Quit game. Last state
    # then says so and asks; B goes back to the details; Last state again,
    # right, A: the state's 1 at exit.
    base = fresh_card()
    srm = os.path.join(base, SAVES, "counter.srm")
    with open(os.path.join(base, "roms", "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {DETAILS_FRAMES} --no-achievements --test-consoles a "
                "--test-list \"a,a|a,right,a,b,a,right,a\" "
                f"--test-menu-gap {DETAILS_GAP} "
                "--test-menu \"down,a,b|down,down,down,down,a|down,down,down,down,down,a\"\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "details-newer.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"newer save: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems = in_order(log, ["game list: picked counter.gb", "[home] I chosen: Save state",
                              "[home] I chosen: Reset", "[home] I chosen: Quit game",
                              "save states 0x001 (newest slot 1); the battery save is newer than "
                              "that state",
                              "game list: Last state asks first",
                              "game list: Last state not asked: back to the details",
                              "game list: Last state asks first",
                              "game list: Last state confirmed: the battery save will be replaced",
                              "game list: Last state, from its save state in slot 1",
                              "[state] I loaded slot 1: ", "pacing: "], "newer save")
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 1:
        problems.append(f"newer save: counter.srm holds {count} at exit, expected 1: the "
                        "state's, once Last state was confirmed")
    problems += ["newer save, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {DETAILS_FRAMES} done")
    if problems:
        return problems

    # A battery save newer than the state but the same as inside it (a
    # state loaded since wrote it), in one run (the card's times hold only
    # within one: Dolphin makes the card again from the folder at each
    # start): Save state (1), Reset (2), Load state (1 again, written over
    # the battery save), Quit game; the details say newer but the one
    # inside the state, and Last state goes at once.
    base = fresh_card()
    srm = os.path.join(base, SAVES, "counter.srm")
    with open(os.path.join(base, "roms", "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {HELD_FRAMES} --no-achievements --test-consoles a "
                "--test-list \"a,a|a,right,a\" "
                f"--test-menu-gap {DETAILS_GAP} "
                "--test-menu \"down,a,b|down,down,down,down,a|down,down,a|"
                "down,down,down,down,down,a\"\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "details-held.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"held save: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems = in_order(log, ["[home] I chosen: Save state", "[home] I chosen: Reset",
                              "[home] I chosen: Load state", "[home] I chosen: Quit game",
                              "the battery save is newer than that state, but the one inside it",
                              "game list: Last state, from its save state in slot 1",
                              "[state] I loaded slot 1: "], "held save")
    if "Last state asks first" in log:
        problems.append("held save: Last state asked, though the battery save was the state's")
    count = battery_rom.counter(open(srm, "rb").read()) if os.path.isfile(srm) else None
    if count != 1:
        problems.append(f"held save: counter.srm holds {count} at exit, expected 1")
    problems += ["held save, unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {HELD_FRAMES} done")
    return problems or ("the details opened by A and left by B, HOME and Back; Play; Last state "
                        "loaded slot 1 before the first frame (the save at exit is the state's); "
                        "with a battery save newer than the state, Last state asked, B went back, "
                        "Last state confirmed loaded it; that save, newer but the state's, asked "
                        "nothing")


def save_state_no_battery(dol, outdir):
    """A game without save RAM (dmg-acid2) writes its state on the save
    writer's thread too: the menu keeps reading the Wii Remote."""
    base = fresh_card()
    shutil.copy(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"), os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write("--frames 90 --no-achievements --test-menu \"down,a,b\"\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "save-states-no-battery.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"no battery: run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = []
    if not re.search(r"\[save\] I wrote \S+dmg-acid2\.state1 \(\d+ bytes\) in \d+ ms, on the "
                     r"save writer thread", log):
        problems.append("no battery: the state was not written on the save writer's thread")
    if "[state] I saved slot 1: " not in log:
        problems.append("no battery: slot 1 was not saved")
    if not os.path.isfile(os.path.join(base, STATES, "dmg-acid2.state1.png")):
        problems.append("no battery: no dmg-acid2.state1.png")
    problems += ["no battery, unexpected: " + n for n in ours_noisy(log)]
    problems += ["no battery: " + p for p in exit_problems(log, "--frames 90 done")]
    return problems


def run_null_read(dol, outdir):
    """Positive control of the invalid-access check: a read of address 0 at
    frame 60 (--test-null-read) must be caught, as a problem, while the
    program logs. Consumes that one problem (expected here)."""
    rom = cheevos_live.ROM
    base = fresh_card()
    shutil.copy(rom, os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write("--frames 120 --test-null-read\n")
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "null-read.log"), "w") as f:
        f.write(log)
    caught = [p for p in RUN_ACCESSES["problems"]
              if "invalid read of 0x00000000" in p and "while the program logged" in p]
    others = [p for p in RUN_ACCESSES["problems"] if p not in caught]
    RUN_ACCESSES["problems"].clear()
    problems = others
    if len(caught) != 1:
        problems.append(f"{len(caught)} invalid reads of address 0 caught while the program "
                        "logged, expected 1 (the check is blind)")
    if proc.returncode != 0 or "timed out" in proc.stderr:
        problems.append(f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit")
    if "] I exit: --frames 120 done" not in log:
        problems.append("no 'exit: --frames 120 done' line: the run did not go on after the read")
    return problems or f"a read of address 0 mid-game caught: {caught[0]}; the run went on"


def planted_line(path, mark):
    """The line of path that holds mark (a planted fault's)."""
    with open(path) as f:
        return next(n for n, line in enumerate(f, 1) if mark in line)


# The crash screen's rows whose text depends on the run: the report's
# name (its number) and the technical lines (addresses, build).
CRASH_RUN_ROWS = ((138, 154), (300, 372))


def crash_luma(r, g, b):
    """crash.c's yuyv(): the luma the Wii writes for a pixel."""
    return min(255, max(0, ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16))


def read_yuy2(path):
    """--test-crash-shot's file: (width, height, bytes)."""
    with open(path, "rb") as f:
        data = f.read()
    head, _, body = data.partition(b"\n")
    magic, w, h = head.split()
    if magic != b"LUWII-YUY2" or len(body) != int(w) * int(h) * 2:
        raise ValueError(f"{path}: not a whole YUY2 picture")
    return int(w), int(h), body


def yuy2_rows(w, h, body):
    """The YUY2 picture back to RGB rows (as video.c's TV screenshot)."""
    rows = []
    for y in range(h):
        row = []
        for x in range(0, w, 2):
            q = body[(y * w + x) * 2:(y * w + x) * 2 + 4]
            cb, cr = q[1] - 128, q[3] - 128
            for luma in (q[0] - 16, q[2] - 16):
                row.append(tuple(min(255, max(0, c >> 8)) for c in (
                    298 * luma + 409 * cr + 128, 298 * luma - 100 * cb - 208 * cr + 128,
                    298 * luma + 516 * cb + 128)))
        rows.append(row)
    return rows


def crash_screen_mismatches(w, h, body, ref_name):
    """Pixels whose luma differs (by more than 1) from the reference's,
    outside the rows that depend on the run."""
    ref = acid2.read_ppm(os.path.join(REPO, "tests", "osd", ref_name))
    if (w, h) != (len(ref[0]), len(ref)):
        return w * h
    bad = 0
    for y in range(h):
        if any(a <= y < b for a, b in CRASH_RUN_ROWS):
            continue
        for x in range(w):
            if abs(body[(y * w + x) * 2] - crash_luma(*ref[y][x])) > 1:
                bad += 1
    return bad


def check_crash_screen(path, outdir):
    """The TV's picture after the crash: crash-saved's, pixel for pixel in
    luma (the chroma is shared by two pixels), but for the rows of the
    run; there, the report's name in gold and the technical lines dim.
    Negative control: the "not saved" screen must not match."""
    try:
        w, h, body = read_yuy2(path)
    except (OSError, ValueError) as e:
        return [f"the crash screen: {e}"]
    acid2.write_png(os.path.join(outdir, "crash-screen.png"), yuy2_rows(w, h, body))
    problems = []
    bad = crash_screen_mismatches(w, h, body, "crash-saved-640x480.ppm")
    if bad:
        problems.append(f"the crash screen differs from crash-saved-640x480.ppm in {bad} "
                        "pixels (see crash-screen.png)")
    if not crash_screen_mismatches(w, h, body, "crash-not-saved-640x480.ppm"):
        problems.append("the crash screen also matches the 'not saved' one: the check is blind")
    if (w, h) == (640, 480):
        gold, dim = crash_luma(0xFC, 0xA0, 0x44), crash_luma(0x7A, 0x6A, 0x5A)

        def count(y0, y1, luma):
            return sum(1 for y in range(y0, y1) for x in range(w)
                       if body[(y * w + x) * 2] == luma)
        if count(138, 154, gold) < 100:
            problems.append("the crash screen does not name the report in gold")
        if count(300, 372, dim) < 500:
            problems.append("the crash screen has no technical lines")
    return problems


def run_crash(dol, outdir):
    """#39: a null-pointer write at frame 60 of a game (--test-crash), with
    Dolphin's MMU on (as a Wii: the CPU's exception, not a warning), leaves
    luwii/crash/1.txt: the version, this build, the core, a DSI at address
    0 in the main thread, the registers, the stack and the log's last lines
    (the game loaded); tools/symbolize.py with build/wii/luwii.elf names
    the planted line (crash.c) and play_game as its caller; and, with no
    one watching (--frames), the program goes back to the loader by
    itself. Its screen (--test-crash-shot, the TV's framebuffer) is
    crash-saved-640x480.ppm's but for the report's number and the
    technical lines. The next start says so (a warning naming the report) and
    writes noticed.dat; the start after it says nothing (negative control),
    and no run without the crash writes a report."""
    base = fresh_card()
    shutil.copy(os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb"),
                os.path.join(base, "roms"))
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write("--frames 300 --no-achievements --test-crash "
                "--test-crash-shot sd:/luwii/crash-shot.yuy2\n")
    proc, log = run_dolphin(dol, mmu=True)
    with open(os.path.join(outdir, "crash.log"), "w") as f:
        f.write(log)
    # Dolphin may also note the write it turned into the exception.
    RUN_ACCESSES["problems"][:] = [p for p in RUN_ACCESSES["problems"]
                                   if "invalid write of 0x00000000" not in p]
    problems = []
    if proc.returncode != 0 or "timed out" in proc.stderr:
        problems.append(f"run-dolphin.sh failed ({proc.returncode}) or the program did not "
                        "go back to the loader after the crash")
    report_path = os.path.join(base, "crash", "1.txt")
    if not os.path.isfile(report_path):
        return problems + ["no luwii/crash/1.txt after the crash"]
    report = open(report_path, errors="replace").read()
    shutil.copy(report_path, os.path.join(outdir, "crash-report.txt"))
    elf = os.path.splitext(dol)[0] + ".elf"
    build = subprocess.run(["git", "describe", "--always", "--dirty", "--abbrev=12"], cwd=REPO,
                           capture_output=True, text=True).stdout.strip()
    for want in ("LuWii stopped working", "\nplatform: wii\n", f"\nbuild: {build}\n",
                 "\ncore: gambatte\n", "\nwhat: DSI (a bad memory access)\n",
                 "\nthread: main\n", "\naddress: 00000000\n", "\npc: 8", "\nstack: 8",
                 "  lr   8", "  dsisr ", "] I loaded sd:/luwii/roms/dmg-acid2.gb",
                 "end of the report\n"):
        if want not in report:
            problems.append(f"the report has no {want.strip()!r}")
    if "] I exit:" in log:
        problems.append("an 'exit:' line after the crash: the program went on")
    s = subprocess.run([sys.executable, os.path.join(REPO, "tools", "symbolize.py"), report_path,
                        elf], capture_output=True, text=True)
    with open(os.path.join(outdir, "crash-symbolized.txt"), "w") as f:
        f.write(s.stdout + s.stderr)
    line = planted_line(os.path.join(REPO, "src", "platform", "wii", "crash.c"),
                        "the planted crash")
    pc = next((l for l in s.stdout.splitlines() if l.startswith("pc ")), "")
    if s.returncode != 0:
        problems.append(f"symbolize.py failed: {s.stderr.strip()}")
    elif not re.search(rf"\blw_wii_crash_test\s+src/platform/wii/crash\.c:{line}\b", pc):
        problems.append(f"symbolize.py's pc is not crash.c:{line}: {pc!r}")
    elif not re.search(r"\bplay_game\s+src/platform/wii/main\.c:\d+", s.stdout):
        problems.append("symbolize.py does not name play_game among the callers")
    problems += check_crash_screen(os.path.join(base, "crash-shot.yuy2"), outdir)
    if problems:
        return problems

    # The next start says so, once.
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write("--frames 30 --no-achievements\n")
    for run in ("next", "after"):
        if os.path.exists(sd_image()):
            os.remove(sd_image())
        proc, log = run_dolphin(dol)
        with open(os.path.join(outdir, f"crash-{run}.log"), "w") as f:
            f.write(log)
        said = "[crash] W LuWii stopped working in an earlier run: its report is " \
               "luwii/crash/1.txt" in log
        if run == "next" and not said:
            problems.append("the start after the crash did not name its report")
        if run == "after" and said:
            problems.append("the report was named again at the start after (noticed.dat)")
        problems += [f"{run} start, unexpected: " + n for n in ours_noisy(log)
                     if "LuWii stopped working" not in n]
        problems += exit_problems(log, "--frames 30 done")
        if run == "next":
            rec = open(os.path.join(base, "crash", "noticed.dat"), "rb").read() \
                if os.path.isfile(os.path.join(base, "crash", "noticed.dat")) else b""
            if rec.rstrip(b"\0") != b"1":
                problems.append(f"noticed.dat holds {rec!r}, expected 1")
    if os.path.exists(os.path.join(base, "crash", "2.txt")):
        problems.append("a run without a crash wrote luwii/crash/2.txt")
    return problems or (f"the planted write reported (crash.c:{line}, called by play_game), "
                        "its screen as test_crash draws it, back to the loader; the next start named the report, the one "
                        "after did not")


def run_rom_folders(dol, outdir):
    """Games in a folder per console (#113): luwii/roms/gb, a NES folder
    set in settings.cfg (in place of luwii/roms/nes), and luwii/roms itself,
    a name in two of them listed once; then a folder set that cannot be
    read, said on its card."""
    nes = os.path.join(outdir, "rom-folders-nestest.nes")
    with open(nes, "wb") as f:
        f.write(nes_rom.make_rom())
    dmg = os.path.join(acid2.ROMS, "dmg-acid2", "dmg-acid2.gb")
    base = fresh_card()
    roms = os.path.join(base, "roms")
    sd = os.path.dirname(base)
    collection = os.path.join(sd, "collection", "nes")
    os.makedirs(os.path.join(roms, "gb"))
    os.makedirs(os.path.join(roms, "nes"))
    os.makedirs(collection)
    # luwii/roms/gb: cgb-acid2.gbc, dmg-acid2.gb, and a NES game (not its).
    shutil.copy(os.path.join(acid2.ROMS, "cgb-acid2", "cgb-acid2.gbc"), os.path.join(roms, "gb"))
    shutil.copy(dmg, os.path.join(roms, "gb"))
    shutil.copy(nes, os.path.join(roms, "gb", "misplaced.nes"))
    # luwii/roms (v0.1 and v0.2's): dmg-acid2.gb again (listed once, from
    # roms/gb), counter.gb.
    shutil.copy(dmg, roms)
    with open(os.path.join(roms, "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    # The NES folder set by hand: nestest.nes, and a zip holding a Game Boy
    # game (left out). luwii/roms/nes is not read once a folder is set.
    shutil.copy(nes, os.path.join(collection, "nestest.nes"))
    with zipfile.ZipFile(os.path.join(collection, "gb-inside.zip"), "w") as z:
        z.write(dmg, "dmg-acid2.gb")
    shutil.copy(nes, os.path.join(roms, "nes", "not-read.nes"))
    with open(os.path.join(base, "settings.cfg"), "w") as f:
        f.write("# LuWii settings\nachievements=off\nroms.nes=sd:/collection/nes/\n")
    # Consoles: A (the Game Boy); its list (cgb-acid2.gbc, counter.gb,
    # dmg-acid2.gb): down, down, A; Quit game; the list again: HOME; the
    # consoles, on the Game Boy: right, A (the NES); its list: A.
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --no-achievements --test-consoles \"a|right,a\" "
                f"--test-list \"down,down,a,a|home|a,a\" --test-menu down,down,down,down,down,a\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "rom-folders.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"run-dolphin.sh failed ({proc.returncode}) or the program did not exit"]
    problems = in_order(log, [
        "settings: the nes games in sd:/collection/nes",
        "consoles: Game Boy, 3 games", "consoles: NES, 1 game", "consoles: picked Game Boy",
        "game list: 3 games, starting on cgb-acid2.gbc", "game list: picked dmg-acid2.gb",
        "loaded sd:/luwii/roms/gb/dmg-acid2.gb with gambatte", "[home] I chosen: Quit game",
        "game list: left without a game", "consoles: picked NES",
        "game list: 1 games, starting on nestest.nes", "game list: picked nestest.nes",
        "loaded sd:/collection/nes/nestest.nes with fceumm", f"] I frame {LIST_FRAMES} "],
        "the folders")
    for line in ("sd:/luwii/roms/dmg-acid2.gb: listed from luwii/roms/gb",
                 "left out: gb-inside.zip (no NES game inside)",
                 "1 file in sd:/luwii/roms/gb left out: another console's games"):
        if line not in log:
            problems.append(f"no '{line}' line")
    if "not-read.nes" in log:
        problems.append("luwii/roms/nes was read, with a NES folder set")
    # The NES folder's zip in an index of its own (luwii/roms has none).
    if not os.path.isfile(os.path.join(base, "cache", "zips-nes.txt")):
        problems.append("luwii/cache/zips-nes.txt was not written")
    if read_last(base, "gb") != "dmg-acid2.gb" or read_last(base, "nes") != "nestest.nes":
        problems.append(f"last games: Game Boy {read_last(base, 'gb')!r}, NES "
                        f"{read_last(base, 'nes')!r}; expected dmg-acid2.gb, nestest.nes")
    problems += ["unexpected: " + n for n in ours_noisy(log)]
    problems += exit_problems(log, f"--frames {LIST_FRAMES} done")
    if problems:
        return problems

    # A NES folder set that cannot be read (Dolphin has no USB drive): its
    # card says so when selected (the last console, the NES), pixel for
    # pixel test_console_list's consoles-problem-640x480.ppm; its games in
    # luwii/roms still listed and played.
    base = fresh_card()
    roms = os.path.join(base, "roms")
    shutil.copy(dmg, roms)
    shutil.copy(os.path.join(acid2.ROMS, "cgb-acid2", "cgb-acid2.gbc"), roms)
    with open(os.path.join(roms, "counter.gb"), "wb") as f:
        f.write(battery_rom.make_rom())
    shutil.copy(nes, os.path.join(roms, "nestest.nes"))
    shutil.copy(nes, os.path.join(roms, "other.nes"))
    with open(os.path.join(base, "last-console.dat"), "wb") as f:
        f.write(b"nes".ljust(LIST_CONSOLE_BYTES, b"\0"))
    with open(os.path.join(base, "settings.cfg"), "w") as f:
        f.write("achievements=off\nroms.nes=usb:/roms/nes\n")
    with open(os.path.join(base, "args.txt"), "w") as f:
        f.write(f"--frames {LIST_FRAMES} --no-achievements --test-consoles held-a,a "
                f"--test-consoles-shot sd:/luwii/consoles.ppm --test-list a,a\n")
    if os.path.exists(sd_image()):
        os.remove(sd_image())
    proc, log = run_dolphin(dol)
    with open(os.path.join(outdir, "rom-folders-problem.log"), "w") as f:
        f.write(log)
    if proc.returncode != 0 or "timed out" in proc.stderr:
        return [f"folder not read: run-dolphin.sh failed ({proc.returncode}) or no exit"]
    problems = in_order(log, [
        "usb:/roms/nes (roms.nes in settings.cfg) cannot be read",
        "consoles: NES, 2 games", "consoles: starting on NES", "consoles: picked NES",
        "game list: 2 games, starting on nestest.nes", "loaded sd:/luwii/roms/nestest.nes with fceumm",
        f"] I frame {LIST_FRAMES} "], "folder not read")
    problems += screen_problems(os.path.join(base, "consoles.ppm"),
                                os.path.join(REPO, "tests", "osd", "consoles-problem-640x480.ppm"), outdir)
    problems += ["folder not read, unexpected: " + n for n in ours_noisy(log)
                 if "cannot be read" not in n]
    problems += exit_problems(log, f"--frames {LIST_FRAMES} done")
    return problems or ("each console's folder read, then luwii/roms; a name in both listed once, "
                        "from the console's; a NES folder set in settings.cfg read in place of "
                        "luwii/roms/nes, a Game Boy zip in it left out, its game played from "
                        "there; one that cannot be read said on its card, pixel for pixel "
                        "consoles-problem-640x480.ppm, the NES games of luwii/roms still played")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--dol", required=True, help="build/wii/luwii.dol")
    ap.add_argument("--runner", required=True, help="build/linux/luwii-headless")
    ap.add_argument("--out", required=True, help="folder for logs and pictures")
    ap.add_argument("--only", help="these cases only, comma-separated (while working on one; "
                    "the menu cases need dmg-acid2's picture: name it too)")
    opts = ap.parse_args()
    if shutil.which("flatpak") is None or subprocess.run(
            ["flatpak", "info", APP], capture_output=True).returncode != 0:
        print(f"dolphin: the {APP} Flatpak is not installed")
        return 1
    os.makedirs(opts.out, exist_ok=True)
    stale = os.path.join(opts.out, "dmg-acid2-efb.ppm")  # made again by the dmg-acid2 case
    if os.path.exists(stale):
        os.remove(stale)
    dol = os.path.abspath(opts.dol)
    runs = [(c["name"], lambda c=c: run_case(c, dol, opts.runner, opts.out)) for c in CASES]
    runs += [("scalers", run_scalers),
             ("no-game", run_no_game), ("achievements", run_achievements),
             ("power-cut", run_power_cut), ("net-stall", run_net_stall),
             ("slow-frame", run_slow_frame), ("slow-card", run_slow_card),
             ("battery", run_battery), ("pad-dropout", run_pad_dropout),
             ("overlay", run_overlay), ("null-read", run_null_read),
             ("crash", run_crash),
             ("big-set", run_big_set), ("big-set-inline", run_big_set_inline),
             ("slow-set", run_slow_set), ("game-list", run_game_list),
             ("covers", run_covers),
             ("zip-game", run_zip_game), ("consoles", run_consoles),
             ("rom-folders", run_rom_folders),
             ("bench", lambda d, o: run_bench(d, o, opts.runner)),
             ("home-menu", run_home_menu), ("save-states", run_save_states),
             ("details", run_details),
             ("home-login", run_home_login), ("net-retry", run_net_retry)]
    if opts.only:
        only = opts.only.split(",")
        unknown = [n for n in only if n not in [name for name, _ in runs]]
        if unknown:
            print(f"dolphin: no case {', '.join(unknown)}")
            return 1
        runs = [(name, run) for name, run in runs if name in only]
    results = []
    for name, run in runs:
        RUN_ACCESSES["problems"].clear()
        RUN_ACCESSES["known"].clear()
        result = run() if name in (c["name"] for c in CASES) else run(dol, opts.out)
        if RUN_ACCESSES["problems"]:
            result = (result if isinstance(result, list) else []) + RUN_ACCESSES["problems"]
        if RUN_ACCESSES["known"]:
            note = (f"note: Dolphin's known exit fault (#84) in {len(RUN_ACCESSES['known'])} "
                    f"run(s), after the last log line: {RUN_ACCESSES['known'][0]}")
            result = result + "; " + note if isinstance(result, str) else result + [note]
        results.append((name, result))
    failed = 0
    for name, result in results:
        if isinstance(result, str):
            print(f"PASS {name}: {result}")
        else:
            failed += 1
            print(f"FAIL {name}:")
            for p in result:
                print("  - " + p)
    print(f"{len(results) - failed}/{len(results)} passed; logs and pictures in {opts.out}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
