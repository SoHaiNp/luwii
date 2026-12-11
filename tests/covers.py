#!/usr/bin/env python3
"""Tests of tools/covers.py (#128), offline: a made-up card, made-up
No-Intro lists and thumbnails served from a local HTTP server.

- PNG: every colour type and depth the tool reads (grey 1-bit, RGB, palette
  with transparency, grey+alpha 16-bit, RGBA, interlaced) decodes to the
  pixels it was made from.
- Fitting: a picture is shrunk into 168x240 by area averaging, aspect kept,
  never enlarged.
- CMPR: the file's header and size; a flat picture and a two-colour block
  come back exact (after RGB565); a gradient comes back close; a size that
  is not a multiple of 8 is padded.
- A run on the card: each console's folder, the folder set in
  settings.cfg, and luwii/roms; games named by CRC (a .nes with its header,
  a .zip), by file name (a hack), from a --from folder (a picture named
  after the ROM), and one not found; a libretro-thumbnails link followed; a
  player's own .png never touched. A second run does nothing and downloads
  nothing; --dry-run writes nothing; --offline downloads nothing;
  --replace makes the .cmp again but keeps the .png.
- The consoles the tool knows are the cores' CORE_SYSTEM (cores/*.mk).

    python3 tests/covers.py --out build/test-output/covers
"""
import argparse
import binascii
import http.server
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import urllib.parse
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
TOOL = os.path.join(REPO, "tools", "covers.py")
sys.path.insert(0, os.path.join(REPO, "tools"))
import covers  # noqa: E402

NES_DB = "Nintendo - Nintendo Entertainment System"
GB_DB = "Nintendo - Game Boy"


# ---- PNG files to read ----------------------------------------------------------

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def pack_rows(rows_of_samples, depth):
    """Rows of sample values as filtered (type 0) PNG rows."""
    out = b""
    for samples in rows_of_samples:
        if depth == 16:
            data = b"".join(struct.pack(">H", v) for v in samples)
        elif depth == 8:
            data = bytes(samples)
        else:
            bits = "".join(format(v, "0%db" % depth) for v in samples)
            bits += "0" * (-len(bits) % 8)
            data = bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
        out += b"\x00" + data
    return out


def make_png(w, h, ctype, depth, samples, plte=None, trns=None, interlace=0):
    """samples: per pixel, a tuple of channel values (row by row)."""
    pix = [[samples[y * w + x] for x in range(w)] for y in range(h)]
    if interlace:
        raw = b""
        for x0, y0, dx, dy in ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4),
                               (1, 0, 2, 2), (0, 1, 1, 2)):
            sub = [[v for x in range(x0, w, dx) for v in pix[y][x]] for y in range(y0, h, dy)]
            sub = [r for r in sub if r]
            raw += pack_rows(sub, depth)
    else:
        raw = pack_rows([[v for p in row for v in p] for row in pix], depth)
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, interlace))
    if plte:
        out += chunk(b"PLTE", plte)
    if trns:
        out += chunk(b"tRNS", trns)
    return out + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def rgb_png(w, h, color_at):
    return make_png(w, h, 2, 8, [color_at(x, y) for y in range(h) for x in range(w)])


# ---- the server ----------------------------------------------------------------------

