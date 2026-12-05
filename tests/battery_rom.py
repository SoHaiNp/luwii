#!/usr/bin/env python3
"""A tiny Game Boy ROM of our own for the battery save tests (#30): a boot
counter kept in the cartridge's save RAM.

Cartridge: MBC3 with a clock, save RAM and a battery (header 0x147 = 0x10,
the type of Pokemon Gold and Silver), 32 KB of ROM, 8 KB of save RAM. So the
core exposes both memories: the save RAM (.srm) and the clock (.rtc).

At power on, the program turns the save RAM on and reads A001-A002: if they
hold "LW", the counter at A000 goes up by one; otherwise (a fresh cartridge)
it writes "LW" and starts the counter at 1. Then it loops forever. So after
n runs that kept their save, the save RAM starts with n, "L", "W"; the rest
of it is whatever the core starts with.

Written byte by byte (SM83 machine code), with the jumps worked out below;
no assembler needed. No Nintendo logo: Gambatte does not check it without a
boot ROM. Python standard library only; `python3 tests/battery_rom.py FILE`
writes the ROM.
"""
import sys

ROM_SIZE = 32 * 1024
SAVE_RAM_SIZE = 8 * 1024
CART_TYPE = 0x10  # MBC3 + timer + RAM + battery
TITLE = b"LUWII SAVETEST"

CODE_AT = 0x150
CODE = bytes([
    0xF3,              # 0150 di
    0x31, 0xFE, 0xFF,  # 0151 ld sp, $FFFE
    0x3E, 0x0A,        # 0154 ld a, $0A
    0xEA, 0x00, 0x00,  # 0156 ld ($0000), a     save RAM on
    0x21, 0x01, 0xA0,  # 0159 ld hl, $A001
    0x7E,              # 015C ld a, (hl)
    0xFE, 0x4C,        # 015D cp "L"
    0x20, 0x0B,        # 015F jr nz, fresh      (0161 + 0B = 016C)
    0x23,              # 0161 inc hl
    0x7E,              # 0162 ld a, (hl)
    0xFE, 0x57,        # 0163 cp "W"
    0x20, 0x05,        # 0165 jr nz, fresh      (0167 + 05 = 016C)
    0xFA, 0x00, 0xA0,  # 0167 ld a, ($A000)
    0x18, 0x0B,        # 016A jr count          (016C + 0B = 0177)
    0x3E, 0x4C,        # 016C fresh: ld a, "L"
    0xEA, 0x01, 0xA0,  # 016E ld ($A001), a
    0x3E, 0x57,        # 0171 ld a, "W"
    0xEA, 0x02, 0xA0,  # 0173 ld ($A002), a
    0xAF,              # 0176 xor a
    0x3C,              # 0177 count: inc a
    0xEA, 0x00, 0xA0,  # 0178 ld ($A000), a
    0x18, 0xFE,        # 017B jr 017B           (forever)
])


def make_rom():
    rom = bytearray(ROM_SIZE)
    rom[0x100:0x104] = bytes([0x00, 0xC3, CODE_AT & 0xFF, CODE_AT >> 8])  # nop; jp $0150
    rom[0x134:0x134 + len(TITLE)] = TITLE
    rom[0x143] = 0x00         # Game Boy (not Color only)
    rom[0x147] = CART_TYPE
    rom[0x148] = 0x00         # 32 KB of ROM
    rom[0x149] = 0x02         # 8 KB of save RAM
    rom[0x14A] = 0x01         # not Japan
    check = 0
    for b in rom[0x134:0x14D]:
        check = (check - b - 1) & 0xFF
    rom[0x14D] = check
    rom[CODE_AT:CODE_AT + len(CODE)] = CODE
    total = (sum(rom) - rom[0x14E] - rom[0x14F]) & 0xFFFF
    rom[0x14E], rom[0x14F] = total >> 8, total & 0xFF
    return bytes(rom)


def counter(save_ram):
    """The boot count in a .srm, or None if it is not ours."""
    if len(save_ram) != SAVE_RAM_SIZE or save_ram[1:3] != b"LW":
        return None
    return save_ram[0]


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(f"usage: {sys.argv[0]} FILE.gb")
    with open(sys.argv[1], "wb") as f:
        f.write(make_rom())
