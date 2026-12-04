#!/usr/bin/env python3
"""Motorola 6809 interpreter — *offline analysis tool only*.

This is not part of the port and never will be: it exists to run the original
binaries in a controlled environment so that the game's data (screens, sprites,
tables) can be recovered exactly instead of guessed from a static disassembly.

Instruction decoding is delegated to d6809.decode() so the disassembler and the
interpreter can never disagree about the instruction set.
"""

import d6809

C, V, Z, N, I, H, F, E = 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
REGS = ("X", "Y", "U", "S")

# Operands that are 16 bits wide: used for the ,X+ / ,-X auto increment size.
WORD_OPS = {
    "LDD", "STD", "LDX", "STX", "LDU", "STU", "LDY", "STY", "LDS", "STS",
    "ADDD", "SUBD", "CMPD", "CMPX", "CMPY", "CMPU", "CMPS",
}

# 8-bit read/modify/write and load/store mnemonics, mapped to (operation,
# accumulator).  Explicit rather than derived: the table is small and this is
# the place where a subtle mistake would silently corrupt every result.
MEM8 = {
    "SUBA": ("SUB", "A"), "SUBB": ("SUB", "B"),
    "CMPA": ("CMP", "A"), "CMPB": ("CMP", "B"),
    "SBCA": ("SBC", "A"), "SBCB": ("SBC", "B"),
    "ANDA": ("AND", "A"), "ANDB": ("AND", "B"),
    "BITA": ("BIT", "A"), "BITB": ("BIT", "B"),
    "LDA": ("LD", "A"), "LDB": ("LD", "B"),
    "STA": ("ST", "A"), "STB": ("ST", "B"),
    "EORA": ("EOR", "A"), "EORB": ("EOR", "B"),
    "ADCA": ("ADC", "A"), "ADCB": ("ADC", "B"),
    "ORA": ("OR", "A"), "ORB": ("OR", "B"),
    "ADDA": ("ADD", "A"), "ADDB": ("ADD", "B"),
    "NEG": ("NEG", None), "COM": ("COM", None), "LSR": ("LSR", None),
    "ROR": ("ROR", None), "ASR": ("ASR", None), "ASL": ("ASL", None),
    "ROL": ("ROL", None), "DEC": ("DEC", None), "INC": ("INC", None),
    "TST": ("TST", None), "CLR": ("CLR", None),
}


class IllegalInstruction(Exception):
    pass


class Halt(Exception):
    """Raised on SWI / CWAI / SYNC: the harness stops and reports."""


