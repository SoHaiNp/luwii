#!/usr/bin/env python3
"""Put box art on a LuWii SD card (#128): run on a computer, with the card
(or a copy of it) at hand. LuWii itself only reads the files this makes.

For each game LuWii lists (luwii/roms/<console>/, or the folder set by
roms.<console> in luwii/settings.cfg, and luwii/roms/ itself), it:

  1. names the game: the CRC32 of the ROM (inside a .zip too; an iNES or
     fwNES header dropped as well) looked up in libretro-database's
     No-Intro lists; failing that, the file's name matched to a No-Intro
     title (a translation or a hack keeps its original's cover);
  2. finds its box art: first in the folders given with --from (RetroArch's
     thumbnails, or a folder of PNGs named after the ROMs), then in
     libretro-thumbnails, downloaded (not with --offline);
  3. writes luwii/covers/<console>/<ROM file name without its extension>.cmp,
     a CMPR texture the Wii draws as it is (docs/covers.md).

A cover already there is left alone: a .cmp this made (unless --replace) and
any .png, which is the player's own and which LuWii shows first. Nothing is
written on the card with --dry-run. Downloads (lists, pictures, and which
pictures do not exist) are kept in --cache for 30 days, so a second run
fetches only what is new. Downloading sends the titles of the games to
GitHub (raw.githubusercontent.com), as the pictures' addresses.

Python 3.8 or later, standard library only.

    tools/covers.py /media/me/WII [--from DIR]... [--offline] [--usb DIR]
                    [--console nes]... [--replace] [--dry-run] [--jobs N]
"""
import argparse
import binascii
import concurrent.futures
import http.client
import os
import re
import struct
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib

# The consoles LuWii plays: CORE_SYSTEM (cores/<core>.mk), the extensions its
# core takes, and the libretro-database lists its games are in (the first
# list whose name is found gives the thumbnails repository).
CONSOLES = {
    "gb": {"extensions": ("gb", "gbc", "dmg"),
           "databases": ("Nintendo - Game Boy", "Nintendo - Game Boy Color")},
    "nes": {"extensions": ("nes", "fds", "unf", "unif"),
            "databases": ("Nintendo - Nintendo Entertainment System",
                          "Nintendo - Family Computer Disk System")},
}
DATABASE_URL = "https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro"
THUMBNAILS_URL = "https://raw.githubusercontent.com/libretro-thumbnails"
USER_AGENT = "LuWii-covers/1 (+https://github.com/SoHaiNp/luwii)"

# The cover's box on the screen: the carousel's middle cover (#16). Larger
# pictures are shrunk to fit it (aspect kept); smaller ones stay as they are.
BOX_W, BOX_H = 168, 240
# A picture larger than this is refused before it is decoded (a PNG's header
# can claim any size: the pictures come from the internet).
MAX_SIDE, MAX_PIXELS = 16384, 40_000_000
# Downloads are kept this long; a picture found missing is asked again after it.
CACHE_DAYS = 30
PANEL = (0x1A, 0x0A, 0x06)  # behind a transparent picture: the screens' colour

# File: a 32-byte header, then the picture as GX_TF_CMPR tiles (8x8 texels,
# four 4x4 DXT1-like blocks each) for its size rounded up to 8.
MAGIC = b"LWCV"
FORMAT_VERSION = 1
FORMAT_CMPR = 1
HEADER = 32

REGION_ORDER = ("(USA)", "(USA, Europe)", "(World)", "(Europe)", "(Japan, USA)", "(USA, Japan)",
                "(Japan)")


# ---- PNG, read --------------------------------------------------------------

