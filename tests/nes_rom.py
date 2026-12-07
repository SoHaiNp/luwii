#!/usr/bin/env python3
"""A tiny NES ROM of our own for the NES core's tests (#15): a picture whose
every pixel is known, and a boot counter kept in the cartridge's save RAM.

Cartridge: NROM (mapper 0), 16 KB of program, 8 KB of tile graphics (CHR
ROM), a battery (iNES header byte 6, bit 1), so the core keeps $6000-$7FFF
as save RAM (.srm, 8 KB).

At power on, the program waits for the picture unit (PPU) to warm up (two
vertical blanks), then:

  - the boot counter: if $6001-$6002 hold "LW", the counter at $6000 goes up
    by one; otherwise (a fresh cartridge) it writes "LW" and starts the
    counter at 1. So after n runs that kept their save, the save RAM starts
    with n, "L", "W" (as tests/battery_rom.py for the Game Boy);
  - two marks in work RAM for the achievement tests: $0010 = $42 and
    $0011 = the counter;
  - the picture: the palettes, then the first nametable and its attribute
    table, then the scroll at 0,0 and the background on (sprites off).
    Then it loops forever; the picture stays as it is, frame after frame.

The picture (PICTURE below) uses six tiles (solid colours, a diagonal
ramp, an asymmetric glyph), each 8x8 cell's tile and each 16x16 area's
palette from the cell's position, so a shifted, flipped or misplaced tile,
or a wrong palette, changes pixels. expected() draws it from the same data
the ROM carries, as the NES's PPU draws a still background: the colour
number (0-63) of each of the 256x240 pixels. The colours a core shows for
those numbers are its own palette's: the test compares which pixels share a
colour, not the colours (see tests/nes.py).

Written byte by byte (6502 machine code) by the small assembler below, which
works out the addresses and the branches. Python standard library only;
`python3 tests/nes_rom.py FILE.nes` writes the ROM.

`--shape-card` writes another picture instead, for measuring a real TV
(#106): a ring round and a block square at the NES's 8:7 pixels, and a
border on the 256x224 that FCEUmm shows (see shape_card).
"""
import sys

PRG_SIZE = 16 * 1024   # mapped at $8000 and again at $C000
CHR_SIZE = 8 * 1024
SAVE_RAM_SIZE = 8 * 1024
ORIGIN = 0xC000
RAM_MARK = 0x42        # at $0010, for the achievement tests

# The 32 palette bytes ($3F00-$3F1F): four background palettes (the first
# byte of each is the shared backdrop colour), then the sprites' (unused,
# a copy). Thirteen different colours, none of them the "black" $0D.
BG_PALETTES = [0x0F, 0x16, 0x2A, 0x12,
               0x0F, 0x27, 0x1A, 0x30,
               0x0F, 0x01, 0x38, 0x24,
               0x0F, 0x15, 0x3C, 0x07]
PALETTE = BG_PALETTES + BG_PALETTES


def tile(rows):
    """An 8x8 tile from 8 strings of colour indices '0'-'3', as the PPU
    stores it: 8 bytes of low bits, then 8 bytes of high bits."""
    lo = bytes(sum(((int(c) & 1) << (7 - x)) for x, c in enumerate(r)) for r in rows)
    hi = bytes(sum(((int(c) >> 1) << (7 - x)) for x, c in enumerate(r)) for r in rows)
    return lo + hi