class CPU:
    def __init__(self, read, write):
        self.read = read          # read(addr) -> byte
        self.write = write        # write(addr, byte)
        self.read_mem = bytearray(0x10000)  # instruction fetch window
        self.d = 0
        self.x = 0
        self.y = 0
        self.u = 0
        self.s = 0x1FFF
        self.pc = 0
        self.dp = 0
        self.cc = 0x50            # I and F set after reset
        self.steps = 0

    # ---- register helpers ------------------------------------------------
    def get_a(self):
        return (self.d >> 8) & 0xFF

    def get_b(self):
        return self.d & 0xFF

    def set_a(self, v):
        self.d = (self.d & 0x00FF) | ((v & 0xFF) << 8)

    def set_b(self, v):
        self.d = (self.d & 0xFF00) | (v & 0xFF)

    def get_reg(self, code):
        table = {0: self.d, 1: self.x, 2: self.y, 3: self.u, 4: self.s,
                 5: self.pc, 8: self.get_a(), 9: self.get_b(),
                 0xA: self.cc, 0xB: self.dp}
        if code not in table:
            raise IllegalInstruction(f"bad register code {code}")
        return table[code]

    def set_reg(self, code, v):
        if code == 0:
            self.d = v & 0xFFFF
        elif code == 1:
            self.x = v & 0xFFFF
        elif code == 2:
            self.y = v & 0xFFFF
        elif code == 3:
            self.u = v & 0xFFFF
        elif code == 4:
            self.s = v & 0xFFFF
        elif code == 5:
            self.pc = v & 0xFFFF
        elif code == 8:
            self.set_a(v)
        elif code == 9:
            self.set_b(v)
        elif code == 0xA:
            self.cc = v & 0xFF
        elif code == 0xB:
            self.dp = v & 0xFF
        else:
            raise IllegalInstruction(f"bad register code {code}")

    # ---- flags -----------------------------------------------------------
    def set_flag(self, flag, on):
        if on:
            self.cc |= flag
        else:
            self.cc &= ~flag & 0xFF

    def flag(self, flag):
        return bool(self.cc & flag)

    def set_nz8(self, v):
        self.set_flag(Z, (v & 0xFF) == 0)
        self.set_flag(N, bool(v & 0x80))

    def set_nz16(self, v):
        self.set_flag(Z, (v & 0xFFFF) == 0)
        self.set_flag(N, bool(v & 0x8000))

    # ---- memory ----------------------------------------------------------
    def read8(self, addr):
        return self.read(addr & 0xFFFF)

    def write8(self, addr, value):
        self.write(addr & 0xFFFF, value & 0xFF)

    def read16(self, addr):
        return (self.read8(addr) << 8) | self.read8(addr + 1)

    def write16(self, addr, value):
        self.write8(addr, (value >> 8) & 0xFF)
        self.write8(addr + 1, value & 0xFF)

    # ---- stack -----------------------------------------------------------
    def push8(self, v):
        self.s = (self.s - 1) & 0xFFFF
        self.write8(self.s, v)

    def push16(self, v):
        self.push8(v & 0xFF)
        self.push8((v >> 8) & 0xFF)

    def pop8(self):
        v = self.read8(self.s)
        self.s = (self.s + 1) & 0xFFFF
        return v

    def pop16(self):
        hi = self.pop8()
        lo = self.pop8()
        return (hi << 8) | lo

    # ---- arithmetic ------------------------------------------------------
    def add8(self, a, b, carry=0):
        r = a + b + carry
        self.set_flag(H, ((a & 0x0F) + (b & 0x0F) + carry) > 0x0F)
        self.set_flag(C, r > 0xFF)
        self.set_flag(V, bool((~(a ^ b) & (a ^ r)) & 0x80))
        r &= 0xFF
        self.set_nz8(r)
        return r

    def sub8(self, a, b, carry=0):
        r = a - b - carry
        self.set_flag(H, ((a & 0x0F) - (b & 0x0F) - carry) < 0)
        self.set_flag(C, r < 0)
        self.set_flag(V, bool(((a ^ b) & (a ^ r)) & 0x80))
        r &= 0xFF
        self.set_nz8(r)
        return r

    def add16(self, a, b):
        r = a + b
        self.set_flag(C, r > 0xFFFF)
        self.set_flag(V, bool((~(a ^ b) & (a ^ r)) & 0x8000))
        r &= 0xFFFF
        self.set_nz16(r)
        return r

    def sub16(self, a, b):
        r = a - b
        self.set_flag(C, r < 0)
        self.set_flag(V, bool(((a ^ b) & (a ^ r)) & 0x8000))
        r &= 0xFFFF
        self.set_nz16(r)
        return r

    def shift(self, kind, v):
        carry = 1 if self.flag(C) else 0
        if kind == "LSR":
            c = v & 1
            r = (v >> 1) & 0xFF
        elif kind == "ROR":
            c = v & 1
            r = ((v >> 1) | (carry << 7)) & 0xFF
        elif kind == "ASR":
            c = v & 1
            r = ((v >> 1) | (v & 0x80)) & 0xFF
        elif kind == "ASL":
            c = (v >> 7) & 1
            r = (v << 1) & 0xFF
        elif kind == "ROL":
            c = (v >> 7) & 1
            r = ((v << 1) | carry) & 0xFF
        else:
            raise IllegalInstruction(f"shift {kind}")
        self.set_flag(C, c)
        self.set_nz8(r)
        self.set_flag(V, self.flag(N) != self.flag(C))
        return r

    def unary(self, kind, v):
        if kind == "NEG":
            r = (-v) & 0xFF
            self.set_flag(C, v != 0)
            self.set_flag(V, v == 0x80)
            self.set_nz8(r)
            return r
        if kind == "COM":
            r = (~v) & 0xFF
            self.set_flag(V, False)
            self.set_flag(C, True)
            self.set_nz8(r)
            return r
        if kind in ("LSR", "ROR", "ASR", "ASL", "ROL"):
            return self.shift(kind, v)
        if kind == "DEC":
            r = (v - 1) & 0xFF
            self.set_flag(V, v == 0x80)
            self.set_nz8(r)
            return r
        if kind == "INC":
            r = (v + 1) & 0xFF
            self.set_flag(V, v == 0x7F)
            self.set_nz8(r)
            return r
        if kind == "TST":
            self.set_flag(V, False)
            self.set_flag(C, False)
            self.set_nz8(v)
            return v
        if kind == "CLR":
            self.set_flag(V, False)
            self.set_flag(C, False)
            self.set_nz8(0)
            return 0
        raise IllegalInstruction(f"unary {kind}")

    # ---- addressing ------------------------------------------------------
    def index_ea(self, raw, size):
        off = 2 if raw and raw[0] in (0x10, 0x11) else 1
        pb = raw[off]
        ea = self._index_ea(raw, size)
        if pb & 0x90 == 0x90:          # indirect: [ ... ]
            ea = self.read16(ea)
        return ea

    def _index_ea(self, raw, size):
        # A 0x10/0x11 page prefix shifts the post-byte by one.
        off = 2 if raw and raw[0] in (0x10, 0x11) else 1
        pb = raw[off]
        extra = raw[off + 1:]
        reg = REGS[(pb >> 5) & 3]
        name = reg.lower()
        if not pb & 0x80:
            off = pb & 0x1F
            if off & 0x10:
                off -= 0x20
            return (getattr(self, name) + off) & 0xFFFF
        mode = pb & 0x0F
        base = getattr(self, name)
        if mode == 0x0:                     # ,R+
            setattr(self, name, (base + size) & 0xFFFF)
            return base
        if mode == 0x1:                     # ,R++
            # The double increment is always 2, regardless of the operand size.
            setattr(self, name, (base + 2) & 0xFFFF)
            return base
        if mode == 0x2:                     # ,-R
            base = (base - size) & 0xFFFF
            setattr(self, name, base)
            return base
        if mode == 0x3:                     # ,--R
            base = (base - 2) & 0xFFFF
            setattr(self, name, base)
            return base
        if mode == 0x4:
            return base
        if mode == 0x5:
            off = self.get_b()
            if off & 0x80:
                off -= 0x100
            return (base + off) & 0xFFFF
        if mode == 0x6:
            off = self.get_a()
            if off & 0x80:
                off -= 0x100
            return (base + off) & 0xFFFF
        if mode == 0x8:
            # n8,R : 8-bit two's complement offset (-128..+127)
            off = extra[0]
            if off & 0x80:
                off -= 0x100
            return (base + off) & 0xFFFF
        if mode == 0x9:
            # n16,R : 16-bit two's complement offset
            off = (extra[0] << 8) | extra[1]
            if off & 0x8000:
                off -= 0x10000
            return (base + off) & 0xFFFF
        if mode == 0xB:
            return (base + self.d) & 0xFFFF
        if mode == 0xC:
            off = extra[0]
            if off & 0x80:
                off -= 0x100
            return (self.pc + off) & 0xFFFF
        if mode == 0xD:
            off = (extra[0] << 8) | extra[1]
            if off & 0x8000:
                off -= 0x10000
            return (self.pc + off) & 0xFFFF
        if mode == 0xF:
            return (extra[0] << 8) | extra[1]
        raise IllegalInstruction(f"indexed mode {pb:#04x}")

    # ---- interrupts ------------------------------------------------------
    def irq(self):
        """Take an IRQ: push the machine state and vector through $FFF8."""
        if self.flag(I):
            return False
        self.set_flag(E, True)
        self.set_flag(I, True)
        self.push16(self.pc)
        self.push16(self.u)
        self.push16(self.y)
        self.push16(self.x)
        self.push8(self.dp)
        self.push8(self.get_b())
        self.push8(self.get_a())
        self.push8(self.cc)
        vector = (self.read8(0xFFF8) << 8) | self.read8(0xFFF9)
        self.pc = vector
        return True

    def irq_pending(self):
        return not self.flag(I)

    # ---- execution -------------------------------------------------------
    def step(self):
        insn = d6809.decode(self.read_mem, self.pc, self.pc)
        raw = insn.raw
        if insn.mnem == "FCB":
            raise IllegalInstruction(f"invalid opcode at {self.pc:04X}")
        self.last_insn = insn
        self.pc = (self.pc + len(raw)) & 0xFFFF
        self.steps += 1
        self.execute(insn, raw)

    def execute(self, insn, raw):
        m = insn.mnem
        mode = insn.mode
        size = 2 if m in WORD_OPS else 1
        # A 0x10/0x11 page prefix puts the operand one byte further out.
        off = 2 if raw and raw[0] in (0x10, 0x11) else 1

        if m in ("LEAX", "LEAY", "LEAS", "LEAU"):
            ea = self.index_ea(raw, 1)
            setattr(self, m[-1].lower(), ea)
            self.set_flag(Z, ea == 0)
            return
        if mode == d6809.INH:
            self.exec_inherent(m)
            return
        if mode == d6809.IMM8:
            self.exec_imm8(m, raw[off])
            return
        if mode == d6809.IMM16:
            self.exec_imm16(m, (raw[off] << 8) | raw[off + 1])
            return
        if mode in (d6809.REL, d6809.REL16):
            self.exec_branch(m, insn.targets.pop())
            return
        if mode == d6809.DIR:
            ea = (self.dp << 8) | raw[off]
        elif mode == d6809.EXT:
            ea = (raw[off] << 8) | raw[off + 1]
        elif mode == d6809.IDX:
            ea = self.index_ea(raw, size)
        else:
            raise IllegalInstruction(f"mode {mode} for {m}")
        self.exec_memory(m, ea)

    # -- branches ----------------------------------------------------------
    def exec_branch(self, m, target):
        if m.startswith("LB"):
            name = m[2:]
        elif m.startswith("B"):
            name = m[1:]
        else:
            name = m
        if name == "SR":
            self.push16(self.pc)
            self.pc = target
            return
        cond = {
            "RA": True, "RN": False,
            "HI": not self.flag(C) and not self.flag(Z),
            "LS": self.flag(C) or self.flag(Z),
            "CC": not self.flag(C), "HS": not self.flag(C),
            "CS": self.flag(C), "LO": self.flag(C),
            "NE": not self.flag(Z), "EQ": self.flag(Z),
            "VC": not self.flag(V), "VS": self.flag(V),
            "PL": not self.flag(N), "MI": self.flag(N),
            "GE": self.flag(N) == self.flag(V),
            "LT": self.flag(N) != self.flag(V),
            "GT": not self.flag(Z) and self.flag(N) == self.flag(V),
            "LE": self.flag(Z) or self.flag(N) != self.flag(V),
        }[name]
        if cond:
            self.pc = target

    # -- inherent / immediate ---------------------------------------------
    def exec_inherent(self, m):
        if m == "NOP":
            return
        if m in ("SYNC", "CWAI", "SWI", "SWI2", "SWI3"):
            raise Halt(m)
        if m == "RTS":
            self.pc = self.pop16()
            return
        if m == "RTI":
            self.cc = self.pop8()
            self.set_a(self.pop8())
            self.set_b(self.pop8())
            self.dp = self.pop8()
            self.x = self.pop16()
            self.y = self.pop16()
            self.u = self.pop16()
            self.pc = self.pop16()
            return
        if m == "ABX":
            self.x = (self.x + self.get_b()) & 0xFFFF
            return
        if m == "MUL":
            self.d = self.get_a() * self.get_b()
            self.set_flag(C, bool(self.d & 0x80))
            self.set_flag(Z, self.d == 0)
            return
        if m == "SEX":
            self.set_a(0xFF if self.get_b() & 0x80 else 0x00)
            self.set_nz16(self.d)
            return
        if m == "DAA":
            a = self.get_a()
            cf = 1 if self.flag(C) else 0
            if self.flag(H) or (a & 0x0F) > 9:
                a = (a + 6) & 0xFF
            if cf or a > 0x99:
                a = (a + 0x60) & 0xFF
                self.set_flag(C, True)
            self.set_a(a)
            self.set_nz8(a)
            return
        if m[-1] in "AB" and m[:-1] in ("NEG", "COM", "LSR", "ROR", "ASR",
                                       "ASL", "ROL", "DEC", "INC", "TST",
                                       "CLR"):
            reg = m[-1]
            v = self.get_a() if reg == "A" else self.get_b()
            nv = self.unary(m[:-1], v)
            if reg == "A":
                self.set_a(nv)
            else:
                self.set_b(nv)
            return
        raise IllegalInstruction(f"inherent {m}")

    def exec_imm8(self, m, value):
        if m in ("TFR", "EXG"):
            src = (value >> 4) & 0xF
            dst = value & 0xF
            if m == "EXG":
                a, b = self.get_reg(src), self.get_reg(dst)
                self.set_reg(src, b)
                self.set_reg(dst, a)
            else:
                self.set_reg(dst, self.get_reg(src))
            return
        if m == "ORCC":
            self.cc |= value
            return
        if m == "ANDCC":
            self.cc &= value
            return
        if m in ("PSHS", "PSHU"):
            order = [(0x80, "pc"), (0x40, "u"), (0x20, "y"), (0x10, "x"),
                     (0x08, "dp"), (0x04, "b"), (0x02, "a"), (0x01, "cc")]
            for bit, what in order:
                if value & bit:
                    if what in ("dp", "cc", "b", "a"):
                        v = {"dp": self.dp, "cc": self.cc,
                             "b": self.get_b(), "a": self.get_a()}[what]
                        self.push8(v)
                    else:
                        self.push16(getattr(self, what))
            return
        if m in ("PULS", "PULU"):
            order = [(0x01, "cc"), (0x02, "a"), (0x04, "b"), (0x08, "dp"),
                     (0x10, "x"), (0x20, "y"), (0x40, "u"), (0x80, "pc")]
            for bit, what in order:
                if value & bit:
                    if what in ("dp", "cc", "b", "a"):
                        v = self.pop8()
                        if what == "dp":
                            self.dp = v
                        elif what == "cc":
                            self.cc = v
                        elif what == "a":
                            self.set_a(v)
                        else:
                            self.set_b(v)
                    else:
                        setattr(self, what, self.pop16())
            return
        op = MEM8.get(m)
        if op is not None and op[1] is not None:
            self.alu8(op[0], op[1], value)
            return
        raise IllegalInstruction(f"imm8 {m}")

    def exec_imm16(self, m, value):
        if m in ("LDX", "LDY", "LDU", "LDS", "LDD"):
            setattr(self, {"LDD": "d"}.get(m, m[-1].lower()), value)
            self.set_nz16(value)
            return
        if m in ("CMPX", "CMPY", "CMPU", "CMPS", "CMPD"):
            cur = {"CMPX": self.x, "CMPY": self.y, "CMPU": self.u,
                   "CMPS": self.s, "CMPD": self.d}[m]
            self.sub16(cur, value)
            return
        if m == "ADDD":
            self.d = self.add16(self.d, value)
            return
        if m == "SUBD":
            self.d = self.sub16(self.d, value)
            return
        raise IllegalInstruction(f"imm16 {m}")

    # -- memory operands ---------------------------------------------------
    def exec_memory(self, m, ea):
        if m == "JMP":
            self.pc = ea
            return
        if m == "JSR":
            self.push16(self.pc)
            self.pc = ea
            return

        if m in ("LDD", "STD", "LDX", "STX", "LDY", "STY", "LDU", "STU",
                 "LDS", "STS", "ADDD", "SUBD", "CMPD", "CMPX", "CMPY",
                 "CMPU", "CMPS"):
            if m.startswith("ST"):
                v = {"STD": self.d, "STX": self.x, "STY": self.y,
                     "STU": self.u, "STS": self.s}[m]
                self.write16(ea, v)
                self.set_nz16(v)
                return
            v = self.read16(ea)
            if m in ("LDX", "LDY", "LDU", "LDS", "LDD"):
                setattr(self, {"LDD": "d"}.get(m, m[-1].lower()), v)
                self.set_nz16(v)
            elif m in ("CMPD", "CMPX", "CMPY", "CMPU", "CMPS"):
                cur = {"CMPD": self.d, "CMPX": self.x, "CMPY": self.y,
                       "CMPU": self.u, "CMPS": self.s}[m]
                self.sub16(cur, v)
            elif m == "ADDD":
                self.d = self.add16(self.d, v)
            elif m == "SUBD":
                self.d = self.sub16(self.d, v)
            return

        op = MEM8.get(m)
        if op is None:
            raise IllegalInstruction(f"memory {m}")
        kind, reg = op
        if reg is None:
            self.write8(ea, self.unary(kind, self.read8(ea)))
            return
        self.alu8(kind, reg, self.read8(ea), ea)

    def alu8(self, kind, reg, value, ea=None):
        """8-bit ALU operation.  `ea` is the memory operand to store into;
        None means the value came from an immediate operand."""
        cur = self.get_a() if reg == "A" else self.get_b()
        if kind == "LD":
            new = value
            self.set_nz8(new)
        elif kind == "ST":
            if ea is None:
                raise IllegalInstruction("ST with immediate operand")
            self.write8(ea, cur)
            self.set_nz8(cur)
            return
        elif kind == "ADD":
            new = self.add8(cur, value)
        elif kind == "ADC":
            new = self.add8(cur, value, 1 if self.flag(C) else 0)
        elif kind == "SUB":
            new = self.sub8(cur, value)
        elif kind == "SBC":
            new = self.sub8(cur, value, 1 if self.flag(C) else 0)
        elif kind == "CMP":
            self.sub8(cur, value)
            return
        elif kind == "AND":
            new = cur & value
            self.set_flag(V, False)
            self.set_nz8(new)
        elif kind == "OR":
            new = cur | value
            self.set_flag(V, False)
            self.set_nz8(new)
        elif kind == "EOR":
            new = cur ^ value
            self.set_flag(V, False)
            self.set_nz8(new)
        elif kind == "BIT":
            self.set_flag(V, False)
            self.set_nz8(cur & value)
            return
        else:
            raise IllegalInstruction(f"alu8 {kind}")
        if reg == "A":
            self.set_a(new)
        else:
            self.set_b(new)
