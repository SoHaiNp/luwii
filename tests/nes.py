#!/usr/bin/env python3
"""The NES core's tests (#15), with the ROM of tests/nes_rom.py (ours: a
picture whose every pixel is known, a boot counter in battery save RAM).

On Linux (make test, CORE_TESTS of cores/fceumm.mk):

  - picture: the headless runner's last frame against the picture drawn
    by tests/nes_rom.py. The core's palette is its own, so the check is on
    which pixels share a colour: each of the picture's colour numbers must
    come out as one colour, a different one for each number. Negative
    controls: the reference one tile off, and with one cell changed, must
    each be caught;
  - picture-sdl2: the same through the SDL2 program's window (SDL's dummy
    drivers): a 4x window is 1170x896, the picture at FCEUmm's 8:7 (#106:
    its height 4x, its width 1.306 times it), every NES pixel one colour
    wherever it fills a whole window pixel; found at the width before #106
    (square pixels) it must fail;
  - battery: each run with --save-dir adds one to the counter (the save
    RAM is loaded and written); without --save-dir nothing is written; the
    SDL2 program writes next to the ROM;
  - achievements: against tests/cheevos_live.py's fake server, a made-up
    set for the ROM (console 7, NES): one achievement on work RAM ($0010)
    and one on the cartridge's save RAM ($6000-$6002) unlock, the same two
    addresses compared with wrong values never do (negative controls: the
    memory is really read, through the core's memory map); rcheevos sees
    the NES's 64 KB; the User-Agent names the core;
  - zip: the ROM in a .zip (a readme first) gives the same picture and the
    same hash for the achievements as loose (#107: the game handed to the
    core in memory), and shares the loose game's save. Negative control:
    with --test-no-game-info-ext (as before #107) it fails to load.

In Dolphin (--dol, make test-dolphin CORE=fceumm): the Wii program runs the
ROM twice from the card, then the same ROM in a zip: the framebuffer's
picture against the reference (as above), at 8:7 on the Wii's pixels
(640x448 at (0,16), the log's 'picture:' line saying so; not at the width
before #106), the counter 1, 2, 3 in
luwii/saves/nes/fceumm (#109; the writer thread; the zip shares the loose
game's save) while saves of the same name in luwii/saves, where v0.1.0
kept the Game Boy's, and in luwii/saves/gb/gambatte stay untouched and
unread, the
same last frame each time, and every run ends by itself.

    python3 tests/nes.py --runner build/linux/luwii-headless-fceumm \\
        --sdl2 build/linux/luwii-sdl2-fceumm --out build/test-output/nes
    python3 tests/nes.py --dol build/wii/luwii-fceumm.dol \\
        --runner build/linux/luwii-headless-fceumm --out build/test-output/dolphin-nes

Python standard library only.
"""
import argparse
import hashlib
import math
import os
import re
import shutil
import subprocess
import sys
import threading
import zipfile
from http.server import ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import acid2  # noqa: E402  (PPM/PNG reading, finding the picture in a window)
import cheevos_live  # noqa: E402  (the fake RetroAchievements server)
import nes_rom  # noqa: E402

FRAMES = 60
ROM_NAME = "nestest.nes"
NES_CONSOLE = 7
ACH_RAM = 701        # $0010 = $42: true
ACH_RAM_NEVER = 702  # $0010 = $43: never
ACH_SRAM = 703       # $6000-$6002 = 1, "L", "W" (a fresh save): true
ACH_SRAM_NEVER = 704  # $6001 = "M": never
UA_RE = re.compile(r"^LuWii/\d+\.\d+\.\d+ \(Linux\) fceumm_libretro/SVN-[0-9a-f]{7,} rcheevos/\d+\.\d+(\.\d+)?$")


def run(cmd, env=None, timeout=60):
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout,
                          env=dict(os.environ, **(env or {})))
    return proc.returncode, proc.stdout + proc.stderr


