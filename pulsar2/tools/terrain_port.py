#!/usr/bin/env python3
"""Literal port of the ROM's terrain painter ($BF4A..$C0BE).

No geometric model: every instruction is translated, with the same zero-page
variables, the same VRAM banks and the same flags.  The routine paints one
byte column per call, exactly as the machine does; the driver ($BE2D) is not
part of this file.

The point of this tool is to prove the translation against the harness
(`tools/rom_terrain.py`), which runs the real code.

    python3 terrain_port.py --level 1 --columns 40
"""

import argparse
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from analyze import load                       # noqa: E402

VRAM_LO = 0x4000
VRAM_SIZE = 0x2000
SCREEN_WIDTH = 40
SCREEN_ROWS = 200


class Cpu:
    """Only what the routine needs: A, B, X, U, a stack and the flags."""

    def __init__(self, mem, vram):
        self.mem = mem
        self.vram = vram
        self.a = 0
        self.b = 0
        self.x = 0
        self.u = 0
        self.stack = []
        self.z = False
        self.c = False
        self.n = False
        self.prc = 1          # $E7C3: bit 0 = 1 selects the shape plane

    # -- memory ----------------------------------------------------------
    def dp(self, offset):
        return self.mem[0xCC00 + offset]

    def set_dp(self, offset, value):
        self.mem[0xCC00 + offset] = value & 0xFF

    def read(self, address):
        return self.mem[address & 0xFFFF]

    def write(self, address, value):
        self.mem[address & 0xFFFF] = value & 0xFF

    def vwrite(self, address, value):
        # Only $4000-$5FFF is screen memory.  Wrapping the address (as a
        # modulo does) made writes aimed at the zero page land on the top
        # rows of the screen, which the machine never does.
        if address < VRAM_LO or address > 0x5FFF:
            return
        bank = 1 if (self.prc & 1) else 0
        self.vram[bank][address - VRAM_LO] = value & 0xFF

    # -- flags -----------------------------------------------------------
    def flags8(self, value):
        self.z = (value & 0xFF) == 0
        self.n = bool(value & 0x80)

    def set_a(self, value):
        self.a = value & 0xFF
        self.flags8(self.a)

    def set_b(self, value):
        self.b = value & 0xFF
        self.flags8(self.b)

    def imm(self, value):
        self.set_a(value)


TRACE = []          # label, U, A, B -- filled when tracing is on
TRACING = False