TILES = [
    tile(["00000000"] * 8),
    tile(["11111111"] * 8),
    tile(["22222222"] * 8),
    tile(["33333333"] * 8),
    tile(["%d%d%d%d%d%d%d%d" % tuple(((x + y) // 2) % 4 for x in range(8)) for y in range(8)]),
    tile(["33333300",   # an asymmetric glyph: a flip or a shift shows
          "30000000",
          "30000000",
          "32222000",
          "30000000",
          "30000000",
          "30000000",
          "31111111"]),
]


def nametable():
    """The 960 tile numbers (32x30 cells), then the 64 attribute bytes."""
    cells = bytes((col * 7 + row * 3 + col * row) % len(TILES)
                  for row in range(30) for col in range(32))
    attrs = bytearray()
    for ay in range(8):
        for ax in range(8):
            byte = 0
            for q, (dx, dy) in enumerate(((0, 0), (1, 0), (0, 1), (1, 1))):
                ex, ey = ax * 2 + dx, ay * 2 + dy   # a 16x16 area
                byte |= ((ex + 2 * ey + ex * ey) % 4) << (2 * q)
            attrs.append(byte)
    return cells + bytes(attrs)


def tile_pixel(t, x, y):
    data = TILES[t]
    return ((data[y] >> (7 - x)) & 1) | (((data[8 + y] >> (7 - x)) & 1) << 1)


def expected():
    """The colour number (0-63) of each pixel of the 256x240 picture."""
    nt = nametable()
    pic = []
    for y in range(240):
        row = []
        for x in range(256):
            col, cell_row = x // 8, y // 8
            t = nt[cell_row * 32 + col]
            attr = nt[960 + (cell_row // 4) * 8 + col // 4]
            shift = ((cell_row % 4) // 2) * 4 + ((col % 4) // 2) * 2
            pal = (attr >> shift) & 3
            p = tile_pixel(t, x % 8, y % 8)
            row.append(BG_PALETTES[pal * 4 + p] if p else BG_PALETTES[0])
        pic.append(row)
    return pic


class Asm:
    """Just enough of a 6502 assembler: bytes, labels, absolute and relative
    references, resolved at the end."""

    def __init__(self, origin):
        self.origin = origin
        self.code = bytearray()
        self.labels = {}
        self.fixups = []   # (offset, label, kind): "abs" (2 bytes), "rel", "lo", "hi"

    def here(self):
        return self.origin + len(self.code)

    def label(self, name):
        self.labels[name] = self.here()

    def op(self, *data):
        for d in data:
            if isinstance(d, tuple):
                kind, name = d
                self.fixups.append((len(self.code), name, kind))
                self.code += b"\0\0" if kind == "abs" else b"\0"
            else:
                self.code.append(d)

    def resolve(self):
        for at, name, kind in self.fixups:
            target = self.labels[name]
            if kind == "abs":
                self.code[at:at + 2] = bytes((target & 0xFF, target >> 8))
            elif kind == "lo":
                self.code[at] = target & 0xFF
            elif kind == "hi":
                self.code[at] = target >> 8
            else:
                delta = target - (self.origin + at + 1)
                if not -128 <= delta <= 127:
                    raise ValueError("branch to %s out of range" % name)
                self.code[at] = delta & 0xFF
        return bytes(self.code)


def program(palette=None, screen=None):
    palette = PALETTE if palette is None else palette
    screen = nametable() if screen is None else screen
    a = Asm(ORIGIN)
    ABS, REL = "abs", "rel"
    a.label("reset")
    a.op(0x78)                          # sei
    a.op(0xD8)                          # cld
    a.op(0xA2, 0xFF)                    # ldx #$FF
    a.op(0x9A)                          # txs
    a.op(0xE8)                          # inx            x = 0
    a.op(0x8E, 0x00, 0x20)              # stx $2000      NMI off
    a.op(0x8E, 0x01, 0x20)              # stx $2001      rendering off
    a.op(0x8E, 0x10, 0x40)              # stx $4010      DMC IRQ off
    a.op(0xA9, 0x40)                    # lda #$40
    a.op(0x8D, 0x17, 0x40)              # sta $4017      APU frame IRQ off
    for n in (1, 2):                    # two vertical blanks: the PPU warms up
        a.label("vblank%d" % n)
        a.op(0x2C, 0x02, 0x20)          # bit $2002
        a.op(0x10, (REL, "vblank%d" % n))  # bpl
    # The boot counter in save RAM.
    a.op(0xAD, 0x01, 0x60)              # lda $6001
    a.op(0xC9, ord("L"))                # cmp #"L"
    a.op(0xD0, (REL, "fresh"))          # bne fresh
    a.op(0xAD, 0x02, 0x60)              # lda $6002
    a.op(0xC9, ord("W"))                # cmp #"W"
    a.op(0xD0, (REL, "fresh"))          # bne fresh
    a.op(0xAD, 0x00, 0x60)              # lda $6000
    a.op(0x4C, (ABS, "count"))          # jmp count
    a.label("fresh")
    a.op(0xA9, ord("L"))                # lda #"L"
    a.op(0x8D, 0x01, 0x60)              # sta $6001
    a.op(0xA9, ord("W"))                # lda #"W"
    a.op(0x8D, 0x02, 0x60)              # sta $6002
    a.op(0xA9, 0x00)                    # lda #0
    a.label("count")
    a.op(0x18)                          # clc
    a.op(0x69, 0x01)                    # adc #1
    a.op(0x8D, 0x00, 0x60)              # sta $6000
    a.op(0x85, 0x11)                    # sta $11        the counter, in work RAM
    a.op(0xA9, RAM_MARK)                # lda #$42
    a.op(0x85, 0x10)                    # sta $10
    # The palettes: 32 bytes at $3F00.
    a.op(0xAD, 0x02, 0x20)              # lda $2002      reset the address latch
    a.op(0xA9, 0x3F, 0x8D, 0x06, 0x20)  # lda #$3F; sta $2006
    a.op(0xA9, 0x00, 0x8D, 0x06, 0x20)  # lda #$00; sta $2006
    a.op(0xA2, 0x00)                    # ldx #0
    a.label("palette_loop")
    a.op(0xBD, (ABS, "palette"))        # lda palette,x
    a.op(0x8D, 0x07, 0x20)              # sta $2007
    a.op(0xE8)                          # inx
    a.op(0xE0, len(palette))            # cpx #32
    a.op(0xD0, (REL, "palette_loop"))   # bne
    # The first nametable and its attributes: 1024 bytes at $2000.
    a.op(0xA9, 0x20, 0x8D, 0x06, 0x20)  # lda #$20; sta $2006
    a.op(0xA9, 0x00, 0x8D, 0x06, 0x20)  # lda #$00; sta $2006
    a.op(0xA9, ("lo", "screen"), 0x85, 0x00)  # lda #<screen; sta $00
    a.op(0xA9, ("hi", "screen"), 0x85, 0x01)  # lda #>screen; sta $01
    a.op(0xA2, 0x04)                    # ldx #4         pages
    a.op(0xA0, 0x00)                    # ldy #0
    a.label("screen_loop")
    a.op(0xB1, 0x00)                    # lda ($00),y
    a.op(0x8D, 0x07, 0x20)              # sta $2007
    a.op(0xC8)                          # iny
    a.op(0xD0, (REL, "screen_loop"))    # bne
    a.op(0xE6, 0x01)                    # inc $01
    a.op(0xCA)                          # dex
    a.op(0xD0, (REL, "screen_loop"))    # bne
    # Scroll 0,0, nametable 0, background tiles at $0000; background on.
    a.op(0xA9, 0x00)                    # lda #0
    a.op(0x8D, 0x05, 0x20)              # sta $2005
    a.op(0x8D, 0x05, 0x20)              # sta $2005
    a.op(0x8D, 0x00, 0x20)              # sta $2000
    a.op(0xA9, 0x0A)                    # lda #%00001010 background, also in the left 8 pixels
    a.op(0x8D, 0x01, 0x20)              # sta $2001
    a.label("forever")
    a.op(0x4C, (ABS, "forever"))        # jmp forever
    a.label("interrupt")
    a.op(0x40)                          # rti
    a.label("palette")
    a.op(*palette)
    # The nametable on a page boundary (the copy loop goes by whole pages).
    while a.here() & 0xFF:
        a.op(0x00)
    a.label("screen")
    a.op(*screen)
    code = a.resolve()
    return code, a.labels


# The shape card (#106): for measuring on a real TV, not for make test. A
# ring that is round, and a block that is square, on a NES's TV (its 8:7
# pixels): 84 pixels across for 96 lines of radius, a 42x48 block; a
# border on the 256x224 that FCEUmm shows (lines 8 to 231), to see the
# TV's overscan. White, orange and blue on black.
CARD_PALETTE = [0x0F, 0x30, 0x27, 0x21] * 8


def shape_card():
    """The card's tiles and nametable, from its 256x240 picture of colour
    indices (0-3), with the same tiles shared."""
    cx, cy, r = 128, 120, 96
    rx = r * 7 / 8
    pic = [[0] * 256 for _ in range(240)]
    for y in range(240):
        for x in range(256):
            d = (((x + 0.5 - cx) / rx) ** 2 + ((y + 0.5 - cy) / r) ** 2) ** 0.5
            if 1 - 2.5 / r <= d <= 1:
                pic[y][x] = 1
            if abs(x + 0.5 - cx) <= 21 and abs(y + 0.5 - cy) <= 24:
                pic[y][x] = 2
            if y in (8, 231) or (x in (0, 255) and 8 <= y <= 231):
                pic[y][x] = 3
    tiles, cells = {}, bytearray()
    for row in range(30):
        for col in range(32):
            t = tile(["".join(str(pic[row * 8 + y][col * 8 + x]) for x in range(8))
                      for y in range(8)])
            cells.append(tiles.setdefault(t, len(tiles)))
    if len(tiles) > 256:
        raise ValueError("the card needs more than 256 tiles")
    return list(tiles), bytes(cells) + bytes(64)


def make_rom(card=False):
    if card:
        tiles, screen = shape_card()
        code, labels = program(CARD_PALETTE, screen)
    else:
        tiles = TILES
        code, labels = program()
    prg = bytearray(PRG_SIZE)
    prg[:len(code)] = code
    for at, name in ((0x3FFA, "interrupt"), (0x3FFC, "reset"), (0x3FFE, "interrupt")):
        target = labels[name]
        prg[at:at + 2] = bytes((target & 0xFF, target >> 8))
    chr_rom = bytearray(CHR_SIZE)
    data = b"".join(tiles)
    chr_rom[:len(data)] = data
    header = b"NES\x1a" + bytes([PRG_SIZE // 16384, CHR_SIZE // 8192,
                                 0x02,   # mapper 0, horizontal mirroring, battery
                                 0x00]) + bytes(8)
    return header + bytes(prg) + bytes(chr_rom)


def counter(save_ram):
    """The boot count in a .srm, or None if it is not ours."""
    if len(save_ram) != SAVE_RAM_SIZE or save_ram[1:3] != b"LW":
        return None
    return save_ram[0]


if __name__ == "__main__":
    card = sys.argv[1:2] == ["--shape-card"]
    if len(sys.argv) != 2 + card:
        sys.exit(f"usage: {sys.argv[0]} [--shape-card] FILE.nes")
    with open(sys.argv[-1], "wb") as f:
        f.write(make_rom(card))