def fresh(out, name):
    """A new folder with the ROM in it; returns (folder, rom)."""
    d = os.path.join(out, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    rom = os.path.join(d, ROM_NAME)
    with open(rom, "wb") as f:
        f.write(nes_rom.make_rom())
    return d, rom


def ra_hash(rom):
    """RetroAchievements' hash of a NES game: the MD5 of the game without its
    16-byte iNES header (rcheevos' rhash)."""
    with open(rom, "rb") as f:
        data = f.read()
    return hashlib.md5(data[16:] if data[:4] == b"NES\x1a" else data).hexdigest()


def counter_in(path):
    if not os.path.isfile(path):
        return None
    with open(path, "rb") as f:
        return nes_rom.counter(f.read())


# --- the picture ---------------------------------------------------------

def reference(game_w, game_h):
    """The expected colour numbers, cut to what the core shows: the NES
    draws 256x240; a core may leave out the same number of lines (or
    columns) at each edge (FCEUmm: 8 lines, 256x224)."""
    full = nes_rom.expected()
    if game_w > 256 or game_h > 240 or (256 - game_w) % 2 or (240 - game_h) % 2:
        raise ValueError(f"a {game_w}x{game_h} picture is not the NES's 256x240 cut evenly")
    x0, y0 = (256 - game_w) // 2, (240 - game_h) // 2
    return [row[x0:x0 + game_w] for row in full[y0:y0 + game_h]]


def compare(game, ref):
    """Pixels that break "one colour per colour number, a different one for
    each": (count, first few). Each number's colour is the one most of its
    pixels have."""
    seen = {}
    for grow, rrow in zip(game, ref):
        for px, n in zip(grow, rrow):
            seen.setdefault(n, {}).setdefault(px, 0)
            seen[n][px] += 1
    colour = {n: max(c, key=c.get) for n, c in seen.items()}
    problems = []
    by_colour = {}
    for n, c in colour.items():
        by_colour.setdefault(c, []).append(n)
    for c, ns in by_colour.items():
        if len(ns) > 1:
            problems.append(f"colour numbers {', '.join('$%02X' % n for n in sorted(ns))} all show as {c}")
    bad, first = 0, []
    for y, (grow, rrow) in enumerate(zip(game, ref)):
        for x, (px, n) in enumerate(zip(grow, rrow)):
            if px != colour[n]:
                bad += 1
                if len(first) < 3:
                    first.append(f"({x},{y}) {px}, expected {colour[n]} (colour ${n:02X})")
    if len(game) != len(ref) or any(len(g) != len(r) for g, r in zip(game, ref)):
        problems.append("the picture's size differs from the reference's")
    return bad + len(problems), problems + first


def picture_problems(game):
    """The picture against the reference, and the negative controls."""
    h, w = len(game), len(game[0])
    try:
        ref = reference(w, h)
    except ValueError as e:
        return [str(e)]
    bad, first = compare(game, ref)
    if bad:
        return [f"{bad} pixels differ from the reference; first: " + "; ".join(first)]
    shifted = [row[8:] + row[:8] for row in ref]           # one tile to the left
    if not compare(game, shifted)[0]:
        return ["negative control: the reference one tile off matched"]
    changed = [list(row) for row in ref]
    cx, cy = 5 * 8, 5 * 8                                  # one cell: a solid colour instead
    for y in range(cy, cy + 8):
        for x in range(cx, cx + 8):
            changed[y][x] = nes_rom.BG_PALETTES[0] if ref[cy][cx] != nes_rom.BG_PALETTES[0] \
                else nes_rom.BG_PALETTES[1]
    cbad = compare(game, changed)[0]
    if not cbad:
        return ["negative control: the reference with one cell changed matched"]
    return []


def case_picture(runner, sdl2, out):
    d, rom = fresh(out, "picture")
    ppm = os.path.join(d, "last.ppm")
    code, text = run([runner, "--frames", str(FRAMES), "--dump", ppm, rom])
    if code != 0 or not os.path.isfile(ppm):
        return [f"the runner failed ({code}):\n{text}"]
    game = acid2.read_ppm(ppm)
    acid2.write_png(os.path.join(out, "picture.png"), game)
    problems = picture_problems(game)
    return problems or (f"{len(game[0])}x{len(game)}, every pixel as drawn; the reference one tile "
                        f"off, and with one cell changed, caught")


def nes_aspect(w, h):
    """FCEUmm's ratio at its default "8:7 PAR" (its NES_8_7_PAR): the
    picture's width over its height on a TV, 1.306 for 256x224."""
    return w * (8 / 7) / h


WII_PIXEL = 10 / 11  # a Wii pixel's width over its height on a 4:3 TV (480i, #106)


def shaped_problems(screen, w, h, pixel_aspect):
    """The picture found at the core's shape (#106) and checked; then the
    negative control: found as before #106 (square pixels at a whole
    scale), it must not pass."""
    try:
        game = acid2.shrink(acid2.find_shaped(screen, w, h, nes_aspect(w, h), pixel_aspect), w, h)
    except ValueError as e:
        return [str(e)]
    problems = picture_problems(game)
    try:
        old = acid2.shrink(acid2.find_shaped(screen, w, h, w / h, 1.0), w, h)
        if not picture_problems(old):
            problems.append("negative control: the picture also passed at the width before #106")
    except ValueError:
        pass
    return problems


def case_picture_sdl2(runner, sdl2, out):
    if not sdl2:
        return "skipped (no --sdl2)"
    d, rom = fresh(out, "picture-sdl2")
    shot = os.path.join(d, "window.ppm")
    env = {"SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"}
    code, text = run([sdl2, "--fast", "--frames", str(FRAMES), "--no-audio", "--no-achievements",
                      "--save-dir", d, "--screenshot", shot, rom], env)
    if code != 0 or not os.path.isfile(shot):
        return [f"the SDL2 program failed ({code}):\n{text}"]
    window = acid2.read_ppm(shot)
    acid2.write_png(os.path.join(out, "picture-sdl2.png"), window)
    m = re.search(r"loaded .*: (\d+)x(\d+) ", text)
    if not m:
        return ["no 'loaded' line with the picture's size"]
    w, h = int(m.group(1)), int(m.group(2))
    ww, wh = len(window[0]), len(window)
    want_w = math.floor(4 * h * nes_aspect(w, h) + 0.5)
    if (ww, wh) != (want_w, 4 * h):  # the default --scale 4: 1170x896
        return [f"window {ww}x{wh}: a 4x NES window is {want_w}x{4 * h} (its height 4x, "
                "its width 8:7)"]
    problems = ["window: " + p for p in shaped_problems(window, w, h, 1.0)]
    x0, y0, pw, ph, _ = acid2.picture_rect(w, h, nes_aspect(w, h), ww, wh)
    return problems or (f"window {ww}x{wh}, the picture {pw}x{ph} at 8:7 as drawn; at the width "
                        "before #106 it fails")


# --- the battery save ----------------------------------------------------

def case_battery(runner, sdl2, out):
    d, rom = fresh(out, "battery")
    saves = os.path.join(d, "saves")
    os.makedirs(saves)
    srm = os.path.join(saves, "nestest.srm")
    problems = []
    for n in (1, 2, 3):
        code, text = run([runner, "--frames", str(FRAMES), "--save-dir", saves, rom])
        if code != 0:
            return [f"run {n} failed ({code}):\n{text}"]
        if counter_in(srm) != n:
            problems.append(f"after run {n}: counter {counter_in(srm)} in {srm}")
    size = os.path.getsize(srm) if os.path.isfile(srm) else 0
    if size != nes_rom.SAVE_RAM_SIZE:
        problems.append(f"the .srm has {size} bytes, not {nes_rom.SAVE_RAM_SIZE}")
    code, text = run([runner, "--frames", str(FRAMES), rom])
    if code != 0:
        problems.append(f"the run without --save-dir failed ({code})")
    extra = sorted(set(os.listdir(d)) - {ROM_NAME, "saves"})
    if extra or counter_in(srm) != 3:
        problems.append(f"without --save-dir, something was written: {extra}, counter {counter_in(srm)}")
    if sdl2:
        env = {"SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"}
        code, text = run([sdl2, "--fast", "--frames", str(FRAMES), "--no-audio", "--no-achievements",
                          rom], env)
        if code != 0 or counter_in(os.path.join(d, "nestest.srm")) != 1:
            problems.append(f"the SDL2 program: no save next to the ROM (exit {code}, counter "
                            f"{counter_in(os.path.join(d, 'nestest.srm'))})")
    return problems or "the counter went 1, 2, 3 in 8 KB of save RAM; nothing written without --save-dir" + \
        ("; the SDL2 program saves next to the ROM" if sdl2 else "")


def case_save_state(runner, sdl2, out):
    """A save state (#103) holds the save RAM of its moment: saved after
    frame 30 (one boot counted), the game reset after frame 60 (two), the
    state loaded after frame 90: one again at exit."""
    d, rom = fresh(out, "save-state")
    saves, states = os.path.join(d, "saves"), os.path.join(d, "states")
    os.makedirs(saves)
    srm = os.path.join(saves, "nestest.srm")
    problems = []
    for load, want in (("90", 1), ("0", 2)):  # without the load: the negative control
        for name in os.listdir(saves):
            os.remove(os.path.join(saves, name))
        code, text = run([runner, "--frames", "120", "--save-dir", saves, "--state-dir", states,
                          "--test-state", "30," + load, "--test-reset-frame", "60", rom])
        if code != 0:
            return [f"--test-state 30,{load} failed ({code}):\n{text}"]
        if counter_in(srm) != want:
            problems.append(f"--test-state 30,{load}: counter {counter_in(srm)}, expected {want}")
    state = os.path.join(states, "nestest.state1")
    data = open(state, "rb").read() if os.path.isfile(state) else b""
    if data[:12] != b"RASTATE\x01MEM ":
        problems.append("nestest.state1 is missing or not RetroArch's format")
    png = os.path.join(states, "nestest.state1.png")
    head = open(png, "rb").read(24) if os.path.isfile(png) else b""
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        problems.append("nestest.state1.png is missing or not a PNG")
    return problems or (f"the state ({len(data)} bytes, RASTATE) brought the save RAM back to "
                        "its moment; without the load, the Reset's count stays")


# --- the achievements ----------------------------------------------------

def nes_set(md5, many=False, big=False):
    ach = cheevos_live.achievement
    return {
        "Success": True, "GameId": 9007, "Title": "NES test", "ConsoleId": NES_CONSOLE,
        "ImageIconUrl": "http://127.0.0.1/none.png", "RichPresenceGameId": 9007,
        "RichPresencePatch": "",
        "Sets": [{
            "AchievementSetId": 7, "GameId": 9007, "Title": None, "Type": "core",
            "ImageIconUrl": "http://127.0.0.1/none.png",
            "Achievements": [
                # ".30." = held 30 frames: the program set it long before.
                ach(ACH_RAM, "Work RAM", "0xH0010=66_0xH0010=66.30."),
                ach(ACH_RAM_NEVER, "Never RAM", "0xH0010=67_0xH0010=67.30."),
                ach(ACH_SRAM, "Save RAM", "0xH6000=1_0xH6001=76_0xH6002=87_0xH0010=66.30."),
                ach(ACH_SRAM_NEVER, "Never save RAM", "0xH6001=77_0xH0010=66.30."),
            ],
            "Leaderboards": [],
        }],
    }


class Server:
    def __init__(self, md5):
        self.state = cheevos_live.FakeRA(md5)
        self.state.game_set = nes_set
        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), cheevos_live.make_handler(self.state))
        self.httpd.daemon_threads = True
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.host = "http://127.0.0.1:%d" % self.httpd.server_address[1]

    def close(self):
        self.httpd.shutdown()

    def requests(self, kind):
        with self.state.lock:
            return [f for f, _ in self.state.requests if f.get("r") == kind]