def draw_column(cpu, entry='BF4A'):
    """One call of $BF4A: paint the column the zero page points at.

    $BE2D jumps straight to $BF5C for the second edge, with U, X, B and the
    column counter already loaded, so the prologue must be skippable.
    """
    m = cpu
    pc = entry
    while True:
        if TRACING:
            TRACE.append((pc, m.u, m.a, m.b))
        if pc == 'BF4A':
            m.imm(m.dp(0x36))              # LDA #... no: LDA <$36>
            m.set_a(m.dp(0x36))
            m.set_dp(0x35, m.a)            # STA <$35>
            m.set_dp(0x04, 0)              # CLR <$04>
            m.u = (m.dp(0x2B) << 8) | m.dp(0x2C)      # LDU <$2B>
            m.x = (m.dp(0x2F) << 8) | m.dp(0x30)      # LDX <$2F>
            m.x = (m.x + 1) & 0xFFFF                  # LEAX 1,X
            m.set_b(m.dp(0x39))                       # LDB <$39>
            pc = 'BF5C'
        elif pc == 'BF5C':
            m.z = (m.b == 0)               # LBEQ $C00E
            if m.z:
                return
            m.set_dp(0x18, m.b)            # STB <$18>
            pc = 'BF62'
        elif pc == 'BF62':
            if TRACING:
                TRACE.append(('CODECOL', m.dp(0x35), m.dp(0x18),
                              m.read(m.x)))
            m.set_b(m.read(m.x))           # LDB ,X
            if m.b & 0x40:                 # BITB $40 / LBNE $C00F
                pc = 'C00F'
            else:
                m.set_b(m.b & 0x3F)        # ANDB $3F
                if m.b != 0:               # BNE $BF98
                    pc = 'BF98'
                else:
                    pc = 'BF6E'
        elif pc == 'BF6E':
            m.set_a(m.dp(0x35))            # LDA <$35>
            # CMPA #$28 sets the carry on a borrow (A < 40); BCC branches
            # when the carry is clear.
            m.c = m.a < 0x28
            if not m.c:
                pc = 'BF7C'
            else:
                m.vwrite(m.u, 0)           # CLR ,U
                m.z = m.dp(0x35) == 0      # TST <$35> / LBEQ $C03B
                if m.z:
                    pc = 'C03B'
                else:
                    pc = 'BF7C'
        elif pc == 'BF7C':
            m.u = (m.u - 1) & 0xFFFF       # LEAU -1,U
            m.set_b(0xFF)                  # LDB #$FF
            m.vwrite(m.u, m.b)             # STB ,U
            m.prc &= 0xFE                  # colour plane
            m.set_a(m.dp(0x1D))            # LDA <$1D>
            m.vwrite(m.u, m.a)             # STA ,U
            m.prc |= 0x01                  # shape plane again
            pc = 'BFF1'
        elif pc == 'BF98':
            m.set_a(0x28)                  # LDA #$28
            if m.read(m.x) & 0x80:         # TST ,X / BMI $BF9F
                pass
            else:
                m.set_a((-m.a) & 0xFF)     # NEGA
            m.set_dp(0x26, m.a)            # STA <$26>
            m.set_b(m.dp(0x35))            # LDB <$35>
            m.c = m.b < 0x28               # CMPB #$28 sets the carry on borrow
            if TRACING:
                TRACE.append(('CMP', m.dp(0x35), int(m.c), m.u))
            if not m.c:                    # BCC $BFC1
                pc = 'BFC1'
            else:
                pc = 'BFA7'
        elif pc == 'BFA7':
            # PSHS $40: bit 6 of the mask is U, not A.  The routine saves the
            # video pointer around the clear loop, which is exactly what puts
            # the edge back where it started.
            m.stack.append(m.u)
            m.set_b(m.read(m.x) & 0x3F)    # LDB ,X / ANDB $3F
            m.set_b((m.b << 1) & 0xFF)     # ASLB
            if m.b != 0x04:                # CMPB #$04 / BEQ $BFB4
                m.set_b(0x08)              # LDB #$08
            pc = 'BFB4'
        elif pc == 'BFB4':
            m.vwrite(m.u, 0)               # CLR ,U
            m.u = (m.u + signed(m.a)) & 0xFFFF     # LEAU A,U  (A is a signed byte)
            m.set_b(m.b - 1)               # DECB / BNE $BFB4
            if m.b != 0:
                pc = 'BFB4'
            else:
                m.z = m.dp(0x35) == 0      # TST <$35> / BEQ $C039
                if m.z:
                    pc = 'C039'
                else:
                    pc = 'BFBF'
        elif pc == 'BFBF':
            m.u = m.stack.pop() & 0xFFFF   # PULS $40
            pc = 'BFC1'
        elif pc == 'BFC1':
            m.u = (m.u - 1) & 0xFFFF       # LEAU -1,U
            m.set_b(0x80)                  # LDB #$80
            m.set_dp(0x16, m.b)            # STB <$16>
            pc = 'BFC7'
        elif pc == 'BFC7':
            if TRACING:
                TRACE.append(('MASK', m.dp(0x35), m.dp(0x16), m.u))
            m.set_a(m.dp(0x16))            # LDA <$16>
            if m.read(m.x) & 0x02:         # BITB $02 / BEQ $BFD3
                m.set_dp(0x16, m.dp(0x16) >> 1)   # LSR <$16>
                m.set_a(m.a | m.dp(0x16))         # ORA <$16>
            m.vwrite(m.u, m.a)             # STA ,U
            m.prc &= 0xFE                  # colour plane
            m.set_a(m.dp(0x1D))
            m.vwrite(m.u, m.a)
            m.prc |= 0x01
            m.set_a(m.dp(0x26))            # LDA <$26>
            m.u = (m.u + signed(m.a)) & 0xFFFF    # LEAU A,U
            old = m.dp(0x16)               # LSR <$16> / BCC $BFC7
            m.set_dp(0x16, old >> 1)
            m.c = bool(old & 0x01)
            if not m.c:                    # BCC: branch when carry is clear
                pc = 'BFC7'
            else:
                pc = 'BFF1'
        elif pc == 'BFF1':
            if m.dp(0x04) == 0:            # TST <$04> / BNE $BFF8
                # JSR $C3AD draws the level's side pattern; it does not touch
                # the ground edge, so the port skips it.
                pass
            m.set_a(m.dp(0x35))            # LDA <$35>
            m.a = (m.a + 1) & 0xFF         # INCA
            m.c = m.a < 0x29               # CMPA #$29 / BCC $C00E
            if not m.c:
                return
            m.set_dp(0x35, m.a)            # STA <$35>
            m.u = (m.u + 2) & 0xFFFF       # LEAU 2,U
            if TRACING:
                TRACE.append(('COL', m.u, m.dp(0x35), 0))
            m.set_dp(0x18, m.dp(0x18) - 1)  # DEC <$18> / LBNE $BF62
            if m.dp(0x18) != 0:
                pc = 'BF62'
            else:
                m.x = (m.x + 1) & 0xFFFF   # LEAX 1,X
                pc = 'BF5A'
        elif pc == 'BF5A':
            m.set_b(m.read(m.x))           # LDB ,X+
            m.x = (m.x + 1) & 0xFFFF
            pc = 'BF5C'
        elif pc == 'C039':
            m.stack.pop()                  # LEAS 2,S
            pc = 'C03B'
        elif pc == 'C03B':
            m.set_dp(0x02, (m.u >> 8) & 0xFF)   # STU <$02>
            m.set_dp(0x03, m.u & 0xFF)
            m.u = (m.u - 1) & 0xFFFF       # LEAU -1,U
            pc = 'BFF1'
        elif pc == 'C00F':
            m.set_b(m.b & 0x3F)            # ANDB $3F / BEQ $C076
            if m.b == 0:
                pc = 'C076'
            else:
                pc = 'C013'
        elif pc == 'C013':
            m.set_dp(0x14, m.b)            # STB <$14>
            m.set_a(0x28)                  # LDA #$28
            if not (m.read(m.x) & 0x80):   # TST ,X / BMI $C01C
                m.set_a((-m.a) & 0xFF)     # NEGA
            m.set_b(m.dp(0x35))            # LDB <$35>
            m.c = m.b < 0x28               # CMPB #$28 / BCC $C043
            if not m.c:
                pc = 'C043'
            else:
                pc = 'C022'
        elif pc == 'C022':
            m.set_b(0x08)                  # LDB #$08
            m.set_dp(0x16, m.b)            # STB <$16>
            m.stack.append(m.u)            # PSHS $40
            pc = 'C028'
        elif pc == 'C028':
            m.set_b(m.dp(0x14))            # LDB <$14>
            pc = 'C02A'
        elif pc == 'C02A':
            m.vwrite(m.u, 0)               # CLR ,U
            m.u = (m.u + signed(m.a)) & 0xFFFF     # LEAU A,U
            m.set_b(m.b - 1)               # DECB / BNE $C02A
            if m.b != 0:
                pc = 'C02A'
            else:
                m.set_dp(0x16, m.dp(0x16) - 1)   # DEC <$16> / BNE $C028
                if m.dp(0x16) != 0:
                    pc = 'C028'
                else:
                    if m.dp(0x35) != 0:    # TST <$35> / BNE $C041
                        pc = 'C041'
                    else:
                        pc = 'C039'
        elif pc == 'C041':
            m.u = m.stack.pop() & 0xFFFF   # PULS $40
            pc = 'C043'
        elif pc == 'C043':
            m.u = (m.u - 1) & 0xFFFF       # LEAU -1,U
            m.set_b(m.dp(0x14))            # LDB <$14>
            m.set_dp(0x17, m.b)            # STB <$17>
            m.set_b(0x80)                  # LDB #$80
            m.set_dp(0x16, m.b)            # STB <$16>
            pc = 'C04D'
        elif pc == 'C04D':
            m.set_b(m.dp(0x16))            # LDB <$16>
            m.vwrite(m.u, m.b)             # STB ,U
            m.prc &= 0xFE                  # colour plane
            m.set_b(m.dp(0x1D))
            m.vwrite(m.u, m.b)             # STB ,U
            m.prc |= 0x01
            m.u = (m.u + signed(m.a)) & 0xFFFF     # LEAU A,U
            m.set_dp(0x17, m.dp(0x17) - 1)  # DEC <$17> / BNE $C04D
            if m.dp(0x17) != 0:
                pc = 'C04D'
            else:
                m.set_b(m.dp(0x14))        # LDB <$14>
                m.set_dp(0x17, m.b)        # STB <$17>
                old = m.dp(0x16)           # LSR <$16> / BCC $C04D
                m.set_dp(0x16, old >> 1)
                m.c = bool(old & 0x01)
                if not m.c:                # BCC branches when carry is clear
                    pc = 'C04D'
                else:
                    pc = 'BFF1'
        elif pc == 'C076':
            m.set_a(0x28)                  # LDA #$28
            if not (m.read(m.x) & 0x80):   # TST ,X / BMI $C07D
                m.set_a((-m.a) & 0xFF)     # NEGA
            m.set_b(m.dp(0x35))            # LDB <$35>
            m.c = m.b < 0x28               # CMPB #$28 / BCC $C098
            if not m.c:
                pc = 'C098'
            else:
                pc = 'C083'
        elif pc == 'C083':
            m.set_b(m.dp(0x18))            # LDB <$18>
            m.stack.append(m.u)            # PSHS $40
            pc = 'C087'
        elif pc == 'C087':
            m.vwrite(m.u, 0)               # CLR ,U
            m.u = (m.u + signed(m.a)) & 0xFFFF     # LEAU A,U
            m.set_b(m.b - 1)               # DECB / BNE $C087
            if m.b != 0:
                pc = 'C087'
            else:
                if m.dp(0x35) != 0:        # TST <$35> / BNE $C096
                    pc = 'C096'
                else:
                    m.stack.pop()          # LEAS 2,S
                    pc = 'C0BA'
        elif pc == 'C096':
            m.u = m.stack.pop() & 0xFFFF   # PULS $40
            pc = 'C098'
        elif pc == 'C098':
            m.u = (m.u - 1) & 0xFFFF       # LEAU -1,U
            pc = 'C09A'
        elif pc == 'C09A':
            m.set_b(0x80)                  # LDB #$80
            m.vwrite(m.u, m.b)             # STB ,U
            m.prc &= 0xFE                  # colour plane
            m.set_b(m.dp(0x1D))
            m.vwrite(m.u, m.b)             # STB ,U
            m.prc |= 0x01
            m.u = (m.u + signed(m.a)) & 0xFFFF     # LEAU A,U
            m.set_dp(0x18, m.dp(0x18) - 1)  # DEC <$18> / BNE $C09A
            if m.dp(0x18) != 0:
                pc = 'C09A'
            else:
                m.u = (m.u + 1) & 0xFFFF   # LEAU 1,U
                pc = 'C0BA'
        elif pc == 'C0BA':
            m.x = (m.x + 1) & 0xFFFF       # LEAX 1,X
            pc = 'BF5A'
        else:
            raise RuntimeError(f"unhandled label {pc}")


