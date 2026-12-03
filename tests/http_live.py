#!/usr/bin/env python3
"""Live test of the HTTP client: starts a local HTTP server on 127.0.0.1,
runs build/<platform>/test_http_live (tests/http_live.c) against it and
checks every answer, what the server received and the client's log.

On Linux (--bin) the program gets the requests as arguments. For the Wii
(--wii build/wii/test_http_live.dol) it runs in Dolphin (the Flatpak, with
the test profile of tests/dolphin.py): the requests go in a file on the
virtual SD card, the answers and the log come back there. Dolphin passes
the console's sockets to the PC's, so 127.0.0.1 is this machine; on top of
the Linux checks, the Wii log must show the network coming up, a name
looked up (localhost) and the connections traced.

The server answers in each way the client must handle: Content-Length,
chunked, until the connection closes, slowly, a 404, cut short, never. The
cut-short, refused and never-answered requests must be reported as
failures. Negative controls also show that the body comparison catches one
wrong byte and that the log scan catches a password logged in the clear.

Run by `make test` (Linux) and `make test-dolphin` (Wii); by hand:

    python3 tests/http_live.py --bin build/linux/test_http_live --out build/test-output/http
    python3 tests/http_live.py --wii build/wii/test_http_live.dol --out build/test-output/http-wii

Python standard library only. Nothing leaves the machine.
"""
import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
USER_AGENTS = {"linux": "LuWii/test (Linux) http-live/1", "wii": "LuWii/test (Wii) http-live/1"}
DOLPHIN_PROFILE = os.path.expanduser("~/.var/app/org.DolphinEmu.dolphin-emu/data/luwii-test")
DOLPHIN_SECONDS = 90
POST_BODY = b"r=login2&u=tester&p=fake-password-123&t=fake-token-456"
JSON_TOKEN = "fake-json-token-789"
SECRETS = ["fake-password-123", "fake-token-456", JSON_TOKEN]


def pattern(n, seed):
    """n deterministic bytes; a different seed gives different bytes."""
    return bytes((i * 31 + seed) % 251 for i in range(n))


LENGTH_BODY = pattern(200 * 1024, 1)  # more than 4 reads of 48 KB
CHUNK_SIZES = [1, 7, 4096, 70000, 3, 100000, 50]
CHUNKED_BODY = pattern(sum(CHUNK_SIZES), 2)
CLOSE_BODY = pattern(150 * 1024, 3)
SLOW_BODY = pattern(1000, 4)

seen = []  # (path, headers) of every request the server received
seen_lock = threading.Lock()
hang_reached = threading.Event()
stop_hanging = threading.Event()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # keep the test output quiet
        pass

    def record(self, body=b""):
        with seen_lock:
            seen.append((self.command, self.path, dict(self.headers), body))

    def send_body(self, status, body, content_type="application/octet-stream"):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        self.record()
        if self.path == "/length":
            self.send_body(200, LENGTH_BODY)
        elif self.path == "/chunked":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            pos = 0
            for i, size in enumerate(CHUNK_SIZES):
                ext = ";name=value" if i == 1 else ""
                self.wfile.write(b"%x%s\r\n" % (size, ext.encode()))
                self.wfile.write(CHUNKED_BODY[pos:pos + size] + b"\r\n")
                self.wfile.flush()
                pos += size
            self.wfile.write(b"0\r\nX-Trailer: yes\r\n\r\n")
        elif self.path == "/close":
            # HTTP/1.0 style: no length, the body ends when the connection does.
            self.wfile.write(b"HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n" + CLOSE_BODY)
            self.close_connection = True
        elif self.path == "/slow":
            self.send_response(200)
            self.send_header("Content-Length", str(len(SLOW_BODY)))
            self.end_headers()
            for i in range(0, len(SLOW_BODY), 100):
                self.wfile.write(SLOW_BODY[i:i + 100])
                self.wfile.flush()
                time.sleep(0.05)
        elif self.path == "/truncated":
            self.send_response(200)
            self.send_header("Content-Length", "5000")
            self.end_headers()
            self.wfile.write(pattern(1000, 5))
            self.close_connection = True
        elif self.path == "/hang":
            hang_reached.set()
            stop_hanging.wait(10)
            self.close_connection = True
        else:
            self.send_body(404, b"not found", "text/plain")

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        self.record(body)
        answer = {
            "method": "POST",
            "ua": self.headers.get("User-Agent"),
            "content_type": self.headers.get("Content-Type"),
            "body": body.decode("latin-1"),
            "Token": JSON_TOKEN,  # as a login answer would carry it
        }
        self.send_body(200, json.dumps(answer).encode(), "application/json")


def body_problem(name, got, expected):
    """None if got is the expected body, else what is wrong."""
    if got != expected:
        return "%s: body differs (%d bytes, expected %d)" % (name, len(got), len(expected))
    return None


def secrets_in(log):
    """The secrets a log shows."""
    return [s for s in SECRETS if s in log]