def login(runner, home, server, account):
    env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "config"))
    return subprocess.run([runner, "--ra-login", cheevos_live.USER, "--ra-host", server.host,
                           "--ra-account", account],
                          input=cheevos_live.PASSWORD + "\n", capture_output=True, text=True,
                          timeout=60, env=env)


def session(runner, home, server, account, rom, save_dir):
    env = {"HOME": home, "XDG_CONFIG_HOME": os.path.join(home, "config")}
    return run([runner, "--achievements", "--ra-host", server.host, "--ra-account", account,
                "--frames", "120", "--save-dir", save_dir, "--log-level", "ra=debug,http=debug", rom], env)


def achievements_problems(server, text, md5, label):
    problems = []
    sets = server.requests("achievementsets")
    if len(sets) != 1 or sets[0].get("m") != md5:
        problems.append(f"{label}: achievementsets with hash {md5} expected, got {sets}")
    granted = sorted(int(f.get("a", "0")) for f in server.requests("awardachievement"))
    if granted != [ACH_RAM, ACH_SRAM]:
        problems.append(f"{label}: expected {ACH_RAM} (work RAM) and {ACH_SRAM} (save RAM) unlocked, "
                        f"not {ACH_RAM_NEVER} or {ACH_SRAM_NEVER}; got {granted}")
    if not re.search(rf"memory for system {NES_CONSOLE}: 65536 bytes in \d+ regions", text):
        problems.append(f"{label}: no 'memory for system {NES_CONSOLE}: 65536 bytes' line")
    for secret in cheevos_live.SECRETS:
        if secret in text:
            problems.append(f"{label}: a secret is in the output")
    return problems