def png_decode(data):
    """(width, height, rows of (r, g, b, a) bytes, 4 per pixel) for any
    standard PNG: grey, RGB, palette, with alpha or not, 1 to 16 bits,
    interlaced or not. Raises ValueError on anything else."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, plte, trns, ihdr = 8, [], None, None, None
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            plte = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    if not ihdr:
        raise ValueError("no IHDR")
    w, h, depth, ctype, comp, filt, interlace = ihdr
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if not channels or comp or filt or interlace > 1 or depth not in (1, 2, 4, 8, 16) or not w or not h:
        raise ValueError("unsupported PNG (type %d, depth %d)" % (ctype, depth))
    if ctype == 3 and not plte:
        raise ValueError("palette PNG without a palette")
    if w > MAX_SIDE or h > MAX_SIDE or w * h > MAX_PIXELS:
        raise ValueError("picture too large (%dx%d)" % (w, h))
    bits = channels * depth
    passes = ([(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2),
               (0, 1, 1, 2)] if interlace else [(0, 0, 1, 1)])
    need = 0
    for x0, y0, dx, dy in passes:
        pw, ph = (w - x0 + dx - 1) // dx, (h - y0 + dy - 1) // dy
        if pw > 0 and ph > 0:
            need += ph * (1 + (pw * bits + 7) // 8)
    raw = zlib.decompressobj().decompress(b"".join(idat), need)  # no more than the picture holds
    if len(raw) < need:
        raise ValueError("PNG data cut short")
    out = [bytearray(w * 4) for _ in range(h)]
    at = 0
    for x0, y0, dx, dy in passes:
        pw, ph = (w - x0 + dx - 1) // dx, (h - y0 + dy - 1) // dy
        if pw <= 0 or ph <= 0:
            continue
        stride, bpp = (pw * bits + 7) // 8, max(1, bits // 8)
        prev = bytearray(stride)
        for py in range(ph):
            ft = raw[at]
            line = bytearray(raw[at + 1:at + 1 + stride])
            at += 1 + stride
            if len(line) != stride:
                raise ValueError("PNG data cut short")
            unfilter(line, prev, ft, bpp)
            prev = line
            put_row(out[y0 + py * dy], line, pw, x0, dx, ctype, depth, plte, trns)
    return w, h, out


def unfilter(line, prev, ft, bpp):
    n = len(line)
    if ft == 1:
        for i in range(bpp, n):
            line[i] = (line[i] + line[i - bpp]) & 255
    elif ft == 2:
        for i in range(n):
            line[i] = (line[i] + prev[i]) & 255
    elif ft == 3:
        for i in range(n):
            a = line[i - bpp] if i >= bpp else 0
            line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
    elif ft == 4:
        for i in range(n):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    elif ft:
        raise ValueError("bad PNG filter %d" % ft)


def put_row(row, line, pw, x0, dx, ctype, depth, plte, trns):
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    if depth == 16:
        samples = struct.unpack(">%dH" % (len(line) // 2), line)
    elif depth == 8:
        samples = line
    else:
        mask = (1 << depth) - 1
        samples = [(byte >> (8 - depth - k)) & mask for byte in line for k in range(0, 8, depth)]
    # To 8 bits: 16-bit samples keep their high byte, small ones are scaled.
    shift = 8 if depth == 16 else 0
    scale = 255 // ((1 << depth) - 1) if depth < 8 else 1
    key = None  # tRNS for grey and RGB: the one sample value that is transparent
    if trns and ctype in (0, 2):
        key = struct.unpack(">%dH" % (len(trns) // 2), trns[:len(trns) // 2 * 2])
    for x in range(pw):
        s = tuple(samples[x * channels:(x + 1) * channels])
        if ctype == 3:
            i = s[0]
            r, g, b = plte[i * 3:i * 3 + 3] if i * 3 + 3 <= len(plte) else (0, 0, 0)
            a = trns[i] if trns and i < len(trns) else 255
        elif ctype in (0, 4):
            r = g = b = (s[0] >> shift) * scale
            a = (s[1] >> shift) * scale if ctype == 4 else 255
            if key and s[:1] == key[:1]:
                a = 0
        else:
            r, g, b = ((v >> shift) * scale for v in s[:3])
            a = (s[3] >> shift) * scale if ctype == 6 else 255
            if key and s[:3] == key[:3]:
                a = 0
        o = (x0 + x * dx) * 4
        row[o:o + 4] = bytes((r, g, b, a))


# ---- the picture made to fit, as CMPR ----------------------------------------

def flatten(w, h, rows):
    """RGBA rows onto the panel colour: one bytearray of RGB, w*h*3."""
    out = bytearray(w * h * 3)
    o = 0
    for row in rows:
        for i in range(0, w * 4, 4):
            a = row[i + 3]
            for k in range(3):
                out[o + k] = (row[i + k] * a + PANEL[k] * (255 - a) + 127) // 255
            o += 3
    return out


def weights(src, dst):
    """For each of dst output samples, [(source index, weight)] averaging the
    source span it covers (area resampling)."""
    scale = src / dst
    table = []
    for i in range(dst):
        a, b = i * scale, (i + 1) * scale
        taps, j = [], int(a)
        while j < b and j < src:
            cover = min(b, j + 1) - max(a, j)
            if cover > 0:
                taps.append((j, cover / scale))
            j += 1
        table.append(taps)
    return table


def fit(w, h, rgb, box_w=BOX_W, box_h=BOX_H):
    """(w', h', rgb') no larger than the box, aspect kept; shrunk by area
    averaging, never enlarged."""
    k = min(box_w / w, box_h / h, 1.0)
    nw, nh = max(1, round(w * k)), max(1, round(h * k))
    if (nw, nh) == (w, h):
        return w, h, rgb
    wx, wy = weights(w, nw), weights(h, nh)
    mid = [0.0] * (nw * h * 3)
    for y in range(h):
        base = y * w * 3
        for x, taps in enumerate(wx):
            r = g = b = 0.0
            for j, f in taps:
                p = base + j * 3
                r += rgb[p] * f
                g += rgb[p + 1] * f
                b += rgb[p + 2] * f
            o = (y * nw + x) * 3
            mid[o], mid[o + 1], mid[o + 2] = r, g, b
    out = bytearray(nw * nh * 3)
    for y, taps in enumerate(wy):
        for x in range(nw):
            r = g = b = 0.0
            for j, f in taps:
                p = (j * nw + x) * 3
                r += mid[p] * f
                g += mid[p + 1] * f
                b += mid[p + 2] * f
            o = (y * nw + x) * 3
            out[o] = min(255, int(r + 0.5))
            out[o + 1] = min(255, int(g + 0.5))
            out[o + 2] = min(255, int(b + 0.5))
    return nw, nh, out


def to565(c):
    r, g, b = (min(255, max(0, int(v + 0.5))) for v in c)
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def from565(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def palette(c0, c1):
    """The block's four colours as the Wii's GPU makes them: with c0 > c1,
    5/8 and 3/8 of the way (not DXT1's 1/3: Dolphin's DXTBlend, from tests
    on the hardware); otherwise the average, and index 3 transparent (shown
    here as the average: the tool never writes that mode)."""
    a, b = from565(c0), from565(c1)
    if c0 > c1:
        return [a, b, tuple((5 * x + 3 * y) >> 3 for x, y in zip(a, b)),
                tuple((3 * x + 5 * y) >> 3 for x, y in zip(a, b))]
    mid = tuple((x + y) // 2 for x, y in zip(a, b))
    return [a, b, mid, mid]


WEIGHT = (3, 4, 2)  # the eye's weights for R, G, B in the error


def error(p, q):
    return sum(WEIGHT[k] * (p[k] - q[k]) ** 2 for k in range(3))


def encode_block(px):
    """Sixteen (r, g, b) as one CMPR block: 8 bytes. Endpoints from the
    colours' main axis, then refined by least squares on the assignment;
    always the four-colour mode (no transparency)."""
    first = px[0]
    if all(p == first for p in px):
        c = to565(first)
        # c0 > c1 for the four-colour mode: c0 itself, or for black (0)
        # 1 and 0 with every pixel on index 1.
        return struct.pack(">HH", c, c - 1) + b"\x00" * 4 if c else struct.pack(">HH", 1, 0) + b"\x55" * 4
    mean = [sum(p[k] for p in px) / 16 for k in range(3)]
    d = [[p[k] - mean[k] for k in range(3)] for p in px]
    cov = [[sum(v[i] * v[j] for v in d) for j in range(3)] for i in range(3)]
    # The main axis by power iteration, from the colour farthest from the
    # mean (a start orthogonal to the axis would collapse to nothing).
    axis = max(d, key=lambda v: v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    for _ in range(8):
        n = [sum(cov[i][j] * axis[j] for j in range(3)) for i in range(3)]
        m = max(abs(x) for x in n) or 1.0
        axis = [x / m for x in n]
    proj = [sum(v[k] * axis[k] for k in range(3)) for v in d]
    lo, hi = min(proj), max(proj)
    norm = sum(a * a for a in axis) or 1.0
    ea = [mean[k] + axis[k] * hi / norm for k in range(3)]
    eb = [mean[k] + axis[k] * lo / norm for k in range(3)]
    best = None
    for _ in range(3):
        c0, c1 = to565(ea), to565(eb)
        if c0 < c1:
            c0, c1 = c1, c0
        if c0 == c1:
            c1 = c0 - 1 if c0 else 0
            if c0 == 0:
                c0 = 1
        pal = palette(c0, c1)
        idx = [min(range(4), key=lambda j: error(p, pal[j])) for p in px]
        err = sum(error(p, pal[i]) for p, i in zip(px, idx))
        if best is None or err < best[0]:
            best = (err, c0, c1, idx)
        # Least squares: each pixel is t*A + (1-t)*B, t by its index.
        tt = {0: 1.0, 1: 0.0, 2: 5 / 8, 3: 3 / 8}
        s_aa = sum(tt[i] ** 2 for i in idx)
        s_bb = sum((1 - tt[i]) ** 2 for i in idx)
        s_ab = sum(tt[i] * (1 - tt[i]) for i in idx)
        det = s_aa * s_bb - s_ab * s_ab
        if abs(det) < 1e-9:
            break
        ea, eb = [], []
        for k in range(3):
            s_a = sum(tt[i] * p[k] for p, i in zip(px, idx))
            s_b = sum((1 - tt[i]) * p[k] for p, i in zip(px, idx))
            ea.append((s_bb * s_a - s_ab * s_b) / det)
            eb.append((s_aa * s_b - s_ab * s_a) / det)
    _, c0, c1, idx = best
    rows = bytes(idx[y * 4] << 6 | idx[y * 4 + 1] << 4 | idx[y * 4 + 2] << 2 | idx[y * 4 + 3]
                 for y in range(4))
    return struct.pack(">HH", c0, c1) + rows


def encode_cmpr(w, h, rgb):
    """The cover file's bytes: header, then CMPR tiles for w x h rounded up
    to 8 (the edge pixels repeated into the padding)."""
    tw, th = (w + 7) // 8 * 8, (h + 7) // 8 * 8
    out = bytearray(MAGIC + bytes((FORMAT_VERSION, FORMAT_CMPR, 0, 0)) + struct.pack(">HH", w, h))
    out += bytes(HEADER - len(out))
    for ty in range(0, th, 8):
        for tx in range(0, tw, 8):
            for sub in range(4):
                sx, sy = tx + (sub & 1) * 4, ty + (sub >> 1) * 4
                px = []
                for y in range(4):
                    yy = min(sy + y, h - 1)
                    for x in range(4):
                        o = (yy * w + min(sx + x, w - 1)) * 3
                        px.append((rgb[o], rgb[o + 1], rgb[o + 2]))
                out += encode_block(px)
    return bytes(out)


def decode_cmpr(data):
    """(w, h, rgb) back from a cover file: for the tests and for checking."""
    if data[:4] != MAGIC or data[4] != FORMAT_VERSION or data[5] != FORMAT_CMPR:
        raise ValueError("not a LuWii CMPR cover")
    w, h = struct.unpack(">HH", data[8:12])
    tw, th = (w + 7) // 8 * 8, (h + 7) // 8 * 8
    if len(data) != HEADER + tw * th // 2:
        raise ValueError("cover file of the wrong size")
    rgb = bytearray(w * h * 3)
    at = HEADER
    for ty in range(0, th, 8):
        for tx in range(0, tw, 8):
            for sub in range(4):
                c0, c1 = struct.unpack(">HH", data[at:at + 4])
                pal = palette(c0, c1)
                for y in range(4):
                    bits = data[at + 4 + y]
                    for x in range(4):
                        px, py = tx + (sub & 1) * 4 + x, ty + (sub >> 1) * 4 + y
                        if px < w and py < h:
                            o = (py * w + px) * 3
                            rgb[o:o + 3] = bytes(pal[(bits >> (6 - 2 * x)) & 3])
                at += 8
    return w, h, rgb


def make_cover(png_bytes):
    """A picture file's bytes to a cover file's bytes (in a worker process)."""
    w, h, rows = png_decode(png_bytes)
    nw, nh, rgb = fit(w, h, flatten(w, h, rows))
    return encode_cmpr(nw, nh, rgb), (w, h), (nw, nh)


# ---- games on the card --------------------------------------------------------

class Game:
    def __init__(self, console, name, path, member=None):
        self.console, self.name, self.path, self.member = console, name, path, member

    def where(self):
        return self.path + ("/" + self.member if self.member else "")


def settings_folders(card, sd, usb, warn):
    """{console: folder} from luwii/settings.cfg's roms.<console>= lines
    (read as LuWii reads them), as paths on this computer."""
    out = {}
    path = os.path.join(card, "luwii", "settings.cfg")
    try:
        text = open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        return out
    for line in text.splitlines():
        m = re.match(r"\s*roms\.([A-Za-z0-9]{1,15})\s*=\s*(.*?)\s*$", line, re.I)
        if not m:
            continue
        system, value = m.group(1).lower(), m.group(2)
        while len(value) > 1 and value.endswith("/") and value[-2] != ":":
            value = value[:-1]
        if not value:
            out.pop(system, None)
            continue
        dev, sep, rest = value.partition(":/")
        rest = rest.lstrip("/")
        root = {"sd": sd or card, "usb": usb}.get(dev.lower()) if sep else None
        if root:
            out[system] = os.path.join(root, *rest.split("/"))
        else:
            warn("roms.%s=%s: not on this card (give --sd or --usb for that device's root): skipped"
                 % (system, value))
            out[system] = None
    return out


def rom_member(path, extensions):
    """In a .zip: the game LuWii plays (src/core/zip.h): the first file, in
    the zip's order, with one of the extensions; not a folder, not a hidden
    file, nothing under __MACOSX/. None if there is none."""
    try:
        with zipfile.ZipFile(path) as z:
            for info in z.infolist():
                base = info.filename.rsplit("/", 1)[-1]
                if (info.is_dir() or not base or base.startswith(".") or "." not in base or
                        info.filename.startswith("__MACOSX/")):
                    continue
                if base.rsplit(".", 1)[1].lower() in extensions:
                    return info.filename
            return None
    except (OSError, zipfile.BadZipFile, ValueError, RuntimeError, NotImplementedError):
        return None


def find_games(card, consoles, sd, usb, warn):
    """[Game] per console, as LuWii lists them: the console's folder first,
    then luwii/roms (a name in both counts once, from the console's)."""
    configured = settings_folders(card, sd, usb, warn)
    flat = os.path.join(card, "luwii", "roms")
    games = {c: [] for c in consoles}
    for console in consoles:
        ext = CONSOLES[console]["extensions"]
        seen = set()
        own = configured.get(console, os.path.join(flat, console))
        for folder in (own, flat):
            if not folder or not os.path.isdir(folder):
                continue
            for entry in sorted(os.listdir(folder), key=str.lower):
                path = os.path.join(folder, entry)
                # Hidden files (macOS's "._Game.nes") are no games, as for LuWii.
                if entry.startswith(".") or "." not in entry or not os.path.isfile(path):
                    continue
                stem, dot_ext = entry.rsplit(".", 1)
                dot_ext = dot_ext.lower()
                member = None
                if dot_ext == "zip":
                    member = rom_member(path, ext)
                    if not member:
                        continue
                elif dot_ext not in ext:
                    continue
                if stem.lower() in seen:
                    continue
                seen.add(stem.lower())
                games[console].append(Game(console, stem, path, member))
    return games


def crcs(game):
    """The ROM's CRC32s to look up: whole, and without an iNES or fwNES
    header (No-Intro lists the NES both ways, FDS without)."""
    if game.member:
        with zipfile.ZipFile(game.path) as z:
            info = z.getinfo(game.member)
            out = ["%08X" % info.CRC]
            with z.open(info) as f:
                head = f.read(16)
                if head[:4] in (b"NES\x1a", b"FDS\x1a"):
                    out.append("%08X" % (binascii.crc32(f.read()) & 0xFFFFFFFF))
            return out
    with open(game.path, "rb") as f:
        data = f.read()
    out = ["%08X" % (binascii.crc32(data) & 0xFFFFFFFF)]
    if data[:4] in (b"NES\x1a", b"FDS\x1a"):
        out.append("%08X" % (binascii.crc32(data[16:]) & 0xFFFFFFFF))
    return out


# ---- No-Intro names -------------------------------------------------------------

def norm_title(name):
    """A name for matching: no (tags) or [tags], no leading article,
    letters and digits only, lower case."""
    s = re.sub(r"[\(\[][^\)\]]*[\)\]]", "", name)
    # "Adventures of Dino Riki, The" and "The Adventures..." as "Adventures...".
    s = re.sub(r",\s*(The|A|An)\b", "", s.strip(), flags=re.I)
    s = re.sub(r"^(The|A|An)\s+", "", s, flags=re.I)
    s = s.replace("&", "and")
    return re.sub(r"[^a-z0-9]", "", s.lower())


def rank(entry):
    """The plainest release first: no beta, demo or unlicensed copy, a
    preferred region, then the fewest tags ("(USA)" before "(USA)
    (Retro-Bit Generations)")."""
    name = entry[1]
    odd = any(t in name for t in ("(Beta", "(Proto", "(Demo", "(Sample", "(Pirate", "(Unl"))
    region = next((i for i, r in enumerate(REGION_ORDER) if r in name), len(REGION_ORDER))
    return (odd, region, name.count("("), name)


class Database:
    """libretro-database's No-Intro lists for one console: CRC to titles,
    and plain titles to titles, for the fallback by file name."""

    def __init__(self):
        self.by_crc, self.by_title = {}, {}

    def add(self, database, text):
        for m in re.finditer(r'game \(\s*name "((?:[^"\\]|\\.)*)"(.*?)\n\)', text, re.S):
            entry = (database, re.sub(r"\\(.)", r"\1", m.group(1)))
            for crc in re.findall(r"\bcrc ([0-9A-Fa-f]{8})\b", m.group(2)):
                bucket = self.by_crc.setdefault(crc.upper(), [])
                if entry not in bucket:
                    bucket.append(entry)
            bucket = self.by_title.setdefault(norm_title(entry[1]), [])
            if entry not in bucket:
                bucket.append(entry)

    def lookup(self, game, crc_list):
        """([(list, title)] best first, "crc" or "name"), or ([], None). By
        CRC: the titles with it, then the other releases of the same game
        (a cover may exist only for one of them)."""
        for c in crc_list:
            if c in self.by_crc:
                found = sorted(self.by_crc[c], key=rank)
                more = []
                for entry in found:
                    more += [e for e in self.by_title.get(norm_title(entry[1]), [])
                             if e not in found and e not in more]
                return found + sorted(more, key=rank), "crc"
        key = norm_title(game.name)
        found = self.by_title.get(key)
        if found:
            return sorted(found, key=rank), "name"
        # "Captain Planet" for "Captain Planet and the Planeteers": a title
        # that starts with the name, if only one game does.
        if len(key) >= 6:
            starts = [t for t in self.by_title if t.startswith(key)]
            if len(starts) == 1:
                return sorted(self.by_title[starts[0]], key=rank), "name"
        return [], None


def thumbnail_name(name):
    """libretro-thumbnails' file name for a title."""
    return re.sub(r'[&*/:`<>?\\|"]', "_", name)


# ---- fetching ----------------------------------------------------------------------

_locks, _locks_lock = {}, threading.Lock()


def whole_png(data):
    """A downloaded picture is kept only whole: PNG signature to IEND."""
    return data[:8] == b"\x89PNG\r\n\x1a\n" and b"IEND" in data[-16:]


def fetch(url, cache_path, offline, check=None):
    """The bytes at url, kept in cache_path for CACHE_DAYS; None if it does
    not exist (404, remembered as cache_path + ".none" for as long) or offline
    without a copy. check(data) refuses a partial answer. A list older than
    that is fetched again, the old copy used if that fails. Raises OSError
    on any other failure. One download per path at a time: two games may
    want the same picture."""
    with _locks_lock:
        lock = _locks.setdefault(cache_path, threading.Lock())
    with lock:
        fresh = time.time() - CACHE_DAYS * 86400
        for path, value in ((cache_path, True), (cache_path + ".none", None)):
            if os.path.exists(path) and (offline or os.path.getmtime(path) > fresh):
                if value is None:
                    return None
                with open(path, "rb") as f:
                    return f.read()
        if offline:
            return None
        try:
            req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
            try:
                with urllib.request.urlopen(req, timeout=60) as r:
                    data = r.read()
                    size = r.headers.get("Content-Length")
                if size is not None and size.isdigit() and int(size) != len(data):
                    raise OSError("cut short: %d of %s bytes" % (len(data), size))
                if check and not check(data):
                    raise OSError("not a whole picture")
            except urllib.error.HTTPError as e:
                if e.code != 404:
                    raise
                data = None
            except http.client.HTTPException as e:
                raise OSError("%s: %s" % (type(e).__name__, e))
        except OSError:
            if os.path.exists(cache_path):  # an old copy is better than none
                with open(cache_path, "rb") as f:
                    return f.read()
            raise
        folder = os.path.dirname(cache_path)
        os.makedirs(folder, exist_ok=True)
        target = cache_path if data is not None else cache_path + ".none"
        fd, tmp = tempfile.mkstemp(dir=folder, suffix=".tmp")
        with os.fdopen(fd, "wb") as f:
            f.write(data or b"")
        os.replace(tmp, target)
        if data is not None and os.path.exists(cache_path + ".none"):
            os.remove(cache_path + ".none")
        return data


def wii_png_problem(path):
    """Why LuWii's PNG reader (src/core/png.c) refuses this file, or None:
    it reads 8-bit RGB or RGBA, not interlaced, at most 2048 a side."""
    try:
        with open(path, "rb") as f:
            head = f.read(29)
    except OSError as e:
        return str(e)
    if head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return "not a PNG"
    w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", head[16:29])
    if w > 2048 or h > 2048:
        return "%dx%d: at most 2048 a side" % (w, h)
    if depth != 8 or ctype not in (2, 6):
        return "only 8-bit RGB or RGBA; save it as such"
    if interlace:
        return "interlaced"
    return None


def local_cover(dirs, candidates, stem):
    """A picture for the game in the --from folders: RetroArch's layout, a
    flat folder of titles, or one named after the ROM. (path, title)."""
    names = []
    for database, title in candidates:
        t = thumbnail_name(title)
        names += [(os.path.join(database, "Named_Boxarts", t + ".png"), title),
                  (os.path.join("Named_Boxarts", t + ".png"), title), (t + ".png", title)]
    names.append((stem + ".png", None))
    for d in dirs:
        for n, title in names:
            p = os.path.join(d, n)
            if os.path.isfile(p):
                return p, title
    return None, None


# ---- the run ----------------------------------------------------------------------

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("card", help="the SD card's root (the folder holding luwii/)")
    ap.add_argument("--from", dest="sources", action="append", default=[], metavar="DIR",
                    help="a folder of covers to use before downloading (repeatable)")
    ap.add_argument("--offline", action="store_true", help="download nothing")
    ap.add_argument("--sd", metavar="DIR",
                    help="the SD card's root, for sd:/ folders in settings.cfg (default: CARD)")
    ap.add_argument("--usb", metavar="DIR", help="the USB drive's root, for usb:/ folders")
    ap.add_argument("--console", action="append", choices=sorted(CONSOLES),
                    help="only this console (repeatable; default: all)")
    ap.add_argument("--replace", action="store_true",
                    help="make again the .cmp covers already there (a .png is never touched)")
    ap.add_argument("--dry-run", action="store_true",
                    help="say what would be done, write nothing on the card")
    ap.add_argument("--cache", default=os.path.join(os.path.expanduser("~"), ".cache", "luwii-covers"),
                    help="where downloads are kept (default: %(default)s)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2, help="pictures made at once")
    ap.add_argument("--database-url", default=DATABASE_URL, help=argparse.SUPPRESS)
    ap.add_argument("--thumbnails-url", default=THUMBNAILS_URL, help=argparse.SUPPRESS)
    args = ap.parse_args(argv)
    for stream in (sys.stdout, sys.stderr):  # game names a console cannot print
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="replace")

    if not os.path.isdir(os.path.join(args.card, "luwii")):
        print("%s: no luwii folder there (give the card's root)" % args.card, file=sys.stderr)
        return 2
    for d in args.sources:
        if not os.path.isdir(d):
            print("--from %s: no such folder" % d, file=sys.stderr)
            return 2
    consoles = sorted(set(args.console or CONSOLES))
    warnings = []

    def warn(text):
        warnings.append(text)
        print("warning: " + text, file=sys.stderr)

    games = find_games(args.card, consoles, args.sd, args.usb, warn)
    totals = {"made": 0, "there": 0, "unknown": 0, "missing": 0, "failed": 0}
    missing = []
    for console in consoles:
        todo = []
        db = Database()
        loaded = False
        out_dir = os.path.join(args.card, "luwii", "covers", console)
        for game in games[console]:
            target = os.path.join(out_dir, game.name + ".cmp")
            own = os.path.join(out_dir, game.name + ".png")
            if os.path.exists(own):
                why = wii_png_problem(own)
                if why:
                    warn("%s: LuWii cannot read it (%s)"
                         % (os.path.relpath(own, args.card), why))
                totals["there"] += 1
                continue
            if os.path.exists(target) and not args.replace:
                totals["there"] += 1
                continue
            if not loaded:
                for database in CONSOLES[console]["databases"]:
                    try:
                        data = fetch("%s/%s.dat" % (args.database_url, urllib.parse.quote(database)),
                                     os.path.join(args.cache, "database", database + ".dat"),
                                     args.offline)
                    except OSError as e:
                        warn("%s: list not downloaded (%s): its games are matched by file name only"
                             % (database, e))
                        continue
                    if data:
                        db.add(database, data.decode("utf-8", "replace"))
                    else:
                        warn("%s: list %s: its games are matched by file name only"
                             % (database, "not kept (--offline)" if args.offline else "not found"))
                loaded = True
            try:
                candidates, how = db.lookup(game, crcs(game))
            except Exception as e:  # a broken or odd zip: that game only
                warn("%s: cannot be read (%s)" % (game.where(), e))
                totals["failed"] += 1
                continue
            source, title = local_cover(args.sources, candidates, game.name)
            todo.append((game, target, candidates, how, source, title))

        # Downloads, a few at once, for what the folders did not have: the
        # best title first, then up to three more releases of the game.
        def download(item):
            game, target, candidates, how, source, title = item
            if source:
                return item, title, None, None
            for database, title in candidates[:4]:
                name = thumbnail_name(title)
                try:
                    # libretro-thumbnails keeps some covers as git links
                    # to another title's: the file then holds its name.
                    for _ in range(4):
                        url = "%s/%s/master/Named_Boxarts/%s.png" % (
                            args.thumbnails_url, urllib.parse.quote(database.replace(" ", "_")),
                            urllib.parse.quote(name))
                        cached = os.path.join(args.cache, "thumbnails", database, name + ".png")
                        data = fetch(url, cached, args.offline, check=lambda d: whole_png(d) or (
                            len(d) <= 512 and d.strip().endswith(b".png")))
                        if (not data or data[:8] == b"\x89PNG\r\n\x1a\n" or len(data) > 512 or
                                not data.strip().endswith(b".png")):
                            break
                        name = os.path.basename(data.strip().decode("utf-8", "replace"))[:-4]
                except OSError as e:
                    return item, title, e, None
                if data and data[:8] == b"\x89PNG\r\n\x1a\n":
                    return item, title, data, cached
            return item, None, None, None

        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            fetched = list(pool.map(download, todo))

        jobs = []
        for (game, target, candidates, how, source, _), title, data, cached in fetched:
            if isinstance(data, Exception):
                warn("%s: download failed (%s)" % (game.name, data))
                totals["failed"] += 1
                continue
            if source:
                with open(source, "rb") as f:
                    data = f.read()
            if not data:
                totals["missing" if candidates else "unknown"] += 1
                missing.append("%s/%s: %s" % (console, game.name,
                                             "no cover for \"%s\"" % candidates[0][1] if candidates
                                             else "not identified"))
                continue
            jobs.append((game, target, title, how, source, data, cached))

        if args.dry_run:
            for game, target, title, how, source, _, _ in jobs:
                print("would make %s (%s%s)" % (os.path.relpath(target, args.card),
                                                "from " + source if source else "downloaded",
                                                ", matched by name: " + title if how == "name" else ""))
                totals["made"] += 1
            continue
        if jobs:
            os.makedirs(out_dir, exist_ok=True)
        # Windows takes at most 61 worker processes.
        with concurrent.futures.ProcessPoolExecutor(max(1, min(args.jobs, 61))) as pool:
            results = pool.map(_make, [j[5] for j in jobs])
            for (game, target, title, how, source, _, cached), result in zip(jobs, results):
                if isinstance(result, str):
                    warn("%s: picture not read (%s)" % (game.name, result))
                    totals["failed"] += 1
                    if cached and os.path.exists(cached):  # downloaded again next time
                        os.remove(cached)
                    continue
                tmp = target + ".tmp"
                try:
                    with open(tmp, "wb") as f:
                        f.write(result)
                    os.replace(tmp, target)
                except OSError as e:
                    warn("%s: not written (%s)" % (os.path.relpath(target, args.card), e))
                    totals["failed"] += 1
                    if os.path.exists(tmp):
                        os.remove(tmp)
                    continue
                totals["made"] += 1
                if how == "name":
                    print("%s/%s: matched by name to \"%s\"" % (console, game.name, title))
        print("%s: %d games" % (console, len(games[console])))

    print("covers %s: %d; already there: %d; not identified: %d; no cover found: %d; failed: %d"
          % ("to make" if args.dry_run else "made", totals["made"], totals["there"],
             totals["unknown"], totals["missing"], totals["failed"]))
    for line in missing[:20]:
        print("  " + line)
    if len(missing) > 20:
        print("  ... and %d more" % (len(missing) - 20))
    return 1 if totals["failed"] else 0


def _make(data):
    try:
        return make_cover(data)[0]
    except Exception as e:  # a bad picture: that game only
        return str(e) or type(e).__name__


if __name__ == "__main__":
    sys.exit(main())
