#!/usr/bin/env python3
"""Live test of the RetroAchievements integration against a fake server.

Starts a small stand-in for retroachievements.org on 127.0.0.1 that speaks
the same dorequest.php API (login2, achievementsets, startsession,
awardachievement, ping), with two achievements we made up for the test ROM
dmg-acid2 (no real achievement data is used or stored). Then it runs the
headless runner with --achievements and checks what the server received.

Cases:
  - login with a password (--ra-login): the token is saved with mode 0600,
    and neither the password nor the token shows in the output;
  - a wrong password: refused, nothing saved;
  - a session: login with the stored token, the game identified by its
    hash, one achievement unlocked in casual (h=0) and sent; the other,
    whose memory condition is false, is never sent (negative control:
    memory is really read);
  - the first unlock requests fail (503), long enough to go offline: the
    unlocks are retried and still reach the server before the program exits;
  - the first login and the first request for the game's set get no
    answer (#92, the connection closed): both are tried again, and the
    unlocks still reach the server; a password login with no answer is
    not retried, nor a refused token;
  - 2- and 4-byte reads: one achievement compares the title bytes read in
    the system's (little-endian) order, another the same bytes swapped:
    only the first may trigger (a byte-order bug on the Wii would flip it);
  - twenty achievements earned in the same frame: more requests than the
    HTTP queue holds, all sent, none reported as a failure;
  - every unlock request fails: the program still exits cleanly after its
    5 s wait (under `make SANITIZE=1 test`, also without a leak);
  - the SDL2 program (SDL's dummy drivers, in real time): achievements on
    by default with an account, the unlock's popup on screen in its
    screenshot, pixel for pixel as drawn by test_osd (tests/osd), and no
    popup with --no-achievements;
  - the same game in a .zip (#81), with a readme first: identified by the
    same hash as the loose ROM (that of the game, not of the zip or of its
    name), and its achievements earned;
  - an unknown game, a refused token and an unreachable server: the game
    still runs, achievements off;
  - a big set (#87): hundreds of made-up achievements, leaderboards and a
    long rich presence script, built on the loader thread; the two that
    hold are still earned;
  - leaving while the loader thread still builds the set
    (--test-slow-set): the exit waits for it and ends cleanly (under
    `make SANITIZE=1 test`, also without a leak).
Every request must carry our User-Agent; no log shows the password or the
token. HOME and XDG_CONFIG_HOME point into the output folder, so a real
stored account is never used. Nothing leaves the machine.

Run by `make test`; by hand:

    python3 tests/cheevos_live.py --runner build/linux/luwii-headless-gambatte --out build/test-output/cheevos
"""
import argparse
import hashlib
import json
import os
import re
import socket
import stat
import struct
import shutil
import subprocess
import sys
import threading
import time
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.join(REPO, "tests", "roms", "dmg-acid2", "dmg-acid2.gb")
OTHER_ROM = os.path.join(REPO, "tests", "roms", "cgb-acid2", "cgb-acid2.gbc")

USER = "tester"
PASSWORD = "fake-password-123"
TOKEN = "fake-token-456"
SECRETS = [PASSWORD, TOKEN]
GAME_ID = 9001
ACH_OK = 111     # true after 60 frames: the title's first byte is 'D' (0x44)
ACH_NEVER = 222  # never true: the same byte compared with 'E'
ACH_WIDE = 333   # "DMG-" read as 16 and 32 bits, little-endian: true
ACH_SWAPPED = 444  # the same 16 bits byte-swapped: never true
MANY = list(range(1000, 1020))  # earned together, in "many" mode
# The big set (#87): made up, as large as a big real set (~80 KB) or more,
# meaning nothing. None of them can trigger: each starts with a condition
# false for dmg-acid2 (its title's first byte is 'D', not 0).
BIG_ACHIEVEMENTS = 300
BIG_LEADERBOARDS = 30
BIG_FIRST_ID = 5000
UA_RE = re.compile(r"^LuWii/\d+\.\d+\.\d+ \(Linux\) gambatte_libretro/[A-Za-z0-9._-]+ "
                   r"rcheevos/\d+\.\d+(\.\d+)?$")


def rom_hash(path):
    with open(path, "rb") as f:
        return hashlib.md5(f.read()).hexdigest()


def achievement(ach_id, title, memaddr):
    return {"ID": ach_id, "Title": title, "Description": "Made up for the test", "Flags": 3,
            "Points": 5, "MemAddr": memaddr, "Author": "test", "BadgeName": "00000",
            "Created": 1700000000, "Modified": 1700000000, "Type": "", "Rarity": 50.0,
            "RarityHardcore": 25.0}


def big_memaddr(i):
    """A made-up condition list of many kinds (comparisons, deltas, hit
    counts, resets, pauses, 16-bit reads, alternative groups)."""
    def addr(k):
        return 0xC000 + (i * 37 + k * 101) % 0x2000
    core = ["0xH0134=0"]
    for k in range(10):
        a = addr(k)
        kind = (i + k) % 5
        if kind == 0:
            core.append("0xH%04x=%d" % (a, (i + k) % 256))
        elif kind == 1:
            core.append("d0xH%04x<0xH%04x" % (a, a))
        elif kind == 2:
            core.append("0xH%04x>%d.%d." % (a, k, k + 2))
        elif kind == 3:
            core.append("R:0x %04x=%d" % (a, (i * k) % 65536))
        else:
            core.append("P:0xH%04x!=%d" % (a, k))
    alts = ["0xH%04x=%d_0xH%04x<%d" % (addr(20 + j), j, addr(30 + j), j + 9) for j in range(3)]
    return "_".join(core) + "".join("S" + alt for alt in alts)