def build_banks(mem):
    """Run $A4A6: the mirrored banks levels 6-9 read backwards from."""
    for top, bottom, dest in ((0xB409, 0xAF7B, 0xCD9B),
                              (0xB764, 0xB462, 0xD601)):
        x = top
        u = dest
        while True:
            a = mem[x - 1]
            x -= 1
            if a:
                a ^= 0x80
            b = mem[x - 1]
            x -= 1
            mem[u] = b
            mem[u + 1] = a
            u += 2
            if not x > bottom:
                break
        mem[u] = 0


def load_level_state(mem, level):
    """Fill the zero page exactly as the level initialiser $BD2F does."""
    levels = json.load(open(os.path.join(
        ROOT, "work/reference/data/levels.json")))
    entry = levels["levels"][level - 1]
    streams = {s["edge"]: s["address"] for s in entry["streams"]}
    first = streams["edge1"]
    second = streams.get("edge2", 0)
    mem[0xCC2F] = first >> 8
    mem[0xCC30] = first & 0xFF
    mem[0xCC39] = mem[first]
    mem[0xCC33] = second >> 8
    mem[0xCC34] = second & 0xFF
    if second:
        mem[0xCC3A] = mem[second]
    mem[0xCC2B] = entry["vram1"] >> 8
    mem[0xCC2C] = entry["vram1"] & 0xFF
    mem[0xCC2D] = entry["vram2"] >> 8
    mem[0xCC2E] = entry["vram2"] & 0xFF
    mem[0xCC1D] = entry["colour_byte"]
    mem[0xCC36] = SCREEN_WIDTH
    mem[0xCC35] = SCREEN_WIDTH
    mem[0xCC37] = SCREEN_WIDTH


