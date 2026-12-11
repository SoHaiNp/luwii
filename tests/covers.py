#!/usr/bin/env python3
"""Tests of tools/covers.py (#128), offline: a made-up card, made-up
No-Intro lists and thumbnails served from a local HTTP server.

See docs/testing.md, "The covers test", for what each part checks.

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


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def pack_rows(rows_of_samples, depth, bpp):
    """Rows of sample values as PNG rows, each row with the next filter in
    turn (none, sub, up, average, Paeth), as real encoders mix them."""
    out, prev = b"", None
    for n, samples in enumerate(rows_of_samples):
        if depth == 16:
            data = b"".join(struct.pack(">H", v) for v in samples)
        elif depth == 8:
            data = bytes(samples)
        else:
            bits = "".join(format(v, "0%db" % depth) for v in samples)
            bits += "0" * (-len(bits) % 8)
            data = bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
        up = prev if prev is not None and len(prev) == len(data) else bytes(len(data))
        ft = n % 5
        enc = bytearray()
        for i, v in enumerate(data):
            a = data[i - bpp] if i >= bpp else 0
            c = up[i - bpp] if i >= bpp else 0
            pred = (0, a, up[i], (a + up[i]) >> 1, paeth(a, up[i], c))[ft]
            enc.append((v - pred) & 255)
        out += bytes((ft,)) + bytes(enc)
        prev = data
    return out


def make_png(w, h, ctype, depth, samples, plte=None, trns=None, interlace=0):
    """samples: per pixel, a tuple of channel values (row by row)."""
    pix = [[samples[y * w + x] for x in range(w)] for y in range(h)]
    bpp = max(1, len(samples[0]) * depth // 8)
    if interlace:
        raw = b""
        for x0, y0, dx, dy in ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4),
                               (1, 0, 2, 2), (0, 1, 1, 2)):
            sub = [[v for x in range(x0, w, dx) for v in pix[y][x]] for y in range(y0, h, dy)]
            sub = [r for r in sub if r]
            raw += pack_rows(sub, depth, bpp)
    else:
        raw = pack_rows([[v for p in row for v in p] for row in pix], depth, bpp)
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


def gx_decode(data, padded=False):
    """A cover file's picture as the GPU reads GX_TF_CMPR, written apart
    from the tool's: 8x8 tiles left to right, top to bottom; in each, four
    4x4 blocks (top left, top right, bottom left, bottom right) of two
    big-endian RGB565 colours and a byte of 2-bit indices per row, the
    leftmost pixel in the top bits; with c0 > c1, indices 2 and 3 are 5/8
    and 3/8 of c0 (Dolphin's DXTBlend). RGB bytes of w x h, or of the whole
    tiles with padded."""
    w, h = struct.unpack(">HH", data[8:12])
    tw, th = -(-w // 8) * 8, -(-h // 8) * 8
    img = bytearray(tw * th * 3)

    def rgb(v):
        r, g, b = v >> 11, (v >> 5) & 63, v & 31
        return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))
    at = 32
    for ty in range(th // 8):
        for tx in range(tw // 8):
            for blk in range(4):
                c0, c1 = struct.unpack(">HH", data[at:at + 4])
                a, b = rgb(c0), rgb(c1)
                if c0 > c1:
                    pal = [a, b, tuple((x * 5 + y * 3) >> 3 for x, y in zip(a, b)),
                           tuple((x * 3 + y * 5) >> 3 for x, y in zip(a, b))]
                else:
                    pal = [a, b] + [tuple((x + y) // 2 for x, y in zip(a, b))] * 2
                for row in range(4):
                    bits = data[at + 4 + row]
                    for col in range(4):
                        x = tx * 8 + (blk % 2) * 4 + col
                        y = ty * 8 + (blk // 2) * 4 + row
                        img[(y * tw + x) * 3:(y * tw + x) * 3 + 3] = bytes(pal[(bits >> (6 - 2 * col)) & 3])
                at += 8
    if padded:
        return bytes(img)
    return b"".join(bytes(img[(y * tw) * 3:(y * tw + w) * 3]) for y in range(h))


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

    # ---- PNG decoding (each row with a different filter, as real encoders)
    w, h = 5, 7
    rgb = [((x * 50) % 256, (y * 90) % 256, (x * y * 30) % 256) for y in range(h) for x in range(w)]
    for interlace in (0, 1):
        dw, dh, rows = covers.png_decode(make_png(w, h, 2, 8, rgb, interlace=interlace))
        got = [tuple(rows[y][x * 4:x * 4 + 3]) for y in range(dh) for x in range(dw)]
        check((dw, dh) == (w, h) and got == rgb, "RGB PNG (interlace %d, filters 0-4) read back" % interlace)

    def pixels(rows, n=4):
        return [tuple(rows[y][x * 4:x * 4 + n]) for y in range(h) for x in range(w)]
    rgba = [p + ((i * 37) % 256,) for i, p in enumerate(rgb)]
    check(pixels(covers.png_decode(make_png(w, h, 6, 8, rgba))[2]) == rgba, "RGBA PNG read back")
    rgba16 = [tuple(v * 257 + 1 for v in p) for p in rgba]
    check(pixels(covers.png_decode(make_png(w, h, 6, 16, rgba16))[2]) == rgba, "16-bit RGBA PNG read back")
    for depth in (1, 2, 4):
        top = (1 << depth) - 1
        grey = [(((x + y) * 3) % (top + 1),) for y in range(h) for x in range(w)]
        got = [p[0] for p in pixels(covers.png_decode(make_png(w, h, 0, depth, grey))[2])]
        check(got == [v[0] * 255 // top for v in grey], "%d-bit grey PNG read back" % depth)
    ga16 = [(x * 10000, 65535 - y * 9000) for y in range(h) for x in range(w)]
    got = [(p[0], p[3]) for p in pixels(covers.png_decode(make_png(w, h, 4, 16, ga16))[2])]
    check(got == [(g >> 8, a >> 8) for g, a in ga16], "16-bit grey+alpha PNG read back")
    pal = bytes([10, 20, 30, 200, 100, 0, 0, 0, 255])
    idx = [((x + y) % 3,) for y in range(h) for x in range(w)]
    check(pixels(covers.png_decode(make_png(w, h, 3, 8, idx, plte=pal, trns=bytes([255, 128])))[2]) ==
          [tuple(pal[i[0] * 3:i[0] * 3 + 3]) + ((255, 128, 255)[i[0]],) for i in idx],
          "palette PNG with transparency read back")
    keyed = [(10, 20, 30) if (x + y) % 2 else (10, 20, 31) for y in range(h) for x in range(w)]
    got = [p[3] for p in pixels(covers.png_decode(make_png(w, h, 2, 8, keyed, trns=struct.pack(">3H", 10, 20, 30)))[2])]
    check(got == [0 if p == (10, 20, 30) else 255 for p in keyed], "RGB PNG with a transparent colour")
    grey16 = [(0x1234 if x % 2 else 0x1299,) for y in range(h) for x in range(w)]
    got = [p[3] for p in pixels(covers.png_decode(make_png(w, h, 0, 16, grey16, trns=struct.pack(">H", 0x1234)))[2])]
    check(got == [0 if v[0] == 0x1234 else 255 for v in grey16],
          "16-bit grey PNG: the transparent value matched on all 16 bits")
    for what, data in (("a GIF", b"GIF89a...."),
                       ("a PNG claiming 60000x60000", b"\x89PNG\r\n\x1a\n" +
                        chunk(b"IHDR", struct.pack(">IIBBBBB", 60000, 60000, 8, 2, 0, 0, 0)) +
                        chunk(b"IDAT", zlib.compress(bytes(1000))) + chunk(b"IEND", b"")),
                       ("a PNG cut short", make_png(w, h, 2, 8, rgb)[:-40] + chunk(b"IEND", b""))):
        try:
            covers.png_decode(data)
            check(False, what + " refused")
        except (ValueError, zlib.error):
            check(True, what + " refused")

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

    # ---- CMPR, read back with gx_decode (this file's own reading of the
    # GX layout, not the tool's) and the tool's decode_cmpr
    def c565(c):
        return bytes(covers.from565(covers.to565(c)))
    solid = bytes((200, 40, 90)) * (16 * 16)
    data = covers.encode_cmpr(16, 16, solid)
    check(data[:12] == b"LWCV\x01\x01\x00\x00" + struct.pack(">HH", 16, 16) and
          data[12:32] == bytes(20) and len(data) == 32 + 16 * 16 // 2, "CMPR header and size")
    check(data[32:40].hex() == "c94bc94a00000000" and
          covers.encode_block([(0, 0, 0)] * 16).hex() == "0001000055555555",
          "a flat block's bytes: c0 > c1 (four colours), black on index 1")
    check(gx_decode(data) == c565((200, 40, 90)) * 256 and covers.decode_cmpr(data)[2] == c565((200, 40, 90)) * 256,
          "a flat picture comes back exact (RGB565)")
    # Each 4x4 block of a 16x8 picture its own colour: pins the tiles' and the
    # blocks' order and the colours' byte order.
    colours = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (255, 0, 255), (0, 255, 255),
               (128, 64, 0), (0, 64, 128)]
    blocks = bytearray()
    for y in range(8):
        for x in range(16):
            blocks += bytes(colours[(y // 4) * 4 + x // 4])
    want = b"".join(c565(blocks[i:i + 3]) for i in range(0, len(blocks), 3))
    check(gx_decode(covers.encode_cmpr(16, 8, bytes(blocks))) == want, "CMPR tiles and blocks in GX's order")
    # Left two columns red, right two blue: pins the 2-bit indices' order.
    halves = b"".join(bytes((248, 0, 0) if x % 4 < 2 else (0, 0, 248)) for y in range(8) for x in range(8))
    want = b"".join(c565(halves[i:i + 3]) for i in range(0, len(halves), 3))
    check(gx_decode(covers.encode_cmpr(8, 8, halves)) == want and
          covers.decode_cmpr(covers.encode_cmpr(8, 8, halves))[2] == want,
          "a two-colour block comes back exact, its pixels in GX's order")
    grad = bytearray()
    for y in range(64):
        for x in range(64):
            grad += bytes((x * 4, y * 4, 128))
    back = gx_decode(covers.encode_cmpr(64, 64, bytes(grad)))
    mse = sum((a - b) ** 2 for a, b in zip(grad, back)) / len(grad)
    check(10 * math.log10(255 * 255 / mse) > 35, "a gradient comes back close (PSNR %.1f dB)" %
          (10 * math.log10(255 * 255 / mse)))
    # 13x10: the last column red, the last row blue, the rest green.
    edge = b"".join(bytes((255, 0, 0) if x == 12 else (0, 0, 255) if y == 9 else (0, 255, 0))
                    for y in range(10) for x in range(13))
    odd = covers.encode_cmpr(13, 10, edge)
    pad = gx_decode(odd, padded=True)

    def at(x, y):
        return pad[(y * 16 + x) * 3:(y * 16 + x) * 3 + 3]
    check(len(odd) == 32 + 16 * 16 // 2 and covers.decode_cmpr(odd)[:2] == (13, 10) and
          at(15, 0) == c565((255, 0, 0)) and at(3, 15) == c565((0, 0, 255)) and at(15, 15) == c565((255, 0, 0)),
          "a 13x10 picture padded to 16x16 with its edge pixels, its size kept")

    # ---- the consoles are the cores'
    systems = {}
    for f in sorted(os.listdir(os.path.join(REPO, "cores"))):
        if f.endswith(".mk"):
            m = re.search(r"^CORE_SYSTEM\s*[:?]?=\s*(\S+)", open(os.path.join(REPO, "cores", f)).read(), re.M)
            systems[f] = m.group(1) if m else None
    check(systems and None not in systems.values() and set(systems.values()) == set(covers.CONSOLES),
          "the tool's consoles (%s) are the cores' CORE_SYSTEM (%s)" % (sorted(covers.CONSOLES), systems))

    # ---- a run on a card
    card, cache, web, mine = (os.path.join(args.out, n) for n in ("card", "cache", "web", "mine"))
    alpha = b"ALPHA-ROM" * 100
    beta = b"BETA-ROM" * 100
    epsilon = b"EPSILON-ROM" * 100
    nes = b"NES\x1a" + bytes(12)
    write(os.path.join(card, "luwii/roms/nes/Alpha.nes"), nes + alpha)
    write(os.path.join(card, "luwii/roms/nes/._Alpha.nes"), b"Mac OS X resource fork")
    with zipfile.ZipFile(os.path.join(card, "luwii/roms/Beta.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", b"x")
        z.writestr("__MACOSX/._beta.nes", b"not this")
        z.writestr("beta.nes", nes + beta)  # the first game file: LuWii's
        z.writestr("zz-larger.nes", nes + b"another game, larger" * 200)
    write(os.path.join(card, "luwii/roms/Gamma Quest [hack].nes"), nes + b"hacked")
    write(os.path.join(card, "luwii/roms/Gamma Quest (T-Eng).nes"), nes + b"translated")
    write(os.path.join(card, "luwii/roms/Delta.nes"), nes + b"nobody knows me")
    write(os.path.join(card, "luwii/roms/Omega Saga.nes"), nes + b"short name")
    write(os.path.join(card, "luwii/roms/Theta Wars.nes"), nes + b"two starts")
    write(os.path.join(card, "luwii/roms/Lost.nes"), b"lost")
    write(os.path.join(card, "luwii/roms/Zeta.nes"), b"zeta")
    write(os.path.join(card, "mygb/Epsilon.gb"), epsilon)
    write(os.path.join(card, "luwii/settings.cfg"), b"achievements=on\n ROMS.GB = sd:/mygb/ \n")
    own_png = rgb_png(4, 4, lambda x, y: (1, 2, 3))
    write(os.path.join(card, "luwii/covers/nes/Zeta.png"), own_png)
    write(os.path.join(mine, "Epsilon.png"), rgb_png(30, 40, lambda x, y: (0, 200, 0)))
    write(os.path.join(mine, "Kappa.png"), rgb_png(20, 20, lambda x, y: (0, 100, 0)))
    write(os.path.join(card, "luwii/roms/Eta.nes"), b"eta")
    write(os.path.join(card, "luwii/covers/nes/Eta.png"),
          make_png(2, 2, 3, 8, [(0,)] * 4, plte=bytes(3)))

    nes_dat = (dat_entry("Alpha Game (USA)", "Alpha Game (USA).nes", alpha) +
               dat_entry("Beta Game (USA)", "Beta Game (USA).nes", beta) +
               dat_entry("Gamma Quest (Japan)", "Gamma Quest (Japan).nes", b"j") +
               dat_entry("Gamma Quest (USA)", "Gamma Quest (USA).nes", b"u") +
               dat_entry("Omega Saga - The Long Name (USA)", "o.nes", b"o") +
               dat_entry("Theta Wars One (USA)", "t1.nes", b"t1") +
               dat_entry("Theta Wars Two (USA)", "t2.nes", b"t2") +
               dat_entry("Lost Game (USA)", "l.nes", b"lost") +
               dat_entry("Zeta Force (USA)", "z.nes", b"zeta") +
               dat_entry("Fine (USA)", "f.nes", b"fine") +
               dat_entry("Broken (USA)", "b.nes", b"broken") +
               dat_entry("Stale (USA)", "s.nes", b"stale"))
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
    write(os.path.join(thumbs, "Zeta Force (USA).png"), rgb_png(8, 8, lambda x, y: (9, 9, 9)))
    write(os.path.join(thumbs, "Fine (USA).png"), rgb_png(8, 8, lambda x, y: (1, 1, 1)))
    write(os.path.join(thumbs, "Broken (USA).png"), rgb_png(8, 8, lambda x, y: (1, 1, 1))[:-12])  # no IEND
    write(os.path.join(thumbs, "Stale (USA).png"), rgb_png(8, 8, lambda x, y: (1, 1, 1)))
    server = Server(web)

    def run(*extra, on=card, keep=cache):
        r = subprocess.run([sys.executable, TOOL, on, "--cache", keep,
                            "--database-url", server.url + "/db", "--thumbnails-url", server.url + "/thumbs",
                            "--jobs", "2"] + list(extra), capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    covers_dir = os.path.join(card, "luwii", "covers")

    def cover(console, name, on=card):
        p = os.path.join(on, "luwii", "covers", console, name)
        return open(p, "rb").read() if os.path.exists(p) else None

    code, out = run("--dry-run", "--from", mine)
    check(code == 0 and not os.path.exists(os.path.join(covers_dir, "nes", "Alpha.cmp")) and
          "would make" in out, "--dry-run writes nothing on the card")
    code, out = run("--from", mine)
    print(out, end="")
    a = cover("nes", "Alpha.cmp")
    check(a is not None and covers.decode_cmpr(a)[:2] == (168, 240) and
          covers.decode_cmpr(a)[2][:3] == c565((200, 0, 0)),
          "a .nes with its header named by CRC: its cover downloaded, shrunk to 168x240")
    check(cover("nes", "._Alpha.cmp") is None and "._Alpha" not in out, "a hidden file (._Alpha.nes) is no game")
    b = cover("nes", "Beta.cmp")
    check(b is not None and covers.decode_cmpr(b)[:2] == (100, 140),
          "a headered .nes in a .zip (its first game file) named by CRC, its cover through a libretro-thumbnails link")
    g, t = cover("nes", "Gamma Quest [hack].cmp"), cover("nes", "Gamma Quest (T-Eng).cmp")
    check(g is not None and t is not None and "matched by name to \"Gamma Quest (USA)\"" in out,
          "two hacks matched by file name to the USA release, both made from one download")
    e = cover("gb", "Epsilon.cmp")
    check(e is not None and covers.decode_cmpr(e)[:2] == (30, 40),
          "a game in the folder set in settings.cfg, its cover from a --from folder (named after the ROM)")
    check(cover("nes", "Delta.cmp") is None and "nes/Delta: not identified" in out,
          "a game nobody knows: no cover, said")
    check(cover("nes", "Lost.cmp") is None and "nes/Lost: no cover for \"Lost Game (USA)\"" in out,
          "a game with no picture anywhere: said")
    check(cover("nes", "Zeta.png") == own_png and cover("nes", "Zeta.cmp") is None,
          "the player's own .png left alone, no .cmp made though a picture exists")
    check(cover("nes", "Omega Saga.cmp") is not None and
          "matched by name to \"Omega Saga - The Long Name (USA)\"" in out,
          "a name that starts only one title matched to it")
    check(cover("nes", "Theta Wars.cmp") is None and "nes/Theta Wars: not identified" in out,
          "a name that starts two titles not guessed")
    check("luwii/covers/nes/Eta.png: LuWii cannot read it (only 8-bit RGB or RGBA" in out and
          "Zeta.png: LuWii" not in out, "a player's .png the Wii cannot read: said")
    check(code == 0 and "covers made: 6" in out and "already there: 2" in out and
          "not identified: 2" in out and "no cover found: 1" in out and "Traceback" not in out, "run summary")
    check(not [n for n in os.listdir(os.path.join(covers_dir, "nes")) if n.endswith(".tmp")],
          "no .tmp left")

    asked = len(server.requests)
    mtime = os.path.getmtime(os.path.join(covers_dir, "nes", "Alpha.cmp"))
    code, out = run("--from", mine)
    check(code == 0 and "covers made: 0" in out and "already there: 8" in out and
          os.path.getmtime(os.path.join(covers_dir, "nes", "Alpha.cmp")) == mtime,
          "a second run makes nothing")
    check(len(server.requests) == asked, "a second run downloads nothing, a missing picture included (%s)" %
          server.requests[asked:])
    asked = len(server.requests)

    os.remove(os.path.join(covers_dir, "nes", "Alpha.cmp"))
    code, out = run("--offline", keep=os.path.join(args.out, "empty-cache"))
    check(len(server.requests) == asked and cover("nes", "Alpha.cmp") is None and
          "list not kept (--offline)" in out, "--offline with nothing kept downloads nothing, says so")
    code, out = run("--offline")
    check(cover("nes", "Alpha.cmp") is not None and len(server.requests) == asked,
          "--offline uses what an earlier run kept")

    os.utime(os.path.join(covers_dir, "nes", "Beta.cmp"), (1, 1))
    code, out = run("--replace", "--from", mine)
    check(os.path.getmtime(os.path.join(covers_dir, "nes", "Beta.cmp")) != 1 and
          cover("nes", "Zeta.png") == own_png and cover("nes", "Zeta.cmp") is None,
          "--replace makes the .cmp again, keeps the .png and makes none beside it")

    code, out = run("--console", "gb", "--console", "gb")
    check(code == 0 and "nes:" not in out and out.count("gb: 1 games") == 1,
          "--console gb looks at the Game Boy only, once")
    r = subprocess.run([sys.executable, TOOL, os.path.join(args.out, "nowhere")], capture_output=True, text=True)
    check(r.returncode == 2 and "no luwii folder" in r.stderr, "a folder without luwii/ refused")
    write(os.path.join(card, "luwii/settings.cfg"), b"roms.nes=usb:/games\nroms.gb=usb:/gb\n")
    code, out = run("--offline", "--console", "nes")
    check("roms.nes=usb:/games: not on this card" in out, "a usb:/ folder without --usb: said, skipped")
    usb = os.path.join(args.out, "usb")
    write(os.path.join(usb, "gb", "Kappa.gbc"), b"kappa")
    code, out = run("--offline", "--console", "gb", "--usb", usb, "--from", mine)
    check(cover("gb", "Kappa.cmp") is not None, "a usb:/ folder read with --usb")

    # ---- what goes wrong stays with its game
    bad = os.path.join(args.out, "bad-card")
    bad_cache = os.path.join(args.out, "bad-cache")
    write(os.path.join(bad, "luwii/roms/nes/Fine.nes"), b"fine")
    write(os.path.join(bad, "luwii/roms/nes/Broken.nes"), b"broken")
    write(os.path.join(bad, "luwii/roms/nes/Stale.nes"), b"stale")
    rom = nes + bytes(range(256)) * 40
    with zipfile.ZipFile(os.path.join(bad, "luwii/roms/nes/Corrupt.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("corrupt.nes", rom)
    zdata = bytearray(open(os.path.join(bad, "luwii/roms/nes/Corrupt.zip"), "rb").read())
    start = 30 + len("corrupt.nes")
    zdata[start + 8:start + 40] = b"\xff" * 32  # the deflate stream, broken
    write(os.path.join(bad, "luwii/roms/nes/Corrupt.zip"), bytes(zdata))
    stale = os.path.join(bad_cache, "thumbnails", NES_DB, "Stale (USA).png")
    write(stale, b"\x89PNG\r\n\x1a\n" + b"not a picture")
    code, out = run("--console", "nes", on=bad, keep=bad_cache)
    check(code == 1 and "Traceback" not in out and cover("nes", "Fine.cmp", on=bad) is not None,
          "a broken zip, a picture cut short, a bad picture kept: those games fail, the others are made")
    check("Corrupt.zip/corrupt.nes: cannot be read" in out and "Broken: download failed" in out and
          "Stale: picture not read" in out, "each failure said")
    check(not os.path.exists(os.path.join(bad_cache, "thumbnails", NES_DB, "Broken (USA).png")) and
          not os.path.exists(stale), "a picture cut short not kept, a bad one kept thrown away")
    code, out = run("--console", "nes", on=bad, keep=bad_cache)
    check(cover("nes", "Stale.cmp", on=bad) is not None, "the next run downloads the bad picture again")

    server.httpd.shutdown()
    print("%d passed, %d failed" % (passed, len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