def free_port():
    """A port with nothing listening (bound, then released)."""
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def run_linux(binary, out, requests):
    """(exit status, result lines, log) of the Linux program."""
    # At debug level, so the worker thread logs too (under the log lock),
    # and the redaction is checked on those lines as well.
    proc = subprocess.run([binary, out] + requests, capture_output=True, text=True, timeout=60,
                          env=dict(os.environ, LUWII_LOG="debug"))
    return proc.returncode, proc.stdout, proc.stderr


def run_wii(dol, out, requests):
    """(exit status, result lines, log) of the Wii program in Dolphin; the
    bodies are copied from the virtual SD card to out."""
    sd = os.path.join(DOLPHIN_PROFILE, "sd")
    if os.path.isdir(sd):
        shutil.rmtree(sd)
    card = os.path.join(sd, "luwii-http")
    os.makedirs(card)
    with open(os.path.join(card, "requests.txt"), "w") as f:
        f.write("\n".join(requests) + "\n")
    proc = subprocess.run([os.path.join(REPO, "tools", "run-dolphin.sh"), dol, str(DOLPHIN_SECONDS)],
                          capture_output=True, text=True, timeout=DOLPHIN_SECONDS + 60,
                          env=dict(os.environ, LUWII_DOLPHIN_PROFILE=DOLPHIN_PROFILE))
    for name in os.listdir(card):
        if name.endswith(".body"):
            shutil.copy(os.path.join(card, name), out)

    def read(name):
        path = os.path.join(card, name)
        return open(path, errors="replace").read() if os.path.exists(path) else ""
    # The program's own exit status (Dolphin's says nothing about it).
    status = read("status.txt").strip() or "unknown (no status.txt: the program did not end)"
    if "timed out" in proc.stderr:
        status = "timed out (the program did not end)"
    elif proc.returncode != 0:
        status = "Dolphin exited with %d" % proc.returncode
    elif status == "0":
        status = 0
    return status, read("results.txt"), read("client.log")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    which = ap.add_mutually_exclusive_group(required=True)
    which.add_argument("--bin", help="the Linux test_http_live program")
    which.add_argument("--wii", help="the Wii test_http_live.dol, run in Dolphin")
    ap.add_argument("--out", required=True, help="folder for the bodies and the log")
    opts = ap.parse_args()
    platform = "wii" if opts.wii else "linux"
    user_agent = USER_AGENTS[platform]
    os.makedirs(opts.out, exist_ok=True)
    for name in os.listdir(opts.out):
        if name.endswith(".body"):
            os.remove(os.path.join(opts.out, name))

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    base = "http://127.0.0.1:%d" % port
    refused = "http://127.0.0.1:%d/" % free_port()

    # (request argument, expected status or None, expected body or None, expected error)
    cases = [
        ("GET:" + base + "/length", 200, LENGTH_BODY, "ok"),
        # A name: looked up (on the Wii with the retries of core/net_resolve).
        ("GET:http://localhost:%d/length" % port, 200, LENGTH_BODY, "ok"),
        ("GET:" + base + "/chunked", 200, CHUNKED_BODY, "ok"),
        ("GET:" + base + "/close", 200, CLOSE_BODY, "ok"),
        ("GET:" + base + "/slow", 200, SLOW_BODY, "ok"),
        ("GET:" + base + "/missing", 404, b"not found", "ok"),
        # A token in the query: redacted in the worker's debug line too.
        ("GET:" + base + "/missing?u=tester&t=fake-token-456", 404, b"not found", "ok"),
        ("POST:" + base + "/echo", 200, None, "ok"),
        ("GET:" + base + "/truncated", None, None, "connection closed before the response ended"),
        ("GET:" + refused, None, None, "could not connect"),
        ("GET:https://127.0.0.1/", None, None, "invalid URL (only http:// is supported)"),
        # Last: never answered, so stopping the queue must cancel it.
        ("HOLD:" + base + "/hang", None, None, "cancelled"),
    ]

    started = time.monotonic()
    try:
        requests = [c[0] for c in cases]
        if opts.wii:
            status, results, log = run_wii(opts.wii, opts.out, requests)
        else:
            status, results, log = run_linux(opts.bin, opts.out, requests)
    finally:
        stop_hanging.set()
        server.shutdown()
    elapsed = time.monotonic() - started
    with open(os.path.join(opts.out, "client.log"), "w") as f:
        f.write(log)

    problems = []
    if status != 0:
        problems.append("test_http_live exited with %s:\n%s" % (status, log[-3000:]))
    lines = results.splitlines()
    if len(lines) != len(cases):
        problems.append("expected %d result lines, got %d:\n%s" % (len(cases), len(lines), results))
        lines = []

    for i, (line, (arg, status, body, error)) in enumerate(zip(lines, cases)):
        parts = line.split(" ", 3)
        got_status, got_len, got_error = int(parts[1]), int(parts[2]), parts[3]
        name = arg.split(":", 1)[0] + " " + arg.rsplit("/", 1)[-1]
        if got_error != error:
            problems.append("%s: error %r, expected %r" % (name, got_error, error))
            continue
        if status is not None and got_status != status:
            problems.append("%s: status %d, expected %d" % (name, got_status, status))
        path = os.path.join(opts.out, "%d.body" % i)
        got_body = open(path, "rb").read() if os.path.exists(path) else None
        if error != "ok":
            if got_body is not None:
                problems.append("%s: failed, but a body was delivered" % name)
            continue
        if got_body is None or len(got_body) != got_len:
            problems.append("%s: body missing or of the wrong length" % name)
            continue
        if body is not None:
            problem = body_problem(name, got_body, body)
            if problem:
                problems.append(problem)
            elif arg.endswith("/length"):
                # Negative control: one wrong byte in what the client
                # delivered must be caught by the same comparison.
                corrupt = bytearray(got_body)
                corrupt[len(corrupt) // 2] ^= 1
                if not body_problem(name, bytes(corrupt), body):
                    problems.append("negative control: a corrupted body compared equal")
        if arg.startswith("POST:"):
            echo = json.loads(got_body)
            if echo["body"].encode("latin-1") != POST_BODY:
                problems.append("POST: the server received %r" % echo["body"])
            if echo["content_type"] != "application/x-www-form-urlencoded":
                problems.append("POST: Content-Type %r" % echo["content_type"])

    # What the server received: our User-Agent and Connection: close, always.
    with seen_lock:
        requests = list(seen)
    if len(requests) != len(cases) - 2:  # all but the refused and the https ones
        problems.append("the server received %d requests, expected %d" % (len(requests), len(cases) - 2))
    for method, path, headers, _ in requests:
        if headers.get("User-Agent") != user_agent:
            problems.append("%s %s: User-Agent %r" % (method, path, headers.get("User-Agent")))
        if headers.get("Connection", "").lower() != "close":
            problems.append("%s %s: Connection %r" % (method, path, headers.get("Connection")))
    if not hang_reached.is_set():
        problems.append("the held request never reached the server (stop did not cancel a transfer in progress)")
    stopped = re.search(r"\] I stopped in (\d+) ms", log)
    if not stopped:
        problems.append("no 'stopped in' line in the log")
    elif int(stopped.group(1)) > 1000:
        problems.append("stopping took %s ms: the held request was not cancelled quickly" % stopped.group(1))
    if elapsed > (DOLPHIN_SECONDS if opts.wii else 20):
        problems.append("took %.1f s" % elapsed)

    # The log: one line per request, and no secret, from the request or the answer.
    for secret in secrets_in(log):
        problems.append("the log shows a secret: %s" % secret)
    # Negative control: the scan catches a password logged in the clear.
    if not secrets_in(log + "\n[http] I POST /x r=login2&u=tester&p=fake-password-123\n"):
        problems.append("negative control: the secret scan missed an unredacted line")
    if "p=[redacted]&t=[redacted]" not in log:
        problems.append("the POST line is not in the log, redacted")
    if log.count("[http]") < len(cases):
        problems.append("expected a log line per request:\n" + log)
    if "] D POST " + base + "/echo: started (worker)" not in log:
        problems.append("no debug line from the worker thread for the POST")
    if "] D GET " + base + "/missing?u=tester&t=[redacted]: started (worker)" not in log:
        problems.append("no redacted debug line from the worker for the token in the query")
    if opts.wii:
        # The Wii layer's own trace (platform/wii/net.c).
        if not re.search(r"\] I network up: \d+\.\d+\.\d+\.\d+, after \d+ ms", log):
            problems.append("the log does not show the network coming up")
        if not re.search(r"\] D connect 127\.0\.0\.1 \(127\.0\.0\.1:%d\): connected" % port, log):
            problems.append("the log does not trace the connections")
        if not re.search(r"\] D connect localhost \(127\.0\.0\.1:%d\): connected" % port, log):
            problems.append("the log does not trace the connection to a name")
        if not re.search(r"\] D localhost resolved \(\d+ ms, \d+ address(es)?\)", log):
            problems.append("the log does not trace the name lookup")
        if not re.search(r"\] D connect 127\.0\.0\.1 \(127\.0\.0\.1:\d+\): failed", log):
            problems.append("the log does not trace the refused connection")
        # "in progress", wait, "already connected": the non-blocking path.
        if not re.search(r": connected \(0\) after \d+ ms, ([2-9]|\d\d+) calls", log):
            problems.append("no connection took the non-blocking path (more than one connect call)")

    if problems:
        print("http_live: FAILED")
        for p in problems:
            print("  - " + p)
        print("  log: %s" % os.path.join(opts.out, "client.log"))
        return 1
    print("http_live: %d requests checked against the local server (%.1f s)" % (len(cases), elapsed))
    return 0


if __name__ == "__main__":
    sys.exit(main())