def draw_frame(cpu):
    """One call of $BE2D, single-edge case, without the object spawning."""
    m = cpu
    m.set_dp(0x31, m.dp(0x2F))                  # LDX <$2F> / STX <$31>
    m.set_dp(0x32, m.dp(0x30))
    second = (m.dp(0x33) << 8) | m.dp(0x34)
    if second != 0:                             # LDX <$33> / BEQ $BE7F
        m.set_dp(0x35, m.dp(0x37))              # LDA <$37> / STA <$35>
        m.u = (m.dp(0x2D) << 8) | m.dp(0x2E)    # LDU <$2D>
        m.x = (second + 1) & 0xFFFF             # LEAX 1,X
        m.set_b(m.dp(0x3A))                     # LDB <$3A>
        m.set_dp(0x04, 1)                       # LDA #$01 / STA <$04>
        draw_column(m, 'BF5C')                  # JSR $BF5C
        if m.dp(0x37) != 0:                     # LDA <$37> / BEQ $BE56
            m.set_dp(0x37, m.dp(0x37) - 1)      # DEC <$37>
            u = ((m.dp(0x2D) << 8) | m.dp(0x2E)) - 1
            m.set_dp(0x2D, (u >> 8) & 0xFF)     # LEAU -1,U / STU <$2D>
            m.set_dp(0x2E, u & 0xFF)
        else:
            m.set_dp(0x2D, m.dp(0x02))          # LDU <$02> / STU <$2D>
            m.set_dp(0x2E, m.dp(0x03))
            x = second
            if (m.read((x + 1) & 0xFFFF) & 0x7F) == 0x40:
                x = (x + 2) & 0xFFFF
                m.set_dp(0x3A, m.read(x))
            m.set_dp(0x3A, (m.dp(0x3A) - 1) & 0xFF)     # DEC <$3A>
            if m.dp(0x3A) == 0:
                x = (x + 2) & 0xFFFF
                m.set_dp(0x3A, m.read(x))               # LDA ,X / STA <$3A>
                if m.dp(0x3A) == 0:
                    m.set_dp(0x37, 0x28)                # LDA #$28 / STA <$37>
                    x = 0                               # LDX #0
            m.set_dp(0x33, (x >> 8) & 0xFF)             # STX <$33>
            m.set_dp(0x34, x & 0xFF)
    if m.dp(0x04) == 0:
        m.set_dp(0x04, 0)
    draw_column(m)                              # JSR $BF4A
    if m.dp(0x36) != 0:                         # LDA <$36> / BEQ $BE9A
        m.set_dp(0x36, m.dp(0x36) - 1)          # DEC <$36>
        u = ((m.dp(0x2B) << 8) | m.dp(0x2C)) - 1
        m.set_dp(0x2B, (u >> 8) & 0xFF)         # LDU <$2B> / LEAU -1,U / STU <$2B>
        m.set_dp(0x2C, u & 0xFF)
        return
    m.set_dp(0x2B, m.dp(0x02))                  # LDU <$02> / STU <$2B>
    m.set_dp(0x2C, m.dp(0x03))
    x = (m.dp(0x2F) << 8) | m.dp(0x30)          # LDX <$2F>
    if (m.read((x + 1) & 0xFFFF) & 0x7F) == 0x40:
        x = (x + 2) & 0xFFFF                    # LEAX 2,X
        m.set_dp(0x39, m.read(x))               # LDA ,X / STA <$39>
    m.set_dp(0x39, (m.dp(0x39) - 1) & 0xFF)     # DEC <$39> / BNE $BEF8
    if m.dp(0x39) == 0:
        x = (x + 2) & 0xFFFF                    # LEAX 2,X
        m.set_dp(0x39, m.read(x))               # LDA ,X / STA <$39>
    if x == 0xB08B:                            # CMPX $B08B / BNE $BEF8
        # The stream has run into the second region: the ceiling starts
        # there, with its own base and counter.
        m.set_dp(0x33, 0xB4)                    # LDU $B462 / STU <$33>
        m.set_dp(0x34, 0x62)
        m.set_dp(0x3A, m.read(0xB462))          # LDA ,U / STA <$3A>
        m.set_dp(0x2D, 0x42)                    # LDU $42A8 / STU <$2D>
        m.set_dp(0x2E, 0xA8)
        m.set_dp(0x37, 0x28)                    # LDA #$28 / STA <$37>
    m.set_dp(0x2F, (x >> 8) & 0xFF)             # STX <$2F>
    m.set_dp(0x30, x & 0xFF)


