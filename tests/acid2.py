#!/usr/bin/env python3
"""Runs dmg-acid2 and cgb-acid2 through the headless runner and compares the
last frame with the upstream reference images. With --sdl2, also runs them in
the SDL2 frontend (SDL's dummy video and audio drivers: no window opens; the
picture goes through SDL's software renderer), reads back the whole window,
checks the black bars around the picture, that every Game Boy pixel became a
uniform square, and compares the result with the references too: once in a
3x window and once in full screen (1024x768 under the dummy driver, so a 5x
picture with bars on all sides).

Comparison rules (see tests/roms/README.md):
  - cgb-acid2: every pixel equal in 5 bits per channel;
  - dmg-acid2: every pixel equal in shade index (0 = lightest .. 3 = darkest),
    because Gambatte's grey palette differs from upstream's.

Negative controls prove the comparison can fail:
  - for every passing case, the emulator frame is changed in exactly one
    pixel, to another valid value (another grey shade, or a 5-bit colour one
    step away), and the comparison must report exactly that pixel;
  - two runs with a setting that changes the colours (a coloured palette for
    DMG, colour correction for CGB) must not match the reference.

Games in .zip files (#81): dmg-acid2 and cgb-acid2 zipped (deflate, with a
readme first in the zip) must give the same pictures, in the headless runner
and in the SDL2 window; and zips that are damaged, hold no game or a game too
large are refused with an error in plain words.

Python standard library only (no Pillow). Writes each emulator frame as a PNG
to the output folder, plus a diff image when a test fails.
Exit status: 0 if everything passed, 1 otherwise.
"""
import argparse
import hashlib
import math
import os
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROMS = os.path.join(REPO, "tests", "roms")
FRAMES = 300  # the picture is stable from frame ~30 on; leave a margin
RUNNER_TIMEOUT = 120  # seconds; 300 frames take well under 1 s
SDL2_SCALE = 3

# Fixed so the output does not depend on the core's defaults.
COMMON_OPTIONS = {
    "gambatte_gbc_color_correction": "disabled",
    "gambatte_gb_colorization": "disabled",
    "gambatte_dark_filter_level": "0",
    "gambatte_mix_frames": "disabled",
    "gambatte_gb_bootloader": "disabled",
}

CASES = [
    {
        "name": "dmg-acid2",
        "rom": "dmg-acid2/dmg-acid2.gb",
        "reference": "dmg-acid2/reference-dmg.png",
        "compare": "shade",
        "options": {"gambatte_gb_hwmode": "GB"},
        "expect_match": True,
    },
    {
        "name": "dmg-acid2-control",
        "rom": "dmg-acid2/dmg-acid2.gb",
        "reference": "dmg-acid2/reference-dmg.png",
        "compare": "shade",
        "options": {"gambatte_gb_hwmode": "GB", "gambatte_gb_colorization": "internal"},
        "expect_match": False,
    },
    {
        "name": "cgb-acid2",
        "rom": "cgb-acid2/cgb-acid2.gbc",
        "reference": "cgb-acid2/reference.png",
        "compare": "rgb555",
        "options": {"gambatte_gb_hwmode": "Auto"},
        "expect_match": True,
    },
    {
        "name": "cgb-acid2-control",
        "rom": "cgb-acid2/cgb-acid2.gbc",
        "reference": "cgb-acid2/reference.png",
        "compare": "rgb555",
        "options": {"gambatte_gb_hwmode": "Auto", "gambatte_gbc_color_correction": "always"},
        "expect_match": False,
    },
]

# The same pictures from zipped ROMs (#81).
CASES += [dict(c, name=c["name"] + "-zip", zip=True) for c in CASES if c["expect_match"]]

