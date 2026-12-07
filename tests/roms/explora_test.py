# NativeBoy - "explore the scenery" test ROM (public domain)
# A world that scrolls only when the player holds Left or Right (1 pixel per frame), endless both ways.
# World column c uses tile (c mod 15) + 1, like scroll_test, so the tests know the truth of every pixel;
# the top 2 and bottom 2 rows of tiles are sky and ground (tile 16, plain), so places have a height.
# Like many games, it only draws the column that is about to come into view; columns that leave the
# screen are left as they are (stale). Standing still, nothing beyond the 21 columns of the first screen is
# drawn (the rest of the map is never written: it holds whatever was there).
# This file builds the ROM itself (a tiny assembler for the few instructions used):
#   python3 explora_test.py  ->  explora_test.gb

import os

OPS = {
    'di': [0xF3], 'ei': [0xFB], 'halt': [0x76], 'nop': [0x00], 'ret': [0xC9], 'reti': [0xD9], 'cpl': [0x2F],
    'ld a,[de]': [0x1A], 'ld [hl+],a': [0x22], 'ld [hl],a': [0x77], 'inc de': [0x13], 'dec b': [0x05],
    'dec bc': [0x0B], 'ld a,b': [0x78], 'or c': [0xB1], 'xor a': [0xAF], 'ld c,a': [0x4F], 'ld b,a': [0x47],
    'inc a': [0x3C], 'dec a': [0x3D], 'add hl,de': [0x19], 'add hl,bc': [0x09], 'push bc': [0xC5],
    'pop bc': [0xC1], 'bit 0,b': [0xCB, 0x40], 'bit 1,b': [0xCB, 0x48],
}
IMM8 = {'ldh a,': 0xF0, 'ldh ,a': 0xE0, 'cp': 0xFE, 'and': 0xE6, 'add a,': 0xC6, 'sub': 0xD6, 'ld a,': 0x3E, 'ld b,': 0x06}
IMM16 = {'ld sp,': 0x31, 'ld hl,': 0x21, 'ld de,': 0x11, 'ld bc,': 0x01, 'jp': 0xC3, 'call': 0xCD}
JR = {'jr': 0x18, 'jr nz,': 0x20, 'jr z,': 0x28, 'jr nc,': 0x30, 'jr c,': 0x38}


def assemble(prog, org):
    """prog: list of ':label' or (mnemonic, arg) / 'mnemonic'. Two passes."""
    labels = {}
    for pas in range(2):
        pc, out = org, []
        for it in prog:
            if isinstance(it, str) and it.startswith(':'):
                labels[it[1:]] = pc
                continue
            if isinstance(it, str):
                b = list(OPS[it])
            else:
                op, arg = it
                val = labels.get(arg, 0) if isinstance(arg, str) else arg
                if op in IMM8:
                    b = [IMM8[op], val & 0xFF]
                elif op in IMM16:
                    b = [IMM16[op], val & 0xFF, (val >> 8) & 0xFF]
                elif op in JR:
                    d = val - (pc + 2) if pas else 0
                    assert -128 <= d <= 127, (op, arg, d)
                    b = [JR[op], d & 0xFF]
                else:
                    raise ValueError(op)
            out += b
            pc += len(b)
    return bytes(out)