def signed(value):
    return value - 256 if value & 0x80 else value


def profile_from_vram(vram, colour):
    """Ground and ceiling row for every pixel column of the shape plane."""
    shape = vram[1]
    ground = [None] * (SCREEN_WIDTH * 8)
    ceiling = [None] * (SCREEN_WIDTH * 8)
    for col8 in range(SCREEN_WIDTH):
        first = [None] * 8
        last = [None] * 8
        for row in range(SCREEN_ROWS):
            bits = shape[row * SCREEN_WIDTH + col8]
            if not bits:
                continue
            for bit in range(8):
                if bits & (0x80 >> bit):
                    if first[bit] is None:
                        first[bit] = row
                    last[bit] = row
        for bit in range(8):
            ground[col8 * 8 + bit] = last[bit]
            if (first[bit] is not None and last[bit] is not None and
                    last[bit] - first[bit] > 12):
                ceiling[col8 * 8 + bit] = first[bit]
    return ground, ceiling


def compare(level, calls, binary, base):
    """Run the ROM code and the port for the same calls, diff the shape bank."""
    import rom_terrain as rt
    rom = rt.Rom(binary, base)
    rom.build_banks()
    rom.set_level(level)
    for _ in range(calls):
        rom.call(0xBE2D)
    harness = bytes(rom.m.banks[1])

    mem = bytearray(0x10000)
    mem[base:base + len(binary)] = binary
    vram = {0: bytearray(VRAM_SIZE), 1: bytearray(VRAM_SIZE)}
    build_banks(mem)
    load_level_state(mem, level)
    cpu = Cpu(mem, vram)
    for _ in range(calls):
        draw_frame(cpu)
    port = bytes(vram[1])

    diff = [i for i in range(SCREEN_WIDTH * SCREEN_ROWS) if harness[i] != port[i]]
    print(f"{calls} appels : {len(diff)} octets differents")
    for i in diff[:8]:
        print(f"  ligne {i // 40:3d} colonne {i % 40:2d} : "
              f"harness {harness[i]:02X}  port {port[i]:02X}")
    return len(diff)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--level", type=int, default=1)
    parser.add_argument("--columns", type=int, default=40)
    parser.add_argument("--compare", type=int, default=0,
                        help="compare this many calls with the ROM harness")
    parser.add_argument("--binary",
                        default=os.path.join(ROOT, "work/extract/PULSAR.bin"))
    args = parser.parse_args()

    binary, base = load(args.binary)
    if args.compare:
        compare(args.level, args.compare, binary, base)
        return
    mem = bytearray(0x10000)
    mem[base:base + len(binary)] = binary
    vram = {0: bytearray(VRAM_SIZE), 1: bytearray(VRAM_SIZE)}

    build_banks(mem)
    load_level_state(mem, args.level)

    cpu = Cpu(mem, vram)
    for _ in range(args.columns):
        draw_column(cpu)
        mem[0xCC36] = (mem[0xCC36] - 1) & 0xFF
        base_address = (mem[0xCC2B] | (mem[0xCC2C] << 8)) - 1
        mem[0xCC2B] = base_address >> 8
        mem[0xCC2C] = base_address & 0xFF

    ground, ceiling = profile_from_vram(vram, mem[0xCC1D])
    print("derniere colonne dessinee :",
          [(x, ground[x]) for x in range(312, 320)])
    print("first byte column rows:", ground[0:8])


if __name__ == "__main__":
    main()