# Shade index of each grey in upstream's 2-bit reference.
REFERENCE_SHADES = {0xFF: 0, 0xAA: 1, 0x55: 2, 0x00: 3}
# Shade index of Gambatte's "GBC - Grayscale" palette (FF/A5/52/00), in 5 bits.
CORE_SHADES = {(31, 31, 31): 0, (20, 20, 20): 1, (10, 10, 10): 2, (0, 0, 0): 3}


def read_png(path):
    """Decodes a non-interlaced greyscale or palette PNG (1, 2, 4 or 8 bits)
    into rows of (r, g, b) tuples. Greys are scaled to 8 bits by the PNG rule
    (2-bit 0..3 -> 0x00, 0x55, 0xAA, 0xFF)."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, idat, palette, header = 8, b"", None, None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", chunk)
        elif kind == b"PLTE":
            palette = [tuple(chunk[i:i + 3]) for i in range(0, length, 3)]
        elif kind == b"IDAT":
            idat += chunk
        elif kind == b"IEND":
            break
    width, height, depth, color_type, _, _, interlace = header
    if color_type not in (0, 3) or depth not in (1, 2, 4, 8) or interlace:
        raise ValueError(f"{path}: unsupported PNG (type {color_type}, depth {depth})")
    if color_type == 3 and palette is None:
        raise ValueError(f"{path}: palette PNG without PLTE")

    raw = zlib.decompress(idat)
    stride = (width * depth + 7) // 8
    bpp = 1  # filter unit for single-channel images of 8 bits or less
    rows, prev, i = [], bytearray(stride), 0
    maxval = (1 << depth) - 1
    for _ in range(height):
        ftype, line = raw[i], bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if ftype == 1:
                line[x] = (line[x] + a) & 0xFF
            elif ftype == 2:
                line[x] = (line[x] + b) & 0xFF
            elif ftype == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 0xFF
            elif ftype == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[x] = (line[x] + pred) & 0xFF
            elif ftype != 0:
                raise ValueError(f"{path}: bad filter type {ftype}")
        row = []
        for x in range(width):
            bit = x * depth
            v = (line[bit // 8] >> (8 - depth - bit % 8)) & maxval
            if color_type == 3:
                row.append(palette[v])
            else:
                g = v * 255 // maxval
                row.append((g, g, g))
        rows.append(row)
        prev = line
    return rows


def read_ppm(path):
    """Reads the runner's binary PPM (P6, maxval 255) into rows of (r, g, b)."""
    with open(path, "rb") as f:
        data = f.read()
    fields, pos = [], 0
    while len(fields) < 4:
        while pos < len(data) and data[pos:pos + 1].isspace():
            pos += 1
        start = pos
        while pos < len(data) and not data[pos:pos + 1].isspace():
            pos += 1
        if pos >= len(data):
            raise ValueError(f"{path}: truncated header")
        fields.append(data[start:pos])
    pos += 1  # the single whitespace after maxval
    if fields[0] != b"P6" or fields[3] != b"255":
        raise ValueError(f"{path}: not an 8-bit P6 PPM")
    width, height = int(fields[1]), int(fields[2])
    px = data[pos:pos + width * height * 3]
    if len(px) != width * height * 3:
        raise ValueError(f"{path}: truncated")
    return [[tuple(px[(y * width + x) * 3:(y * width + x) * 3 + 3]) for x in range(width)]
            for y in range(height)]


def write_png(path, rows):
    """Writes rows of (r, g, b) as an 8-bit RGB PNG."""
    height, width = len(rows), len(rows[0])
    raw = b"".join(b"\x00" + bytes(c for px in row for c in px) for row in rows)

    def chunk(kind, body):
        return (struct.pack(">I", len(body)) + kind + body +
                struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))


def to_5bit(px):
    """8-bit channel -> 5-bit. Exact for values made by 5-bit replication,
    which is how both the reference images and the runner expand them."""
    return tuple(c >> 3 for c in px)


