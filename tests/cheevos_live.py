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
  - the first two unlock requests fail (503): the unlock is retried and
    still reaches the server before the program exits;
  - an unknown game, a refused token and an unreachable server: the game
    still runs, achievements off.
Every request must carry our User-Agent; no log shows the password or the
token. Nothing leaves the machine.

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
import subprocess
import sys
import threading
import time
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


def game_set(md5):
    return {
        "Success": True, "GameId": GAME_ID, "Title": "acid2 test", "ConsoleId": 4,
        "ImageIconUrl": "http://127.0.0.1/none.png", "RichPresenceGameId": GAME_ID,
        "RichPresencePatch": "",
        "Sets": [{
            "AchievementSetId": 1, "GameId": GAME_ID, "Title": None, "Type": "core",
            "ImageIconUrl": "http://127.0.0.1/none.png",
            "Achievements": [
                # 0x0134: the cartridge title's first byte; ".60." = 60 frames
                achievement(ACH_OK, "Test unlock", "0xH0134=68_0xH0000=0xH0000.60."),
                achievement(ACH_NEVER, "Never", "0xH0134=69_0xH0000=0xH0000.60."),
            ],
            "Leaderboards": [],
        }],
    }


class FakeRA:
    """The server's state, shared by the handler threads."""

    def __init__(self, known_hash):
        self.lock = threading.Lock()
        self.known_hash = known_hash
        self.requests = []          # (form dict, headers dict)
        self.award_failures = 0     # how many award requests to answer 503

    def reset(self, award_failures=0):
        with self.lock:
            self.requests = []
            self.award_failures = award_failures

    def answer(self, form):
        r = form.get("r", "")
        with self.lock:
            if r == "login2":
                ok = form.get("u") == USER and (form.get("p") == PASSWORD or form.get("t") == TOKEN)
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
                return 200, game_set(self.known_hash)
            if r == "startsession":
                return 200, {"Success": True, "Unlocks": [], "HardcoreUnlocks": [],
                             "ServerNow": int(time.time())}
            if r == "awardachievement":
                if self.award_failures > 0:
                    self.award_failures -= 1
                    return 503, None
                return 200, {"Success": True, "Score": 0, "SoftcoreScore": 15,
                             "AchievementID": int(form.get("a", "0")), "AchievementsRemaining": 1}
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
            status, answer = state.answer(form)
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


def run(runner, args, stdin=None, timeout=60):
    env = dict(os.environ)
    env.pop("LUWII_LOG", None)
    return subprocess.run([runner] + args, input=stdin, capture_output=True, text=True,
                          timeout=timeout, env=env)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--runner", required=True, help="the headless runner")
    ap.add_argument("--out", required=True, help="folder for the logs and account files")
    opts = ap.parse_args()
    os.makedirs(opts.out, exist_ok=True)
    for name in os.listdir(opts.out):
        os.remove(os.path.join(opts.out, name))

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

    def awarded():
        with state.lock:
            return [f for f, _ in state.requests if f.get("r") == "awardachievement"]

    started = time.monotonic()
    try:
        # 1. A wrong password: refused, nothing saved.
        state.reset()
        p = run(opts.runner, ["--ra-login", USER, "--ra-host", host, "--ra-account", account] + debug,
                stdin="wrong-password\n")
        keep_log("login-wrong", p)
        check(p.returncode == 1, "wrong password: exit %d, expected 1" % p.returncode)
        check(not os.path.exists(account), "wrong password: an account file was written")
        check("login failed" in p.stderr, "wrong password: no 'login failed' line")

        # 2. The right password: the token is saved, privately.
        state.reset()
        p = run(opts.runner, ["--ra-login", USER, "--ra-host", host, "--ra-account", account] + debug,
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
        p = run(opts.runner, ["--achievements", "--ra-host", host, "--ra-account", account,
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
        check([a.get("a") for a in awards] == [str(ACH_OK)],
              "session: expected exactly one award for %d, got %r" % (ACH_OK, awards))
        check(all(a.get("h") == "0" and a.get("m") == md5 for a in awards),
              "session: the award is not casual or names another hash: %r" % awards)
        check("Unlocked: Test unlock (5 points)" in p.stderr, "session: no 'Unlocked' line")
        check("Logged in as tester" in p.stderr, "session: no 'Logged in' line")
        for form, headers in seen:
            ua = headers.get("User-Agent", "")
            check(UA_RE.match(ua) is not None, "session: User-Agent %r" % ua)

        # 4. The first two unlock requests fail: retried, and sent before exit.
        state.reset(award_failures=2)
        p = run(opts.runner, ["--achievements", "--ra-host", host, "--ra-account", account,
                              "--frames", "300"] + debug + [ROM])
        keep_log("retry", p)
        check(p.returncode == 0, "retry: exit %d" % p.returncode)
        check(len(awarded()) == 3 and state.award_failures == 0,
              "retry: expected 3 award requests (2 failed), got %d" % len(awarded()))
        check("Back online" in p.stderr, "retry: no 'Back online' line after the retry")

        # 5. An unknown game: runs, no achievements.
        state.reset()
        p = run(opts.runner, ["--achievements", "--ra-host", host, "--ra-account", account,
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
        p = run(opts.runner, ["--achievements", "--ra-host", host, "--ra-account", bad,
                              "--frames", "60"] + debug + [ROM])
        keep_log("bad-token", p)
        check(p.returncode == 0 and "frame 60 " in p.stdout, "bad token: did not run")
        check("login failed" in p.stderr, "bad token: no 'login failed' line")
        check(not awarded(), "bad token: an award was sent")

        # 7. No server at all: runs, achievements off, in reasonable time.
        t0 = time.monotonic()
        p = run(opts.runner, ["--achievements", "--ra-host", "http://127.0.0.1:%d" % free_port(),
                              "--ra-account", account, "--frames", "60"] + debug + [ROM])
        keep_log("no-server", p)
        check(p.returncode == 0 and "frame 60 " in p.stdout, "no server: did not run")
        check(time.monotonic() - t0 < 30, "no server: took %.0f s" % (time.monotonic() - t0))
    finally:
        server.shutdown()

    # No secret in any output; the token appears redacted where it is sent.
    for name, text in logs:
        for secret in SECRETS:
            check(secret not in text, "%s: the output shows %s" % (name, secret))
    # Negative control: the same scan catches a token logged in the clear.
    check(any(s in "x t=" + TOKEN for s in SECRETS), "negative control: the scan missed a token")
    check(any("t=[redacted]" in text for name, text in logs if name == "session"),
          "session: no redacted request in the debug log")

    if problems:
        print("cheevos_live: FAILED")
        for p in problems:
            print("  - " + p)
        print("  logs: %s" % opts.out)
        return 1
    print("cheevos_live: 7 cases checked against the fake server (%.1f s)" % (time.monotonic() - started))
    return 0


if __name__ == "__main__":
    sys.exit(main())