def case_achievements(runner, sdl2, out):
    d, rom = fresh(out, "achievements")
    home = os.path.join(d, "home")
    os.makedirs(home)
    md5 = ra_hash(rom)
    server = Server(md5)
    try:
        account = os.path.join(d, "account.cfg")
        p = login(runner, home, server, account)
        if p.returncode != 0 or not os.path.isfile(account):
            return [f"login failed ({p.returncode}):\n{p.stderr}"]
        server.state.reset()
        saves = os.path.join(d, "saves")
        os.makedirs(saves)
        code, text = session(runner, home, server, account, rom, saves)
        with open(os.path.join(out, "achievements.log"), "w") as f:
            f.write(text)
        if code != 0:
            return [f"the session failed ({code}):\n{text[-3000:]}"]
        problems = achievements_problems(server, text, md5, "loose")
        with server.state.lock:
            agents = {h.get("User-Agent", "") for _, h in server.state.requests}
        if not agents or not all(UA_RE.match(a) for a in agents):
            problems.append(f"User-Agent not ours or not naming fceumm_libretro: {sorted(agents)}")
    finally:
        server.close()
    return problems or (f"work RAM and save RAM read through the core's memory map (2 unlocked, "
                        f"2 never), rcheevos sees 64 KB for console {NES_CONSOLE}; User-Agent "
                        f"{sorted(agents)[0]}")