def canonical(px, mode, is_reference):
    """The value two pixels must share to count as equal (None = invalid)."""
    if mode == "rgb555":
        return to_5bit(px)
    if is_reference:
        return REFERENCE_SHADES.get(px[0]) if px[0] == px[1] == px[2] else None
    return CORE_SHADES.get(to_5bit(px))


def compare(output, reference, mode):
    """Returns (number of mismatched pixels, list of the first few, mask)."""
    if len(output) != len(reference) or len(output[0]) != len(reference[0]):
        size = f"{len(output[0])}x{len(output)} vs {len(reference[0])}x{len(reference)}"
        raise ValueError("size differs: " + size)
    bad, first, mask = 0, [], []
    for y, (orow, rrow) in enumerate(zip(output, reference)):
        mrow = []
        for x, (o, r) in enumerate(zip(orow, rrow)):
            co, cr = canonical(o, mode, False), canonical(r, mode, True)
            if cr is None:
                raise ValueError(f"reference pixel ({x},{y}) {r} is not a known value")
            ok = co is not None and co == cr
            mrow.append(ok)
            if not ok:
                bad += 1
                if len(first) < 5:
                    first.append(f"({x},{y}) got {o} want {r}")
        mask.append(mrow)
    return bad, first, mask


def expand_5bit(c):
    return (c << 3) | (c >> 2)


def mutate_one_pixel(output, reference, mode):
    """A copy of the output with one pixel changed to another valid value:
    the next grey shade (DMG) or the red channel one 5-bit step away (CGB).
    The pixel is the first one where the reference is not white."""
    for y, rrow in enumerate(reference):
        for x, r in enumerate(rrow):
            if r != (255, 255, 255):
                break
        else:
            continue
        break
    o = output[y][x]
    # Computed here, not with CORE_SHADES or to_5bit, so that a broken
    # comparison cannot also break the mutation that is meant to catch it.
    o5 = tuple(c >> 3 for c in o)
    if mode == "shade":
        greys = [(31, 31, 31), (20, 20, 20), (10, 10, 10), (0, 0, 0)]
        new = tuple(expand_5bit(c) for c in greys[(greys.index(o5) + 1) % 4])
    else:
        r5, g5, b5 = o5
        new = (expand_5bit(r5 ^ 1), expand_5bit(g5), expand_5bit(b5))
    mutated = [list(row) for row in output]
    mutated[y][x] = new
    return mutated, (x, y)