LEFTMOD, LCOL, TMPC, TMPM = 0x82, 0x83, 0x84, 0x85     # HRAM variables
prog = [
    'di', ('ld sp,', 0xFFFE),
    ':waitvb', ('ldh a,', 0x44), ('cp', 144), ('jr c,', 'waitvb'),
    'xor a', ('ldh ,a', 0x40),                                      # screen off
    ('ld hl,', 0x8000), ('ld de,', 'tiles'), ('ld bc,', 17 * 16),   # 17 tiles
    ':ct', 'ld a,[de]', 'ld [hl+],a', 'inc de', 'dec bc', 'ld a,b', 'or c', ('jr nz,', 'ct'),
    'xor a', ('ldh ,a', TMPC), ('ldh ,a', TMPM),                     # the 21 columns of the first screen
    ':ic', ('ldh a,', TMPC), 'ld c,a', ('ldh a,', TMPM), 'inc a', ('call', 'writecol'),
    ('ldh a,', TMPM), 'inc a', ('cp', 15), ('jr nz,', 'n1'), 'xor a', ':n1', ('ldh ,a', TMPM),
    ('ldh a,', TMPC), 'inc a', ('ldh ,a', TMPC), ('cp', 21), ('jr nz,', 'ic'),
    'xor a', ('ldh ,a', LEFTMOD), ('ldh ,a', LCOL), ('ldh ,a', 0x43), ('ldh ,a', 0x42),
    ('ld a,', 0xE4), ('ldh ,a', 0x47),
    ('ld a,', 0x01), ('ldh ,a', 0xFF),                               # VBlank interrupt
    ('ld a,', 0x91), ('ldh ,a', 0x40),                               # screen on, tiles at $8000
    'ei',
    ':loop', 'halt', 'nop',
    ('ld a,', 0x20), ('ldh ,a', 0x00), ('ldh a,', 0x00), ('ldh a,', 0x00), 'cpl', ('and', 0x03), 'ld b,a',
    'bit 0,b', ('jr z,', 'notr'),                                    # Right
    ('ldh a,', 0x43), ('and', 7), ('jr nz,', 'r1'),
    ('ldh a,', LCOL), ('add a,', 20), ('and', 31), 'ld c,a',
    ('ldh a,', LEFTMOD), ('add a,', 5), ('cp', 15), ('jr c,', 'r0'), ('sub', 15), ':r0', 'inc a', ('call', 'writecol'),
    ':r1', ('ldh a,', 0x43), 'inc a', ('ldh ,a', 0x43), ('and', 7), ('jr nz,', 'notr'),
    ('ldh a,', LCOL), 'inc a', ('and', 31), ('ldh ,a', LCOL),
    ('ldh a,', LEFTMOD), 'inc a', ('cp', 15), ('jr nz,', 'r2'), 'xor a', ':r2', ('ldh ,a', LEFTMOD),
    ':notr',
    'bit 1,b', ('jr z,', 'loop'),                                    # Left
    ('ldh a,', 0x43), ('and', 7), ('jr nz,', 'l1'),
    ('ldh a,', LCOL), 'dec a', ('and', 31), ('ldh ,a', LCOL), 'ld c,a',
    ('ldh a,', LEFTMOD), ('add a,', 14), ('cp', 15), ('jr c,', 'l0'), ('sub', 15), ':l0', ('ldh ,a', LEFTMOD),
    'inc a', ('call', 'writecol'),
    ':l1', ('ldh a,', 0x43), 'dec a', ('ldh ,a', 0x43),
    ('jp', 'loop'),
    # writecol: a = tile, c = map column; 18 rows: 2 of sky (tile 16), 14 of the column's tile, 2 of ground
    ':writecol', 'push bc', ('ldh ,a', 0x86), ('ld hl,', 0x9800), ('ld b,', 0), 'add hl,bc', ('ld de,', 32),
    ('ld a,', 16), 'ld [hl],a', 'add hl,de', 'ld [hl],a', 'add hl,de',
    ('ldh a,', 0x86), ('ld b,', 14),
    ':wc', 'ld [hl],a', 'add hl,de', 'dec b', ('jr nz,', 'wc'),
    ('ld a,', 16), 'ld [hl],a', 'add hl,de', 'ld [hl],a',
    'pop bc', 'ret',
    ':tiles',
]


def tiles():
    t = bytes(16)                                                    # tile 0: blank
    for k in range(1, 16):                                           # 15 different tiles
        for row in range(8):
            lo = (k * 37 + row * 23) & 0xFF
            hi = ((k * 11) ^ (row * 45) ^ (0x80 >> (k % 8))) & 0xFF
            t += bytes([lo, hi])
    t += bytes([0xFF, 0x00] * 8)                                     # tile 16: sky and ground (plain)
    return t


rom = bytearray(0x8000)
rom[0x40] = 0xD9                                                     # VBlank: reti
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])                   # nop; jp $0150
rom[0x134:0x134 + 11] = b'EXPLORA    '
code = assemble(prog, 0x150)
rom[0x150:0x150 + len(code)] = code
td = tiles()
rom[0x150 + len(code):0x150 + len(code) + len(td)] = td
x = 0
for i in range(0x134, 0x14D):
    x = (x - rom[i] - 1) & 0xFF
rom[0x14D] = x
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'explora_test.gb')
open(out, 'wb').write(rom)
print(out, len(code), 'bytes of code')