# --- a zipped game -------------------------------------------------------

def case_zip(runner, sdl2, out):
    d, rom = fresh(out, "zip")
    zipped = os.path.join(d, "nestest.zip")
    with zipfile.ZipFile(zipped, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "A test ROM, zipped by tests/nes.py.\n")
        z.write(rom, ROM_NAME)
    problems = []
    loose_ppm, zip_ppm = os.path.join(d, "loose.ppm"), os.path.join(d, "zip.ppm")
    hashes = {}
    for label, game, ppm in (("loose", rom, loose_ppm), ("zipped", zipped, zip_ppm)):
        code, text = run([runner, "--frames", str(FRAMES), "--dump", ppm, game])
        if code != 0:
            return [f"the {label} game failed ({code}):\n{text[-2000:]}"]
        hashes[label] = [l for l in text.splitlines() if l.startswith("frame ")]
    # Negative control: without the two commands (as before #107), FCEUmm
    # asks for a file path, which a game in a zip does not have: refused.
    code, text = run([runner, "--frames", str(FRAMES), "--test-no-game-info-ext", zipped])
    if code == 0 or "a game in a zip cannot be given" not in text:
        problems.append(f"negative control: without GET_GAME_INFO_EXT the zipped game still "
                        f"loaded (exit {code})")
    # The zip's name reaches the core (GET_GAME_INFO_EXT's name, as
    # RetroArch gives it): FCEUmm takes "(Europe)" in it for a PAL game.
    europe = os.path.join(d, "nestest (Europe).zip")
    shutil.copyfile(zipped, europe)
    rates = {}
    for game in (zipped, europe):
        code, text = run([runner, "--frames", "2", game])
        m = re.search(r"\] I loaded .*?, ([0-9.]+) fps", text)
        rates[os.path.basename(game)] = m.group(1) if code == 0 and m else f"exit {code}"
    if rates != {"nestest.zip": "60.0998", "nestest (Europe).zip": "50.0070"}:
        problems.append(f"the zip's name did not reach the core (frame rates {rates}; want "
                        f"60.0998, and 50.0070 for the PAL name)")
    if hashes["loose"] != hashes["zipped"] or not hashes["loose"]:
        problems.append(f"the zipped game's last frame differs: {hashes}")
    else:
        problems += picture_problems(acid2.read_ppm(zip_ppm))
    # Saves: the zip's are named after it, and shared with the loose game.
    saves = os.path.join(d, "saves")
    os.makedirs(saves)
    for n, game in ((1, zipped), (2, rom), (3, zipped)):
        code, text = run([runner, "--frames", str(FRAMES), "--save-dir", saves, game])
        if code != 0 or counter_in(os.path.join(saves, "nestest.srm")) != n:
            problems.append(f"save: run {n} ({os.path.basename(game)}) exit {code}, counter "
                            f"{counter_in(os.path.join(saves, 'nestest.srm'))}")
    # The achievements: the game's hash, not the zip's.
    home = os.path.join(d, "home")
    os.makedirs(home)
    md5 = ra_hash(rom)
    server = Server(md5)
    try:
        account = os.path.join(d, "account.cfg")
        p = login(runner, home, server, account)
        if p.returncode != 0:
            return problems + [f"login failed ({p.returncode})"]
        server.state.reset()
        fresh_saves = os.path.join(d, "fresh-saves")
        os.makedirs(fresh_saves)
        code, text = session(runner, home, server, account, zipped, fresh_saves)
        if code != 0:
            problems.append(f"the zipped session failed ({code})")
        else:
            problems += achievements_problems(server, text, md5, "zipped")
    finally:
        server.close()
    return problems or ("the same last frame and picture as loose; saves shared with the loose "
                        "game (1, 2, 3); identified by the game's hash, 2 unlocked; the zip's "
                        "name reaches the core (PAL for \"(Europe)\"); without "
                        "GET_GAME_INFO_EXT it fails as before #107")