def diff_image(output, mask):
    """Output dimmed, mismatched pixels in red."""
    return [[tuple(c // 3 for c in px) if ok else (255, 0, 0) for px, ok in zip(orow, mrow)]
            for orow, mrow in zip(output, mask)]


def check_sha256(name):
    """ROMs and reference images must be the upstream files."""
    sums = {}
    with open(os.path.join(ROMS, "SHA256SUMS")) as f:
        for line in f:
            digest, listed = line.split()
            sums[listed.lstrip("*")] = digest
    with open(os.path.join(ROMS, name), "rb") as f:
        actual = hashlib.sha256(f.read()).hexdigest()
    if sums.get(name) != actual:
        raise ValueError(f"{name}: SHA-256 does not match tests/roms/SHA256SUMS")


def find_picture(rows, game_w, game_h):
    """Returns the game picture and its scale from a whole-window read-back:
    the largest integer scale that fits, centred, with black bars around
    (what SDL's logical size + integer scale should produce)."""
    height, width = len(rows), len(rows[0])
    scale = min(width // game_w, height // game_h)
    if scale < 1:
        raise ValueError(f"window {width}x{height} is smaller than the game")
    x0, y0 = (width - game_w * scale) // 2, (height - game_h * scale) // 2
    x1, y1 = x0 + game_w * scale, y0 + game_h * scale
    black = {(0, 0, 0)}
    for y, row in enumerate(rows):
        bars = row if y < y0 or y >= y1 else row[:x0] + row[x1:]
        if set(bars) - black:
            raise ValueError(f"window row {y}: the bars around the picture are not black "
                             f"(expected a {scale}x picture at ({x0},{y0}))")
    return [row[x0:x1] for row in rows[y0:y1]], scale


def picture_rect(game_w, game_h, aspect, screen_w, screen_h, pixel_aspect=1.0):
    """core/picture.h's rule, written again (#106): (x, y, w, h, rows) of a
    game_w x game_h frame at the core's aspect (None or <= 0: square
    pixels) on a screen whose pixels are pixel_aspect as wide as tall."""
    if not aspect or aspect <= 0:
        aspect = game_w / game_h
    rows = max(1, screen_h // game_h)
    while True:
        h = game_h * rows
        w = math.floor(h * aspect / pixel_aspect + 0.5)
        if w <= screen_w:
            break
        if w <= screen_w * 1.10 or rows == 1:  # LW_PICTURE_SQUEEZE_MAX
            w = screen_w
            break
        rows -= 1
    return (screen_w - w) // 2, (screen_h - h) // 2, w, h, rows


def find_shaped(rows, game_w, game_h, aspect, pixel_aspect=1.0):
    """Returns the game picture from a whole-screen read-back, placed by the
    core's aspect (picture_rect), checking the bars around it are black."""
    height, width = len(rows), len(rows[0])
    x0, y0, w, h, _ = picture_rect(game_w, game_h, aspect, width, height, pixel_aspect)
    black = {(0, 0, 0)}
    for y, row in enumerate(rows):
        bars = row if y < y0 or y >= y0 + h else row[:x0] + row[x0 + w:]
        if set(bars) - black:
            raise ValueError(f"screen row {y}: the bars around the picture are not black "
                             f"(expected a {w}x{h} picture at ({x0},{y0}))")
    return [row[x0:x0 + w] for row in rows[y0:y0 + h]]


def shrink(rows, game_w, game_h):
    """Undoes a nearest-neighbour scale whose width need not be a whole
    multiple: each game line a band of whole screen lines, each game pixel
    the columns between its edges (gx * w / game_w). Every screen pixel
    wholly inside a game pixel must be that pixel's colour; the columns a
    pixel's edge crosses are not checked (the scaler rounds them either
    way)."""
    height, width = len(rows), len(rows[0])
    if height % game_h or width < game_w:
        raise ValueError(f"picture {width}x{height} is not whole lines of a {game_w}x{game_h} game")
    r = height // game_h
    out = []
    for gy in range(game_h):
        row = []
        for gx in range(game_w):
            left, right = gx * width / game_w, (gx + 1) * width / game_w
            px = rows[gy * r][int((gx + 0.5) * width / game_w)]
            for dy in range(r):
                for x in range(math.ceil(left), math.floor(right)):
                    if rows[gy * r + dy][x] != px:
                        raise ValueError(f"game pixel ({gx},{gy}) is not one colour: the "
                                         "scaling is not nearest-neighbour or not in place")
            row.append(px)
        out.append(row)
    return out


def sample_flat(rows, game_w, game_h):
    """For a filtered picture (no longer one colour per game pixel): the
    colour at each game pixel's centre column, and None where it may be
    blended (a neighbour across is another colour, so the caller's
    reference must say which). Returns the game_w x game_h samples."""
    height, width = len(rows), len(rows[0])
    r = height // game_h
    return [[rows[gy * r + r // 2][int((gx + 0.5) * width / game_w)] for gx in range(game_w)]
            for gy in range(game_h)]


def blended(rows, colours):
    """How many pixels are none of these colours (a filter's blends)."""
    return sum(1 for row in rows for px in row if px not in colours)


def downscale(rows, scale):
    """Undoes an integer scale, checking each scale x scale block is one
    colour (nearest-neighbour scaling, nothing blended or shifted)."""
    height, width = len(rows), len(rows[0])
    if height % scale or width % scale:
        raise ValueError(f"window {width}x{height} is not a multiple of {scale}")
    out = []
    for y in range(0, height, scale):
        row = []
        for x in range(0, width, scale):
            px = rows[y][x]
            for dy in range(scale):
                for dx in range(scale):
                    if rows[y + dy][x + dx] != px:
                        raise ValueError(f"block at game pixel ({x // scale},{y // scale}) "
                                         "is not one colour: the window scaling is not exact")
            row.append(px)
        out.append(row)
    return out


def zip_rom(rom, path):
    """The ROM deflated in a zip, after a readme: the game is not the first file."""
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "A test ROM, zipped by tests/acid2.py.\n")
        z.write(rom, os.path.basename(rom))
    return path


def zip_errors(runner, tmpdir):
    """Zips that cannot be played: the runner fails with the reason in plain
    words. Returns a list of problems (empty: all passed)."""
    rom = os.path.join(ROMS, "dmg-acid2", "dmg-acid2.gb")
    with open(rom, "rb") as f:
        data = f.read()
    cases = []
    # A byte of the game changed in a stored zip: its CRC no longer matches.
    path = os.path.join(tmpdir, "crc.zip")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
        z.writestr("dmg-acid2.gb", data)
    raw = bytearray(open(path, "rb").read())
    at = raw.find(data[0x134:0x13c])
    raw[at] ^= 0x01
    open(path, "wb").write(bytes(raw))
    cases.append(("a CRC mismatch", path, "The zip file is damaged."))
    path = os.path.join(tmpdir, "cut.zip")
    zip_rom(rom, path)
    open(path, "r+b").truncate(os.path.getsize(path) // 2)
    cases.append(("a zip cut in half", path, "The zip file is damaged."))
    path = os.path.join(tmpdir, "no-game.zip")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("readme.txt", "no game here")
        z.writestr("game.gba", data)
    cases.append(("no game inside", path, "There is no game for this emulator in the zip file."))
    # 8 MiB + 1 of zeros: deflates to a few KB, refused by its size.
    path = os.path.join(tmpdir, "large.zip")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("large.gb", bytes(8 * 1024 * 1024 + 1))
    cases.append(("a game over 8 MiB", path, "The game in the zip file is too large"))
    problems = []
    for what, path, words in cases:
        proc = subprocess.run([runner, "--frames", "10", path], capture_output=True, text=True,
                              timeout=RUNNER_TIMEOUT)
        if proc.returncode == 0 or words not in proc.stderr:
            problems.append(f"{what}: exit {proc.returncode}, expected a failure saying "
                            f"{words!r}:\n{proc.stderr[-2000:]}")
    return problems, len(cases)


def run_case(case, runner, sdl2, outdir, tmpdir):
    check_sha256(case["rom"])
    check_sha256(case["reference"])
    options = dict(COMMON_OPTIONS, **case["options"])
    ppm = os.path.join(tmpdir, case["name"] + ".ppm")
    env = None
    if case.get("sdl2"):
        # The full-screen cases keep the sound on (SDL's dummy audio driver),
        # so the audio path and its callback thread run too, under the
        # sanitizers in `make SANITIZE=1 test`.
        # --no-achievements: with a stored RetroAchievements account the
        # program would otherwise log in to the real server.
        cmd = [sdl2, "--fast", "--frames", str(FRAMES), "--screenshot", ppm, "--no-achievements"]
        cmd += (["--fullscreen"] if case.get("fullscreen")
                else ["--no-audio", "--scale", str(SDL2_SCALE)])
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    else:
        cmd = [runner, "--frames", str(FRAMES), "--dump", ppm]
    for key, value in options.items():
        cmd += ["--option", f"{key}={value}"]
    rom = os.path.join(ROMS, case["rom"])
    if case.get("zip"):
        rom = zip_rom(rom, os.path.join(tmpdir, case["name"] + ".zip"))
    cmd.append(rom)
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=RUNNER_TIMEOUT,
                              env=env)
    except subprocess.TimeoutExpired:
        return False, f"{cmd[0]} did not finish in {RUNNER_TIMEOUT} s"
    if proc.returncode != 0:
        return False, f"{cmd[0]} failed ({proc.returncode}):\n{proc.stderr}"

    output = read_ppm(ppm)
    reference = read_png(os.path.join(ROMS, case["reference"]))
    window = f"{len(output[0])}x{len(output)}"
    if case.get("sdl2"):
        picture, scale = find_picture(output, len(reference[0]), len(reference))
        if case.get("fullscreen") and len(picture) == len(output):
            return False, "full screen window has no bars: the test does not cover letterboxing"
        output = downscale(picture, scale)
        # Negative control for the uniformity check: one off-colour screen
        # pixel inside a block must be rejected.
        broken = [list(row) for row in picture]
        broken[scale - 1][scale - 1] = tuple(255 - c for c in broken[scale - 1][scale - 1])
        try:
            downscale(broken, scale)
            return False, "a broken block passed the uniformity check: the check is not working"
        except ValueError:
            pass
    bad, first, mask = compare(output, reference, case["compare"])
    write_png(os.path.join(outdir, case["name"] + ".png"), output)
    lines = proc.stdout.strip().splitlines()
    if case.get("sdl2"):
        frame_line = f"SDL2 window {window}, {scale}x picture, uniform blocks and black bars checked"
    else:
        frame_line = lines[-1]

    if case["expect_match"]:
        if bad == 0:
            mutated, (x, y) = mutate_one_pixel(output, reference, case["compare"])
            mbad, mfirst, _ = compare(mutated, reference, case["compare"])
            if mbad != 1 or not mfirst[0].startswith(f"({x},{y}) "):
                return False, (f"identical to the reference, but a one-pixel change at "
                               f"({x},{y}) gave {mbad} mismatches instead of 1: "
                               "the comparison is not working")
            return True, (f"identical to the reference ({frame_line}); "
                          f"a one-pixel change at ({x},{y}) is detected")
        write_png(os.path.join(outdir, case["name"] + "-diff.png"), diff_image(output, mask))
        return False, (f"{bad} pixels differ ({frame_line}); first: " + "; ".join(first) +
                       f"\n  diff image: {os.path.join(outdir, case['name'] + '-diff.png')}")
    if bad > 0:
        return True, f"differs as expected ({bad} pixels): the comparison can fail"
    return False, "matched the reference although it should not: the comparison is not working"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--runner", required=True, help="path to luwii-headless-gambatte")
    parser.add_argument("--sdl2", help="path to luwii-sdl2-gambatte: also test its window")
    parser.add_argument("--out", default=os.path.join(REPO, "build", "test-output"),
                        help="folder for the output images (default: build/test-output)")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)

    cases = list(CASES)
    if args.sdl2:
        cases += [dict(c, name=c["name"] + "-sdl2", sdl2=True)
                  for c in CASES if c["expect_match"]]
        cases += [dict(c, name=c["name"] + "-sdl2-fullscreen", sdl2=True, fullscreen=True)
                  for c in CASES if c["expect_match"]]
    failed = 0
    with tempfile.TemporaryDirectory() as tmpdir:
        for case in cases:
            try:
                ok, detail = run_case(case, args.runner, args.sdl2, args.out, tmpdir)
            except (OSError, ValueError) as e:
                ok, detail = False, str(e)
            print(f"{'PASS' if ok else 'FAIL'} {case['name']}: {detail}")
            failed += not ok
        problems, n = zip_errors(args.runner, tmpdir)
        cases.append({"name": "zip-errors"})
        print(f"{'FAIL' if problems else 'PASS'} zip-errors: " +
              ("\n  - ".join([""] + problems) if problems
               else f"{n} broken zips refused, each with its reason in plain words"))
        failed += bool(problems)
    print(f"{len(cases) - failed}/{len(cases)} passed; images in {args.out}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