def big_rich_presence():
    """A long made-up rich presence script: lookups, a format and many
    conditional display lines."""
    lines = []
    for t in range(4):
        lines.append("Lookup:Table%d" % t)
        lines += ["0x%02x=Made-up name %d of table %d" % (v, v, t) for v in range(120)]
        lines.append("")
    lines += ["Format:Count", "FormatType=VALUE", "", "Display:"]
    for d in range(150):
        lines.append("?0xH0134=0_0xH%04x=%d?Made-up line %d: @Table%d(0xH%04x), @Count(0x %04x)"
                     % (0xC000 + d * 13, d % 256, d, d % 4, 0xC100 + d, 0xC200 + 2 * d))
    lines.append("Made-up default: @Table0(0xHC000)")
    return "\n".join(lines)


def big_extra():
    achievements = [achievement(BIG_FIRST_ID + i, "Big %d" % i, big_memaddr(i))
                    for i in range(BIG_ACHIEVEMENTS)]
    leaderboards = [{"ID": 70000 + j, "Title": "Board %d" % j, "Description": "Made up",
                     "Mem": "STA:0xH0134=0_0xH%04x=1::CAN:0xH%04x=2::SUB:0xH%04x=3::VAL:0x %04x*2_0xH%04x"
                            % (0xC300 + j, 0xC400 + j, 0xC500 + j, 0xC600 + 2 * j, 0xC700 + j),
                     "Format": "VALUE", "LowerIsBetter": False, "Hidden": False}
                    for j in range(BIG_LEADERBOARDS)]
    return achievements, leaderboards, big_rich_presence()


def game_set(md5, many=False, big=False):
    extra = [achievement(i, "Many %d" % i, "0xH0134=68_0xH0000=0xH0000.60.") for i in MANY] if many else []
    boards, presence = [], ""
    if big:
        more, boards, presence = big_extra()
        extra += more
    return {
        "Success": True, "GameId": GAME_ID, "Title": "acid2 test", "ConsoleId": 4,
        "ImageIconUrl": "http://127.0.0.1/none.png", "RichPresenceGameId": GAME_ID,
        "RichPresencePatch": presence,
        "Sets": [{
            "AchievementSetId": 1, "GameId": GAME_ID, "Title": None, "Type": "core",
            "ImageIconUrl": "http://127.0.0.1/none.png",
            "Achievements": [
                # 0x0134: the cartridge title's first byte; ".60." = 60 frames
                achievement(ACH_OK, "Test unlock", "0xH0134=68_0xH0000=0xH0000.60."),
                achievement(ACH_NEVER, "Never", "0xH0134=69_0xH0000=0xH0000.60."),
                # 0x4D44 = "DM", 0x2D474D44 = "DMG-", in little-endian order
                achievement(ACH_WIDE, "Wide", "0x 0134=19780_0xX0134=759647556_0xH0000=0xH0000.60."),
                achievement(ACH_SWAPPED, "Swapped", "0x 0134=17485_0xH0000=0xH0000.60."),
            ] + extra,
            "Leaderboards": boards,
        }],
    }


class FakeRA:
    """The server's state, shared by the handler threads."""

    def __init__(self, known_hash):
        self.lock = threading.Lock()
        self.known_hash = known_hash
        self.requests = []          # (form dict, headers dict)
        self.everything = []        # every request of every case, for the User-Agent check
        self.granted = []           # achievement ids answered with success
        self.award_failures = 0     # how many award requests to answer 503
        self.many = False
        self.big = False
        # Set directly by tests/dolphin.py: the unlocks' answers late, and
        # saying none is left (the game completed: rc_client then looks at
        # the current game).
        self.award_delay = 0.0
        self.award_remaining = 1
        # tests/dolphin.py's login on the Wii's keyboard: a shorter one.
        self.password = PASSWORD
        # The set answered for the known game (tests/nes.py gives its own).
        self.game_set = game_set
        # #92: requests of these kinds ("login2", "achievementsets") whose
        # connection is closed with no answer (drop), reset in the middle
        # of the answer (reset: SO_LINGER 0), or answered 503 with an HTML
        # page, as a proxy would (html503), as many times as said; delay:
        # seconds before answering every request of the kind.
        self.drop = {}
        self.reset_conn = {}
        self.html503 = {}
        self.delay = {}

    def reset(self, award_failures=0, many=False, big=False, drop=None, reset_conn=None,
              html503=None, delay=None):
        with self.lock:
            self.requests = []
            self.granted = []
            self.award_failures = award_failures
            self.many = many
            self.big = big
            self.drop = dict(drop or {})
            self.reset_conn = dict(reset_conn or {})
            self.html503 = dict(html503 or {})
            self.delay = dict(delay or {})

    def fault(self, form):
        """The fault this request gets (counted): "drop", "reset", "html503"
        or None."""
        with self.lock:
            r = form.get("r", "")
            for name, table in (("drop", self.drop), ("reset", self.reset_conn),
                                ("html503", self.html503)):
                if table.get(r, 0) > 0:
                    table[r] -= 1
                    return name
            return None

    def answer(self, form):
        r = form.get("r", "")
        with self.lock:
            if r == "login2":
                ok = form.get("u") == USER and (form.get("p") == self.password or form.get("t") == TOKEN)
                if not ok:
                    return 401, {"Success": False, "Error": "Invalid User/Password combination.",
                                 "Code": "invalid_credentials", "Status": 401}
                return 200, {"Success": True, "User": USER, "Token": TOKEN, "Score": 0,
                             "SoftcoreScore": 10, "Messages": 0, "Permissions": 1,
                             "AccountType": "Registered"}
            if form.get("u") != USER or form.get("t") != TOKEN:
                return 401, {"Success": False, "Error": "Invalid token", "Code": "invalid_credentials",
                             "Status": 401}
            if r == "achievementsets":
                if form.get("m") != self.known_hash:
                    return 404, {"Success": False, "Error": "Unknown game", "Code": "not_found",
                                 "Status": 404}
                return 200, self.game_set(self.known_hash, self.many, self.big)
            if r == "startsession":
                return 200, {"Success": True, "Unlocks": [], "HardcoreUnlocks": [],
                             "ServerNow": int(time.time())}
            if r == "awardachievement":
                if self.award_failures > 0:
                    self.award_failures -= 1
                    return 503, None
                self.granted.append(int(form.get("a", "0")))
                return 200, {"Success": True, "Score": 0, "SoftcoreScore": 15,
                             "AchievementID": int(form.get("a", "0")),
                             "AchievementsRemaining": self.award_remaining}
            if r == "ping":
                return 200, {"Success": True}
            return 400, {"Success": False, "Error": "unexpected request " + r}