CASES = [case_picture, case_picture_sdl2, case_battery, case_save_state, case_achievements,
         case_zip]


# --- Dolphin -------------------------------------------------------------

def dolphin_run(dolphin, dol, base, outdir, n):
    proc, log = dolphin.run_dolphin(dol)
    with open(os.path.join(outdir, f"nes-{n}.log"), "w") as f:
        f.write(log)
    problems = []
    if proc.returncode != 0:
        return [f"run {n}: run-dolphin.sh failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}"], log
    if "timed out" in proc.stderr:
        problems.append(f"run {n}: the program did not exit by itself")
    problems += [f"run {n}: {p}" for p in dolphin.exit_problems(log, f"--frames {FRAMES * 2} done")]
    # Every warning counts, an environment command LuWii does not know too
    # (the ones it declines on purpose are logged at debug level).
    noisy = dolphin.ours_noisy(log)
    if noisy:
        problems.append(f"run {n}: warnings or errors from LuWii:\n" + "\n".join(noisy))
    return problems, log


def run_dolphin_cases(opts):
    import dolphin  # noqa: E402  (only here: it reads Dolphin's paths)
    os.makedirs(opts.out, exist_ok=True)
    base = dolphin.fresh_card()
    with open(os.path.join(base, "roms", ROM_NAME), "wb") as f:
        f.write(nes_rom.make_rom())
    with open(os.path.join(base, "args.txt"), "w") as f:
        # No achievements: without an account their "Not logged in" popup
        # would cover the picture (they are tested on Linux).
        f.write(f"# written by tests/nes.py\n--frames {FRAMES * 2} --no-achievements "
                f"--screenshot sd:/luwii/shot.ppm sd:/luwii/roms/{ROM_NAME}\n")
    problems = []
    # The NES program's saves: luwii/saves/nes/fceumm (#109). A save of the
    # same name where v0.1.0 kept the Game Boy's (luwii/saves) is not its
    # own: it must stay there, untouched, and not be loaded.
    srm = os.path.join(base, "saves", "nes", "fceumm", "nestest.srm")
    # Nor is the Game Boy program's own, in luwii/saves/gb/gambatte.
    gb_srm = os.path.join(base, "saves", "nestest.srm")
    gb_new = os.path.join(base, "saves", "gb", "gambatte", "nestest.srm")
    gb_save = bytes([0x5A]) * 8192
    for p in (gb_srm, gb_new):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(gb_save)
    frames = {}
    for n in (1, 2, 3):
        if n == 3:
            # The same game in a zip (#107): the same picture, the same save.
            with zipfile.ZipFile(os.path.join(base, "roms", "nestest.zip"), "w",
                                 zipfile.ZIP_DEFLATED) as z:
                z.writestr("readme.txt", "A test ROM, zipped by tests/nes.py.\n")
                z.writestr(ROM_NAME, nes_rom.make_rom())
            with open(os.path.join(base, "args.txt"), "w") as f:
                f.write(f"--frames {FRAMES * 2} --no-achievements sd:/luwii/roms/nestest.zip\n")
        got, log = dolphin_run(dolphin, os.path.abspath(opts.dol), base, opts.out, n)
        problems += got
        if counter_in(srm) != n:
            problems.append(f"run {n}: counter {counter_in(srm)} in luwii/saves/nes/fceumm/nestest.srm")
        for p in (gb_srm, gb_new):
            if not os.path.isfile(p) or open(p, "rb").read() != gb_save:
                problems.append(f"run {n}: the Game Boy's {os.path.relpath(p, base)} was moved "
                                f"or changed")
        if "sd:/luwii/saves/nestest.srm" in log:
            problems.append(f"run {n}: the log names luwii/saves/nestest.srm (the Game Boy's)")
        m = re.search(r"\] I frame (\d+ \S+)", log)
        frames[n] = m.group(1) if m else None
        if n == 1:
            efb_path = os.path.join(base, "shot.ppm")
            if not os.path.isfile(efb_path):
                problems.append("the screenshot was not written")
                continue
            efb = acid2.read_ppm(efb_path)
            acid2.write_png(os.path.join(opts.out, "nes-efb.png"), efb)
            m = re.search(r"loaded .*: (\d+)x(\d+) ", log)
            if not m:
                problems.append("no 'loaded' line with the picture's size")
                continue
            w, h = int(m.group(1)), int(m.group(2))
            problems += ["framebuffer: " + p for p in shaped_problems(efb, w, h, WII_PIXEL)]
            x0, y0, pw, ph, _ = acid2.picture_rect(w, h, nes_aspect(w, h), len(efb[0]), len(efb),
                                                   WII_PIXEL)
            want = f"-> {pw}x{ph} at ({x0},{y0}) on {len(efb[0])}x{len(efb)}"
            if want not in log:
                problems.append(f"no 'picture: ... {want}' line in the log")
    if not frames.get(1) or len(set(frames.values())) != 1:
        problems.append(f"the last frames differ (run: frame): {frames}")
    result = "PASS" if not problems else "FAIL"
    print(f"{result} nes dolphin: " + ("the picture at 8:7 on the Wii's pixels (640x448) as drawn, not at the "
                                       "width before #106; the counter 1, 2 "
                                       "in luwii/saves/nes/fceumm (Game Boy saves of the same "
                                       "name in luwii/saves and saves/gb/gambatte left alone), 3 from the game in a "
                                       "zip, the same last "
                                       "frame; every run ended by itself"
                                       if not problems else ""))
    for p in problems:
        print("  - " + p)
    return 1 if problems else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--runner", required=True, help="build/linux/luwii-headless-fceumm")
    ap.add_argument("--sdl2", help="build/linux/luwii-sdl2-fceumm")
    ap.add_argument("--dol", help="the Wii program: run the Dolphin cases instead")
    ap.add_argument("--out", required=True, help="a folder for the test's files")
    opts = ap.parse_args()
    if opts.dol:
        return run_dolphin_cases(opts)
    os.makedirs(opts.out, exist_ok=True)
    failed = 0
    for case in CASES:
        name = case.__name__[len("case_"):].replace("_", "-")
        result = case(opts.runner, opts.sdl2, opts.out)
        if isinstance(result, str):
            print(f"PASS nes {name}: {result}")
        else:
            failed += 1
            print(f"FAIL nes {name}:")
            for p in result:
                print("  - " + p)
    print(f"nes: {len(CASES) - failed}/{len(CASES)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