class Server:
    def __init__(self, root):
        self.root, self.requests = root, []
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                outer.requests.append(urllib.parse.unquote(self.path))
                path = os.path.join(outer.root, urllib.parse.unquote(self.path).lstrip("/"))
                if not os.path.isfile(path):
                    self.send_error(404)
                    return
                data = open(path, "rb").read()
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *a):
                pass

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.url = "http://127.0.0.1:%d" % self.httpd.server_address[1]


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def dat_entry(name, rom, data):
    return 'game (\n\tname "%s"\n\trom ( name "%s" size %d crc %08X )\n)\n' % (
        name, rom, len(data), binascii.crc32(data) & 0xFFFFFFFF)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    shutil.rmtree(args.out, ignore_errors=True)
    os.makedirs(args.out)
    failures = []
    passed = 0

    def check(ok, what):
        nonlocal passed
        if ok:
            passed += 1
        else:
            failures.append(what)
            print("FAIL " + what)

    # ---- PNG decoding
    w, h = 5, 3
    rgb = [((x * 50) % 256, (y * 90) % 256, (x * y * 30) % 256) for y in range(h) for x in range(w)]
    for interlace in (0, 1):
        dw, dh, rows = covers.png_decode(make_png(w, h, 2, 8, rgb, interlace=interlace))
        got = [tuple(rows[y][x * 4:x * 4 + 3]) for y in range(dh) for x in range(dw)]
        check((dw, dh) == (w, h) and got == rgb, "RGB PNG (interlace %d) read back" % interlace)
    rgba = [p + (x * 60,) for (x, p) in zip([i % w for i in range(w * h)], rgb)]
    _, _, rows = covers.png_decode(make_png(w, h, 6, 8, rgba))
    check([tuple(rows[y][x * 4:x * 4 + 4]) for y in range(h) for x in range(w)] == rgba, "RGBA PNG read back")
    grey1 = [((x + y) % 2,) for y in range(h) for x in range(w)]
    _, _, rows = covers.png_decode(make_png(w, h, 0, 1, grey1))
    check([rows[y][x * 4] for y in range(h) for x in range(w)] == [v[0] * 255 for v in grey1],
          "1-bit grey PNG read back")
    ga16 = [(x * 10000, 65535 - y * 20000) for y in range(h) for x in range(w)]
    _, _, rows = covers.png_decode(make_png(w, h, 4, 16, ga16))
    check([(rows[y][x * 4], rows[y][x * 4 + 3]) for y in range(h) for x in range(w)] ==
          [(g >> 8, a >> 8) for g, a in ga16], "16-bit grey+alpha PNG read back")
    pal = bytes([10, 20, 30, 200, 100, 0, 0, 0, 255])
    idx = [((x + y) % 3,) for y in range(h) for x in range(w)]
    _, _, rows = covers.png_decode(make_png(w, h, 3, 8, idx, plte=pal, trns=bytes([255, 128])))
    check([tuple(rows[y][x * 4:x * 4 + 4]) for y in range(h) for x in range(w)] ==
          [tuple(pal[i[0] * 3:i[0] * 3 + 3]) + ((255, 128, 255)[i[0]],) for i in idx],
          "palette PNG with transparency read back")
    try:
        covers.png_decode(b"GIF89a....")
        check(False, "a GIF refused")
    except ValueError:
        check(True, "a GIF refused")

    # ---- fitting
    big = bytearray()
    for y in range(480):
        for x in range(336):
            big += bytes((255, 255, 255) if (x + y) % 2 else (0, 0, 0))
    fw, fh, fpx = covers.fit(336, 480, big)
    check((fw, fh) == (168, 240) and all(120 <= v <= 135 for v in fpx),
          "a 336x480 checkerboard shrunk to 168x240, averaged to grey")
    fw, fh, _ = covers.fit(240, 240, bytes(240 * 240 * 3))
    check((fw, fh) == (168, 168), "a square picture fitted to 168x168")
    small = bytes(range(90)) * 10
    check(covers.fit(10, 30, small) == (10, 30, small), "a small picture left as it is")
    _, _, flat = covers.png_decode(make_png(1, 1, 6, 8, [(255, 255, 255, 0)]))
    check(bytes(covers.flatten(1, 1, flat)) == bytes(covers.PANEL), "a transparent pixel on the panel colour")

    # ---- CMPR
    solid = bytes((200, 40, 90)) * (16 * 16)
    data = covers.encode_cmpr(16, 16, solid)
    check(data[:12] == b"LWCV\x01\x01\x00\x00" + struct.pack(">HH", 16, 16) and
          data[12:32] == bytes(20) and len(data) == 32 + 16 * 16 // 2, "CMPR header and size")
    expect = bytes(covers.from565(covers.to565((200, 40, 90)))) * 256
    check(covers.decode_cmpr(data)[2] == expect, "a flat picture comes back exact (RGB565)")
    two = bytearray()
    for y in range(8):
        for x in range(8):
            two += bytes((248, 0, 0) if (x + y) % 2 else (0, 0, 248))
    two565 = b"".join(bytes(covers.from565(covers.to565(two[i:i + 3]))) for i in range(0, len(two), 3))
    check(covers.decode_cmpr(covers.encode_cmpr(8, 8, bytes(two)))[2] == two565,
          "a two-colour block comes back exact (RGB565)")
    grad = bytearray()
    for y in range(64):
        for x in range(64):
            grad += bytes((x * 4, y * 4, 128))
    back = covers.decode_cmpr(covers.encode_cmpr(64, 64, bytes(grad)))[2]
    mse = sum((a - b) ** 2 for a, b in zip(grad, back)) / len(grad)
    check(10 * math.log10(255 * 255 / mse) > 35, "a gradient comes back close (PSNR %.1f dB)" %
          (10 * math.log10(255 * 255 / mse)))
    odd = covers.encode_cmpr(13, 10, bytes(13 * 10 * 3))
    check(len(odd) == 32 + 16 * 16 // 2 and covers.decode_cmpr(odd)[:2] == (13, 10),
          "a 13x10 picture padded to 16x16 tiles, its size kept")

    # ---- the consoles are the cores'
    systems = set()
    for f in os.listdir(os.path.join(REPO, "cores")):
        if f.endswith(".mk"):
            m = re.search(r"^CORE_SYSTEM\s*:=\s*(\S+)", open(os.path.join(REPO, "cores", f)).read(), re.M)
            if m:
                systems.add(m.group(1))
    check(systems == set(covers.CONSOLES), "the tool's consoles (%s) are the cores' CORE_SYSTEM (%s)"
          % (sorted(covers.CONSOLES), sorted(systems)))

    # ---- a run on a card
    card, cache, web, mine = (os.path.join(args.out, n) for n in ("card", "cache", "web", "mine"))
    alpha = b"ALPHA-ROM" * 100
    beta = b"BETA-ROM" * 100
    epsilon = b"EPSILON-ROM" * 100
    write(os.path.join(card, "luwii/roms/nes/Alpha.nes"), b"NES\x1a" + bytes(12) + alpha)
    with zipfile.ZipFile(os.path.join(card, "luwii/roms/Beta.zip"), "w") as z:
        z.writestr("readme.txt", b"x")
        z.writestr("beta.nes", beta)
    write(os.path.join(card, "luwii/roms/Gamma Quest [hack].nes"), b"NES\x1a" + bytes(12) + b"hacked")
    write(os.path.join(card, "luwii/roms/Delta.nes"), b"NES\x1a" + bytes(12) + b"nobody knows me")
    write(os.path.join(card, "luwii/roms/Omega Saga.nes"), b"NES\x1a" + bytes(12) + b"short name")
    write(os.path.join(card, "luwii/roms/Theta Wars.nes"), b"NES\x1a" + bytes(12) + b"two starts")
    write(os.path.join(card, "luwii/roms/Zeta.nes"), b"zeta")
    write(os.path.join(card, "mygb/Epsilon.gb"), epsilon)
    write(os.path.join(card, "luwii/settings.cfg"), b"achievements=on\n ROMS.GB = sd:/mygb/ \n")
    own_png = rgb_png(4, 4, lambda x, y: (1, 2, 3))
    write(os.path.join(card, "luwii/covers/nes/Zeta.png"), own_png)
    write(os.path.join(mine, "Epsilon.png"), rgb_png(30, 40, lambda x, y: (0, 200, 0)))
    write(os.path.join(card, "luwii/roms/Eta.nes"), b"eta")
    write(os.path.join(card, "luwii/covers/nes/Eta.png"),
          make_png(2, 2, 3, 8, [(0,)] * 4, plte=bytes(3)))

    nes_dat = (dat_entry("Alpha Game (USA)", "Alpha Game (USA).nes", alpha) +
               dat_entry("Beta Game (USA)", "Beta Game (USA).nes", beta) +
               dat_entry("Gamma Quest (Japan)", "Gamma Quest (Japan).nes", b"j") +
               dat_entry("Gamma Quest (USA)", "Gamma Quest (USA).nes", b"u") +
               dat_entry("Omega Saga - The Long Name (USA)", "o.nes", b"o") +
               dat_entry("Theta Wars One (USA)", "t1.nes", b"t1") +
               dat_entry("Theta Wars Two (USA)", "t2.nes", b"t2"))
    write(os.path.join(web, "db", NES_DB + ".dat"), nes_dat.encode())
    write(os.path.join(web, "db", GB_DB + ".dat"), dat_entry("Epsilon (World)", "e.gb", epsilon).encode())
    for other in ("Nintendo - Family Computer Disk System", "Nintendo - Game Boy Color"):
        write(os.path.join(web, "db", other + ".dat"), b"clrmamepro (\n)\n")
    thumbs = os.path.join(web, "thumbs", "Nintendo_-_Nintendo_Entertainment_System", "master", "Named_Boxarts")
    write(os.path.join(thumbs, "Alpha Game (USA).png"), rgb_png(336, 480, lambda x, y: (200, 0, 0)))
    write(os.path.join(thumbs, "Beta Game (USA).png"), b"Beta Game (Europe).png")  # a git link
    write(os.path.join(thumbs, "Beta Game (Europe).png"), rgb_png(100, 140, lambda x, y: (0, 0, 200)))
    write(os.path.join(thumbs, "Gamma Quest (USA).png"), rgb_png(60, 60, lambda x, y: (x * 4, y * 4, 0)))
    write(os.path.join(thumbs, "Omega Saga - The Long Name (USA).png"), rgb_png(8, 8, lambda x, y: (9, 9, 9)))
    write(os.path.join(thumbs, "Theta Wars One (USA).png"), rgb_png(8, 8, lambda x, y: (9, 9, 9)))
    server = Server(web)

    def run(*extra):
        r = subprocess.run([sys.executable, TOOL, card, "--cache", cache,
                            "--database-url", server.url + "/db", "--thumbnails-url", server.url + "/thumbs",
                            "--jobs", "2"] + list(extra), capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    covers_dir = os.path.join(card, "luwii", "covers")

    def cover(console, name):
        p = os.path.join(covers_dir, console, name)
        return open(p, "rb").read() if os.path.exists(p) else None

    code, out = run("--dry-run", "--from", mine)
    check(code == 0 and not os.path.exists(os.path.join(covers_dir, "nes", "Alpha.cmp")) and
          "would make" in out, "--dry-run writes nothing")
    code, out = run("--from", mine)
    print(out, end="")
    a = cover("nes", "Alpha.cmp")
    check(a is not None and covers.decode_cmpr(a)[:2] == (168, 240) and
          covers.decode_cmpr(a)[2][:3] == bytes(covers.from565(covers.to565((200, 0, 0)))),
          "a .nes with its header named by CRC: its cover downloaded, shrunk to 168x240")
    b = cover("nes", "Beta.cmp")
    check(b is not None and covers.decode_cmpr(b)[:2] == (100, 140),
          "a .zip named by CRC, its cover found through a libretro-thumbnails link")
    g = cover("nes", "Gamma Quest [hack].cmp")
    check(g is not None and "matched by name to \"Gamma Quest (USA)\"" in out,
          "a hack matched by file name, to the USA release")
    e = cover("gb", "Epsilon.cmp")
    check(e is not None and covers.decode_cmpr(e)[:2] == (30, 40),
          "a game in the folder set in settings.cfg, its cover from a --from folder (named after the ROM)")
    check(cover("nes", "Delta.cmp") is None and "nes/Delta: not identified" in out,
          "a game nobody knows: no cover, said")
    check(cover("nes", "Zeta.png") == own_png and cover("nes", "Zeta.cmp") is None,
          "the player's own .png left alone, no .cmp made")
    check(cover("nes", "Omega Saga.cmp") is not None and "matched by name to \"Omega Saga - The Long Name (USA)\"" in out,
          "a name that starts only one title matched to it")
    check(cover("nes", "Theta Wars.cmp") is None and "nes/Theta Wars: not identified" in out,
          "a name that starts two titles not guessed")
    check("luwii/covers/nes/Eta.png: LuWii cannot read it (only 8-bit RGB or RGBA" in out and
          "Zeta.png: LuWii" not in out, "a player's .png the Wii cannot read: said")
    check(code == 0 and "covers made: 5" in out and "already there: 2" in out, "run summary")
    check(not [n for n in os.listdir(os.path.join(covers_dir, "nes")) if n.endswith(".tmp")],
          "no .tmp left")

    asked = len(server.requests)
    mtime = os.path.getmtime(os.path.join(covers_dir, "nes", "Alpha.cmp"))
    code, out = run("--from", mine)
    check(code == 0 and "covers made: 0" in out and "already there: 7" in out and
          os.path.getmtime(os.path.join(covers_dir, "nes", "Alpha.cmp")) == mtime,
          "a second run makes nothing")
    check(len(server.requests) == asked, "a second run downloads nothing (%s)" %
          server.requests[asked:])
    asked = len(server.requests)

    os.remove(os.path.join(covers_dir, "nes", "Alpha.cmp"))
    code, out = run("--offline", "--cache", os.path.join(args.out, "empty-cache"))
    check(len(server.requests) == asked and cover("nes", "Alpha.cmp") is None,
          "--offline with nothing kept downloads nothing")
    code, out = run("--offline")
    check(cover("nes", "Alpha.cmp") is not None and len(server.requests) == asked,
          "--offline uses what an earlier run kept")

    os.utime(os.path.join(covers_dir, "nes", "Beta.cmp"), (1, 1))
    code, out = run("--replace", "--from", mine)
    check(os.path.getmtime(os.path.join(covers_dir, "nes", "Beta.cmp")) != 1 and
          cover("nes", "Zeta.png") == own_png, "--replace makes the .cmp again, keeps the .png")

    code, out = run("--console", "gb")
    check(code == 0 and "nes:" not in out, "--console gb looks at the Game Boy only")
    r = subprocess.run([sys.executable, TOOL, os.path.join(args.out, "nowhere")], capture_output=True, text=True)
    check(r.returncode == 2 and "no luwii folder" in r.stderr, "a folder without luwii/ refused")
    write(os.path.join(card, "luwii/settings.cfg"), b"roms.nes=usb:/games\n")
    code, out = run("--offline", "--console", "nes")
    check("roms.nes=usb:/games: not on this card" in out, "a usb:/ folder without --usb: said, skipped")

    server.httpd.shutdown()
    print("%d passed, %d failed" % (passed, len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