def make_handler(state):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            pass

        def handle_any(self, body):
            query = self.path.split("?", 1)[1] if "?" in self.path else ""
            form = {k: v[0] for k, v in parse_qs(query + "&" + body, keep_blank_values=True).items()}
            with state.lock:
                state.requests.append((form, dict(self.headers)))
                state.everything.append((form, dict(self.headers)))
            with state.lock:
                delay = state.delay.get(form.get("r", ""), 0)
            if delay:
                time.sleep(delay)
            fault = state.fault(form)
            if fault == "drop":
                # Read, then the connection closed with no answer.
                self.close_connection = True
                return
            if fault == "reset":
                # Half an answer, then a reset (RST): the client's recv fails.
                self.wfile.write(b"HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n{\"Succ")
                self.wfile.flush()
                self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER,
                                           struct.pack("ii", 1, 0))
                self.close_connection = True
                self.connection.close()
                return
            if fault == "html503":
                page = b"<html><body><h1>503 Service Temporarily Unavailable</h1></body></html>"
                self.send_response(503)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(page)))
                self.end_headers()
                self.wfile.write(page)
                return
            status, answer = state.answer(form)
            if form.get("r") == "awardachievement" and state.award_delay:
                time.sleep(state.award_delay)  # outside the lock
            data = json.dumps(answer).encode() if answer is not None else b"Service Unavailable"
            self.send_response(status)
            self.send_header("Content-Type", "application/json" if answer is not None else "text/plain")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            self.handle_any(self.rfile.read(length).decode("latin-1"))

        def do_GET(self):
            self.handle_any("")

    return Handler


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def popup_pixels(path):
    """Pixels of the popup's gold (the border and heading) in a PPM
    screenshot, and the screenshot's size."""
    data = open(path, "rb").read()
    head = data.split(b"\n", 3)
    w, h = map(int, head[1].split())
    px = head[3]
    gold = bytes((0xFC, 0xA0, 0x44))
    where = [i // 3 for i in range(0, len(px), 3) if px[i:i + 3] == gold]
    return [(i % w, i // w) for i in where], w, h


def read_ppm(path):
    data = open(path, "rb").read()
    head = data.split(b"\n", 3)
    w, h = map(int, head[1].split())
    return w, h, head[3]


def popup_matches(shot, ref, x0, y0):
    """The reference popup (tests/osd, drawn by test_osd) is in the
    screenshot at (x0, y0), pixel for pixel; its corners (the stand-in
    colour, transparent) are skipped. Returns the number of differing
    pixels."""
    sw, sh, spx = read_ppm(shot)
    rw, rh, rpx = read_ppm(ref)
    standin = bytes((0x20, 0x30, 0x40))
    bad = 0
    for y in range(rh):
        for x in range(rw):
            r = rpx[(y * rw + x) * 3:(y * rw + x) * 3 + 3]
            if r == standin:
                continue
            sx, sy = x0 + x, y0 + y
            if sx >= sw or sy >= sh or spx[(sy * sw + sx) * 3:(sy * sw + sx) * 3 + 3] != r:
                bad += 1
    return bad


def secrets_in(text):
    return [s for s in SECRETS if s in text]


def run(runner, home, args, stdin=None, timeout=60, extra_env=None):
    env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "config"))
    env.pop("LUWII_LOG", None)
    env.update(extra_env or {})
    return subprocess.run([runner] + args, input=stdin, capture_output=True, text=True,
                          timeout=timeout, env=env)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--runner", required=True, help="the headless runner")
    ap.add_argument("--sdl2", help="the SDL2 program: also test it")
    ap.add_argument("--out", required=True, help="folder for the logs and account files")
    opts = ap.parse_args()
    os.makedirs(opts.out, exist_ok=True)
    for name in os.listdir(opts.out):
        if name.endswith((".log", ".cfg")):
            os.remove(os.path.join(opts.out, name))
    home = os.path.join(opts.out, "home")
    os.makedirs(home, exist_ok=True)

    md5 = rom_hash(ROM)
    state = FakeRA(md5)
    server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(state))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = "http://127.0.0.1:%d" % server.server_address[1]
    account = os.path.join(opts.out, "account.cfg")
    debug = ["--log-level", "ra=debug,http=debug"]
    problems = []
    logs = []

    def check(cond, text):
        if not cond:
            problems.append(text)

    def keep_log(name, proc):
        logs.append((name, proc.stdout + proc.stderr))
        with open(os.path.join(opts.out, name + ".log"), "w") as f:
            f.write(proc.stdout + proc.stderr)

    def bad_token_account():
        path = os.path.join(opts.out, "bad.cfg")
        with open(path, "w") as f:
            f.write("user=%s\ntoken=expired-token\n" % USER)
        os.chmod(path, 0o600)
        return path

    def awarded():
        with state.lock:
            return [f for f, _ in state.requests if f.get("r") == "awardachievement"]

    def granted():
        with state.lock:
            return sorted(state.granted)

    started = time.monotonic()
    try:
        # 1. A wrong password: refused, nothing saved.
        state.reset()
        p = run(opts.runner, home=home, args=["--ra-login", USER, "--ra-host", host, "--ra-account", account] + debug,
                stdin="wrong-password\n")
        keep_log("login-wrong", p)
        check(p.returncode == 1, "wrong password: exit %d, expected 1" % p.returncode)
        check(not os.path.exists(account), "wrong password: an account file was written")
        check("login failed" in p.stderr, "wrong password: no 'login failed' line")

        # 2. The right password: the token is saved, privately.
        state.reset()
        p = run(opts.runner, home=home, args=["--ra-login", USER, "--ra-host", host, "--ra-account", account] + debug,
                stdin=PASSWORD + "\n")
        keep_log("login", p)
        check(p.returncode == 0, "login: exit %d:\n%s" % (p.returncode, p.stderr))
        if os.path.exists(account):
            mode = stat.S_IMODE(os.stat(account).st_mode)
            check(mode == 0o600, "login: account file mode %o, expected 600" % mode)
            text = open(account).read()
            check("user=%s\n" % USER in text and "token=%s\n" % TOKEN in text,
                  "login: account file lacks user= or token=")
            check(PASSWORD not in text, "login: the password was stored")
        else:
            problems.append("login: no account file")
        with state.lock:
            logins = [f for f, _ in state.requests if f.get("r") == "login2"]
        check(len(logins) == 1 and logins[0].get("p") == PASSWORD and "t" not in logins[0],
              "login: expected one login2 with the password, got %r" % logins)

        # 3. A session: token login, the game identified, one unlock sent.
        state.reset()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                              "--frames", "300"] + debug + [ROM])
        keep_log("session", p)
        check(p.returncode == 0, "session: exit %d:\n%s" % (p.returncode, p.stderr))
        with state.lock:
            seen = list(state.requests)
        kinds = [f.get("r") for f, _ in seen]
        check(kinds[:1] == ["login2"] and "t" in seen[0][0] and "p" not in seen[0][0],
              "session: expected a token login first, got %r" % kinds)
        sets = [f for f, _ in seen if f.get("r") == "achievementsets"]
        check(len(sets) == 1 and sets[0].get("m") == md5,
              "session: achievementsets with hash %s expected, got %r" % (md5, sets))
        sessions = [f for f, _ in seen if f.get("r") == "startsession"]
        check(len(sessions) == 1 and sessions[0].get("h") == "0",
              "session: expected one casual startsession (h=0), got %r" % sessions)
        awards = awarded()
        check(sorted(int(a.get("a")) for a in awards) == [ACH_OK, ACH_WIDE],
              "session: expected one award each for %d and %d (not %d, %d), got %r"
              % (ACH_OK, ACH_WIDE, ACH_NEVER, ACH_SWAPPED, awards))
        check(all(a.get("h") == "0" and a.get("m") == md5 for a in awards),
              "session: the award is not casual or names another hash: %r" % awards)
        check("Unlocked: Test unlock (5 points)" in p.stderr, "session: no 'Unlocked' line")
        check("Logged in as tester" in p.stderr, "session: no 'Logged in' line")

        # 4. The first four unlock requests fail (two for each achievement:
        # the second retry waits 1 s, offline): retried, and sent before exit.
        state.reset(award_failures=4)
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                              "--frames", "300"] + debug + [ROM])
        keep_log("retry", p)
        check(p.returncode == 0, "retry: exit %d" % p.returncode)
        check(granted() == [ACH_OK, ACH_WIDE] and len(awarded()) == 6 and state.award_failures == 0,
              "retry: expected both unlocks granted after 4 failures (6 requests), got %r in %d"
              % (granted(), len(awarded())))
        check("Back online" in p.stderr, "retry: no 'Back online' line after the retry")

        # 4b. The same game zipped: the same hash, the same unlocks.
        zipped = os.path.join(opts.out, "dmg-acid2.zip")
        with zipfile.ZipFile(zipped, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("readme.txt", "A test ROM, zipped by tests/cheevos_live.py.\n")
            z.write(ROM, "dmg-acid2.gb")
        state.reset()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                              "--frames", "300"] + debug + [zipped])
        keep_log("zip", p)
        check(p.returncode == 0, "zip: exit %d:\n%s" % (p.returncode, p.stderr[-3000:]))
        with state.lock:
            sets = [f for f, _ in state.requests if f.get("r") == "achievementsets"]
        check(len(sets) == 1 and sets[0].get("m") == md5,
              "zip: achievementsets with the loose ROM's hash %s expected, got %r" % (md5, sets))
        check(granted() == [ACH_OK, ACH_WIDE], "zip: granted %r" % granted())
        # 4b. #92: the first login and the first request for the game's set
        # get no answer (the connection closed): each is tried again (after
        # 300 ms, --test-retry-ms), and the session goes on as if nothing
        # happened: logged in, the game's set loaded, both unlocks sent.
        # Without the retries, the login fails for the whole run.
        state.reset(drop={"login2": 1, "achievementsets": 1})
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                                              "--frames", "300", "--test-retry-ms", "300"] + debug + [ROM])
        keep_log("no-answer-retry", p)
        check(p.returncode == 0, "no-answer retry: exit %d:\n%s" % (p.returncode, p.stderr[-3000:]))
        with state.lock:
            kinds = [f.get("r") for f, _ in state.requests]
        check(kinds.count("login2") == 2 and kinds.count("achievementsets") == 2,
              "no-answer retry: expected 2 logins and 2 set requests, got %r" % kinds)
        check(granted() == [ACH_OK, ACH_WIDE], "no-answer retry: granted %r" % granted())
        for line in ("RetroAchievements login failed: connection closed without a response: trying again",
                     "trying the RetroAchievements login again (retry 1)",
                     "login retry 1 answered: logged in", "Logged in as tester",
                     "the game's achievements got no answer",
                     "loading the game's achievements again (retry 1 of 3)",
                     "Unlocked: Test unlock (5 points)"):
            check(line in p.stderr, "no-answer retry: no '%s' line" % line)
        # Each retry logged once: one announcement each.
        check(p.stderr.count("trying the RetroAchievements login again") == 1 and
              p.stderr.count("loading the game's achievements again") == 1,
              "no-answer retry: a retry announced more than once")

        # 4c. A password login that gets no answer is not retried: the one
        # who typed it sees the error (the PC's --ra-login: exit 1).
        state.reset(drop={"login2": 1})
        pw_account = os.path.join(opts.out, "no-answer.cfg")
        p = run(opts.runner, home=home, args=["--ra-login", USER, "--ra-host", host, "--ra-account",
                                              pw_account, "--test-retry-ms", "100"] + debug,
                stdin=PASSWORD + "\n")
        keep_log("login-no-answer", p)
        with state.lock:
            logins = [f for f, _ in state.requests if f.get("r") == "login2"]
        check(p.returncode == 1 and len(logins) == 1 and not os.path.exists(pw_account),
              "password with no answer: exit %d, %d logins (expected 1, not retried)"
              % (p.returncode, len(logins)))

        # 4d-4l. More retries (#92, the review of PR #96), each with 200 ms
        # pauses, the headless runner driven by --test-ra-steps before its
        # first frame as the Wii's HOME menu would drive it.
        def retry_run(name, steps=None, frames="300", acc=None, stdin=None, **faults):
            state.reset(**faults)
            args = ["--achievements", "--ra-host", host, "--ra-account", acc or account,
                    "--frames", frames, "--test-retry-ms", "200"] + debug
            if steps:
                args += ["--test-ra-steps", steps]
            p = run(opts.runner, home=home, args=args + [ROM], stdin=stdin)
            keep_log(name, p)
            check(p.returncode == 0, "%s: exit %d:\n%s" % (name, p.returncode, p.stderr[-3000:]))
            with state.lock:
                reqs = [f for f, _ in state.requests]
            return p.stderr, reqs

        def count(reqs, kind):
            return sum(1 for f in reqs if f.get("r") == kind)

        both = [ACH_OK, ACH_WIDE]
        # Off while the login waits for its retry: nothing is sent until On.
        log, reqs = retry_run("retry-off-on", "retrying,off,sleep=1000,on,ready", drop={"login2": 1})
        off_at, on_at = log.find("achievements turned off"), log.find("achievements turned on")
        retry_at = log.find("trying the RetroAchievements login again (retry 1)")
        check(0 <= off_at < on_at < retry_at, "retry off/on: the login was retried while off")
        check(count(reqs, "login2") == 2 and granted() == both,
              "retry off/on: %d logins, granted %r" % (count(reqs, "login2"), granted()))
        # Held (the Wii's keyboard open): the retry waits for the release.
        log, reqs = retry_run("retry-held", "retrying,hold,sleep=1000,release,ready",
                              drop={"login2": 1})
        check(0 <= log.find("--test-ra-steps: release") < log.find("trying the RetroAchievements login again"),
              "retry held: the login was retried while held")
        check(count(reqs, "login2") == 2 and granted() == both, "retry held: granted %r" % granted())
        # A password typed while the token's retry is in flight: refused (not
        # sent, the retry not wiped); the token's retry still logs in.
        log, reqs = retry_run("retry-password-in-flight", "inflight,password=%s,ready" % USER,
                              stdin=PASSWORD + "\n", drop={"login2": 1}, delay={"login2": 1.0})
        logins = [f for f in reqs if f.get("r") == "login2"]
        check("the password login refused" in log and len(logins) == 2 and
              all("t" in f and "p" not in f for f in logins),
              "password in flight: expected it refused and 2 token logins, got %r"
              % [sorted(f) for f in logins])
        check("login retry 1 answered: logged in" in log and granted() == both,
              "password in flight: the token's retry did not log in (granted %r)" % granted())
        # A second failed retry: the pause doubles.
        log, reqs = retry_run("retry-backoff", "ready", drop={"login2": 2})
        check("login retry 1 got no answer" in log and "trying again in 400 ms" in log and
              count(reqs, "login2") == 3 and granted() == both,
              "backoff: no 'retry 1 got no answer ... 400 ms', or %d logins" % count(reqs, "login2"))
        # A token refused on its retry: the retries end ("log in again").
        log, reqs = retry_run("retry-refused", "ready", acc=bad_token_account(), drop={"login2": 1})
        check("login retry 1 failed: no more retries" in log and count(reqs, "login2") == 2 and
              not granted(), "refused on retry: %d logins" % count(reqs, "login2"))
        # The set with no answer 4 times: 3 retries, then given up.
        log, reqs = retry_run("retry-set-given-up", "ready", drop={"achievementsets": 4})
        check(count(reqs, "achievementsets") == 4 and "after 3 retries: given up" in log and
              "Achievements unavailable" in log and not granted(),
              "set given up: %d set requests" % count(reqs, "achievementsets"))
        # The game unloaded (Quit) while its set waits for a retry: none
        # comes; loaded again (the next game), its set loads.
        log, reqs = retry_run("retry-set-unload", "setretry,unload,sleep=800,load,ready",
                              drop={"achievementsets": 1})
        check("loading the game's achievements again" not in log and
              "still loading: cancelled" not in log and count(reqs, "achievementsets") == 2 and
              granted() == both, "set unload: %d set requests, granted %r"
              % (count(reqs, "achievementsets"), granted()))
        # A proxy's 503 with an HTML page, for the login and the set: no
        # answer, both retried.
        log, reqs = retry_run("retry-html503", "ready", html503={"login2": 1, "achievementsets": 1})
        check(count(reqs, "login2") == 2 and count(reqs, "achievementsets") == 2 and
              "server error 503" in log and granted() == both,
              "html 503: %d logins, %d sets, granted %r"
              % (count(reqs, "login2"), count(reqs, "achievementsets"), granted()))
        # The set's connection reset mid-answer: the system's code logged
        # (debug), the set retried.
        log, reqs = retry_run("retry-reset", "ready", reset_conn={"achievementsets": 1})
        check(re.search(r"\[http\] D recv failed: -\d+", log) is not None,
              "reset: no 'recv failed: -N' debug line")
        check(count(reqs, "achievementsets") == 2 and granted() == both,
              "reset: %d sets, granted %r" % (count(reqs, "achievementsets"), granted()))

        # 5. An unknown game: runs, no achievements.
        state.reset()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                              "--frames", "60"] + debug + [OTHER_ROM])
        keep_log("unknown-game", p)
        check(p.returncode == 0 and "frame 60 " in p.stdout, "unknown game: did not run")
        check("no achievements" in p.stderr, "unknown game: no 'no achievements' line")
        check(not awarded(), "unknown game: an award was sent")

        # 6. A refused token: runs, achievements off.
        bad = os.path.join(opts.out, "bad.cfg")
        with open(bad, "w") as f:
            f.write("user=%s\ntoken=expired-token\n" % USER)
        os.chmod(bad, 0o600)
        state.reset()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", bad,
                              "--frames", "60"] + debug + [ROM])
        keep_log("bad-token", p)
        check(p.returncode == 0 and "frame 60 " in p.stdout, "bad token: did not run")
        check("login failed" in p.stderr, "bad token: no 'login failed' line")
        check("Achievements unavailable" not in p.stderr,
              "bad token: a second message for the same failed login")
        check("trying again" not in p.stderr, "bad token: a refused token was retried")
        check(not awarded(), "bad token: an award was sent")

        # 7. No server at all: runs, achievements off, in reasonable time.
        t0 = time.monotonic()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host",
                                              "http://127.0.0.1:%d" % free_port(),
                                              "--ra-account", account, "--frames", "60"] + debug + [ROM])
        keep_log("no-server", p)
        check(p.returncode == 0 and "frame 60 " in p.stdout, "no server: did not run")
        check("Achievements unavailable" not in p.stderr,
              "no server: a second message for the same failed login")
        check(time.monotonic() - t0 < 30, "no server: took %.0f s" % (time.monotonic() - t0))

        # 8. Twenty more achievements earned in the same frame: more requests
        # than the HTTP queue's 8 slots; they wait their turn, none fails.
        # At the default log level: a normal session, start to exit, logs no
        # warning or error (none from rc_client at exit either).
        state.reset(many=True)
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                                              "--frames", "300", ROM])
        keep_log("many", p)
        check(p.returncode == 0, "many: exit %d" % p.returncode)
        check(granted() == sorted([ACH_OK, ACH_WIDE] + MANY) and len(awarded()) == 22,
              "many: expected 22 unlocks, each sent once; granted %d in %d requests"
              % (len(granted()), len(awarded())))
        check("Offline" not in p.stderr and "refused" not in p.stderr,
              "many: a request was refused or the client went offline")
        noisy = [l for l in p.stderr.splitlines()
                 if ("[ra  ]" in l or "[http]" in l) and ("] W " in l or "] E " in l)]
        check(not noisy, "many: warnings in a normal session:\n" + "\n".join(noisy))

        # 9. Every unlock request fails: the program waits its 5 s, then exits
        # cleanly (the sanitizer build also checks that nothing leaks).
        state.reset(award_failures=10 ** 6)
        t0 = time.monotonic()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                                              "--frames", "300"] + debug + [ROM])
        keep_log("always-failing", p)
        check(p.returncode == 0, "always failing: exit %d:\n%s" % (p.returncode, p.stderr[-3000:]))
        check("leaving with requests unfinished" in p.stderr, "always failing: no warning on exit")
        check(not granted(), "always failing: an unlock was granted")
        check(4 <= time.monotonic() - t0 < 30, "always failing: took %.1f s" % (time.monotonic() - t0))

        # 10. A big set (#87): built on the loader thread (that the game does
        # not wait for it is checked in Dolphin: this runner waits for the set
        # before its first frame); the two achievements that hold are still
        # earned among hundreds that cannot, and rcheevos takes all of it (no
        # parse error: a warning would be logged). The small sets of the other
        # cases stay on the main thread (under 4 KB).
        state.reset(big=True)
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                                              "--frames", "300", ROM])
        keep_log("big-set", p)
        check(p.returncode == 0, "big set: exit %d:\n%s" % (p.returncode, p.stderr[-3000:]))
        check(granted() == [ACH_OK, ACH_WIDE], "big set: granted %r" % granted())
        m = re.search(r"achievement set prepared in \d+ ms on the loader thread \((\d+) KB\)", p.stderr)
        check(m is not None and int(m.group(1)) >= 100,
              "big set: no 'prepared ... on the loader thread' line for a set of 100 KB or more")
        check("on the game's thread (" not in p.stderr, "big set: built on the game's thread")
        check("achievement set made live in" in p.stderr, "big set: no 'made live' line")
        noisy = [l for l in p.stderr.splitlines()
                 if ("[ra  ]" in l or "[http]" in l) and ("] W " in l or "] E " in l)]
        check(not noisy, "big set: warnings:\n" + "\n".join(noisy))

        # 11. Leaving while the loader thread still builds the set: the exit
        # waits its 5 s for requests, then for the loader, and ends cleanly.
        # (The busy wait comes before the build: this checks the exit's wait,
        # not two threads contending for a lock.)
        state.reset(big=True)
        t0 = time.monotonic()
        p = run(opts.runner, home=home, args=["--achievements", "--ra-host", host, "--ra-account", account,
                                              "--frames", "60", "--test-slow-set", "6000"] + debug + [ROM])
        keep_log("slow-set-exit", p)
        check(p.returncode == 0, "slow set exit: exit %d:\n%s" % (p.returncode, p.stderr[-3000:]))
        check("waiting for the achievement set being prepared" in p.stderr,
              "slow set exit: the exit did not wait for the loader thread")
        check("achievement set prepared in" in p.stderr, "slow set exit: the loader never finished")
        check(not granted(), "slow set exit: an unlock was granted")
        check(5.5 <= time.monotonic() - t0 < 20, "slow set exit: took %.1f s" % (time.monotonic() - t0))

        # 12. Save states (#103) carry the achievements' progress. "Test
        # unlock" needs 60 frames true (hits from the first frame): saved
        # after frame 30 (30 hits), loaded after frame 50 (back to 30), it
        # unlocks near frame 80. By frame 70: not yet (a load that kept 50
        # hits would have unlocked it at 60). By frame 100: unlocked (a load
        # that started the hits over would unlock it near 110). Then the
        # same state without its ACHV block (RetroArch's older format):
        # loaded after frame 50, the hits start over: nothing by frame 100.
        state_dir = os.path.join(opts.out, "states")
        shutil.rmtree(state_dir, ignore_errors=True)
        for frames, want in (("70", False), ("100", True)):
            state.reset()
            p = run(opts.runner, home=home,
                    args=["--achievements", "--ra-host", host, "--ra-account", account,
                          "--frames", frames, "--state-dir", state_dir, "--test-state", "30,50",
                          ROM])
            keep_log("state-%s" % frames, p)
            check(p.returncode == 0, "state %s: exit %d:\n%s" % (frames, p.returncode, p.stderr[-3000:]))
            check(re.search(r"\[state\] I saved slot 1: .*achievements [1-9]\d*\)", p.stderr),
                  "state %s: the state has no achievements' progress" % frames)
            check("frame 50: Loaded slot 1" in p.stderr, "state %s: not loaded" % frames)
            got = "Unlocked: Test unlock (5 points)" in p.stderr
            check(got == want, "state %s: 'Test unlock' %s, expected %s: the progress was not "
                  "restored with the state" % (frames, "earned" if got else "not earned",
                                                "earned" if want else "not yet"))
        # The core's bytes alone (no header), as older RetroArch states.
        state_file = os.path.join(state_dir, "dmg-acid2.state1")
        if os.path.exists(state_file):
            data = open(state_file, "rb").read()
            size = int.from_bytes(data[12:16], "little")
            with open(state_file, "wb") as f:
                f.write(data[16:16 + size])
        state.reset()
        p = run(opts.runner, home=home,
                args=["--achievements", "--ra-host", host, "--ra-account", account,
                      "--frames", "100", "--state-dir", state_dir, "--test-state", "0,50", ROM])
        keep_log("state-raw", p)
        check(p.returncode == 0 and "frame 50: Loaded slot 1" in p.stderr and
              "no header" in p.stderr, "state raw: not loaded as a headerless state")
        check("a state with no achievements' progress: they start over" in p.stderr,
              "state raw: the achievements were not started over")
        check("Unlocked: Test unlock" not in p.stderr,
              "state raw: 'Test unlock' earned by frame 100: the hits did not start over")

        # 13. The SDL2 program: on by default with an account; the unlock in
        # the window's title (and the log).
        if opts.sdl2:
            state.reset()
            # In real time (no --fast): 240 frames take 4 s. The unlock (after
            # 60 frames) cuts the login note short after 1 s and shows for
            # 4 s, so it is on screen at the last frame.
            shot = os.path.join(opts.out, "sdl2.ppm")
            p = run(opts.sdl2, home=home,
                    args=["--no-audio", "--frames", "240", "--screenshot", shot,
                          "--ra-host", host, "--ra-account", account] + debug + [ROM],
                    extra_env={"SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"})
            keep_log("sdl2", p)
            check(p.returncode == 0, "sdl2: exit %d:\n%s" % (p.returncode, p.stderr[-3000:]))
            check(granted() == [ACH_OK, ACH_WIDE], "sdl2: granted %r" % granted())
            check("Unlocked: Test unlock (5 points)" in p.stderr, "sdl2: no 'Unlocked' line")
            # The unlock's popup on screen, exactly as drawn by test_osd, in
            # its place (640x576 window: 40 px from the left, 32 from the
            # bottom), and nothing gold elsewhere.
            ref = os.path.join(REPO, "tests", "osd", "unlock-test-640x576.ppm")
            if os.path.exists(shot):
                bad = popup_matches(shot, ref, 40, 576 - 32 - 66)
                check(bad == 0, "sdl2: the unlock popup is not in the screenshot (%d pixels differ)" % bad)
                gold, w, h = popup_pixels(shot)
                check(all(40 <= x < 340 and h - 32 - 66 <= y < h - 32 for x, y in gold),
                      "sdl2: gold pixels outside the popup's box (%dx%d window)" % (w, h))
                # Negative control: a reference with half its pixels changed
                # does not compare equal.
                login_ref = os.path.join(opts.out, "changed-reference.ppm")
                rw, rh, rpx = read_ppm(ref)
                with open(login_ref, "wb") as f:
                    f.write(b"P6\n%d %d\n255\n" % (rw, rh) + rpx[:len(rpx) // 2] + bytes(len(rpx) - len(rpx) // 2))
                check(popup_matches(shot, login_ref, 40, 576 - 32 - 66) > 0,
                      "negative control: a different popup compared equal")
            else:
                problems.append("sdl2: no screenshot")

            # --no-achievements: no request at all.
            state.reset()
            shot_off = os.path.join(opts.out, "sdl2-off.ppm")
            p = run(opts.sdl2, home=home,
                    args=["--fast", "--no-audio", "--frames", "300", "--screenshot", shot_off,
                          "--no-achievements", "--ra-host", host, "--ra-account", account, ROM],
                    extra_env={"SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"})
            keep_log("sdl2-off", p)
            with state.lock:
                n = len(state.requests)
            check(p.returncode == 0 and n == 0, "sdl2 --no-achievements: exit %d, %d requests"
                  % (p.returncode, n))
            # Negative control: the same scan finds no popup without one.
            gold_off = popup_pixels(shot_off)[0] if os.path.exists(shot_off) else None
            check(gold_off == [], "sdl2 --no-achievements: popup pixels found: %r"
                  % (None if gold_off is None else len(gold_off)))
    finally:
        server.shutdown()

    # Our User-Agent on every request of every case.
    with state.lock:
        everything = list(state.everything)
    for form, headers in everything:
        ua = headers.get("User-Agent", "")
        check(UA_RE.match(ua) is not None, "User-Agent %r on %s" % (ua, form.get("r")))
    check(len(everything) > 20, "only %d requests in all" % len(everything))

    # No secret in any output; the token appears redacted where it is sent.
    for name, text in logs:
        for secret in secrets_in(text):
            check(False, "%s: the output shows %s" % (name, secret))
    # Negative control: the same scan catches a token logged in the clear.
    check(secrets_in("[http] I POST /x r=login2&u=tester&t=" + TOKEN) == [TOKEN],
          "negative control: the secret scan missed a token")
    check(any("t=[redacted]" in text for name, text in logs if name == "session"),
          "session: no redacted request in the debug log")

    if problems:
        print("cheevos_live: FAILED")
        for p in problems:
            print("  - " + p)
        print("  logs: %s" % opts.out)
        return 1
    print("cheevos_live: %d cases checked against the fake server (%.1f s)"
          % (28 if opts.sdl2 else 26, time.monotonic() - started))
    return 0


if __name__ == "__main__":
    sys.exit(main())
