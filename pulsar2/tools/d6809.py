#!/usr/bin/env python3
"""Motorola 6809 disassembler + recursive code walker.

Two layers:
  * decode()      : decode one instruction at a byte offset
  * walk()        : follow execution from an entry point, discover code,
                    branches, absolute operands and (optionally) inline data

The instruction table is explicit rather than algorithmic: the point is to be
readable and easy to audit against the MC6809 reference manual.
"""

IMM8, IMM16, DIR, EXT, IDX, REL, REL16, INH = range(8)

MODE_SIZE = {IMM8: 1, IMM16: 2, DIR: 1, EXT: 2, IDX: 1, REL: 1, REL16: 2,
             INH: 0}

REG5 = ("X", "Y", "U", "S")


class Insn:
    __slots__ = ("addr", "raw", "mnem", "mode", "operand", "targets")

    def __init__(self, addr, raw, mnem, mode, operand, targets):
        self.addr = addr
        self.raw = raw
        self.mnem = mnem
        self.mode = mode
        self.operand = operand
        self.targets = targets

    def __str__(self):
        return f"{self.addr:04X}  {self.raw.hex(' '):<10} {self.mnem:<6} {self.operand}".rstrip()

    @property
    def text(self):
        return f"{self.mnem} {self.operand}".rstrip()


def _t(base_ops, index_ops):
    """Build a page table: {opcode: (mnemonic, mode)}."""
    tbl = {}
    for op, (m, mode) in base_ops.items():
        tbl[op] = (m, mode)
    return tbl


# --- page 0 ---------------------------------------------------------------
P0 = {
    0x00: ("NEG", DIR), 0x03: ("COM", DIR), 0x04: ("LSR", DIR),
    0x06: ("ROR", DIR), 0x07: ("ASR", DIR), 0x08: ("ASL", DIR),
    0x09: ("ROL", DIR), 0x0A: ("DEC", DIR), 0x0C: ("INC", DIR),
    0x0D: ("TST", DIR), 0x0E: ("JMP", DIR), 0x0F: ("CLR", DIR),
    0x12: ("NOP", INH), 0x13: ("SYNC", INH),
    0x16: ("LBRA", REL16), 0x17: ("LBSR", REL16),
    0x19: ("DAA", INH), 0x1A: ("ORCC", IMM8), 0x1C: ("ANDCC", IMM8),
    0x1D: ("SEX", INH), 0x1E: ("EXG", IMM8), 0x1F: ("TFR", IMM8),
    0x20: ("BRA", REL), 0x21: ("BRN", REL), 0x22: ("BHI", REL),
    0x23: ("BLS", REL), 0x24: ("BCC", REL), 0x25: ("BCS", REL),
    0x26: ("BNE", REL), 0x27: ("BEQ", REL), 0x28: ("BVC", REL),
    0x29: ("BVS", REL), 0x2A: ("BPL", REL), 0x2B: ("BMI", REL),
    0x2C: ("BGE", REL), 0x2D: ("BLT", REL), 0x2E: ("BGT", REL),
    0x2F: ("BLE", REL),
    0x30: ("LEAX", IDX), 0x31: ("LEAY", IDX), 0x32: ("LEAS", IDX),
    0x33: ("LEAU", IDX),
    0x34: ("PSHS", IMM8), 0x35: ("PULS", IMM8),
    0x36: ("PSHU", IMM8), 0x37: ("PULU", IMM8),
    0x39: ("RTS", INH), 0x3A: ("ABX", INH), 0x3B: ("RTI", INH),
    0x3C: ("CWAI", IMM8), 0x3D: ("MUL", INH), 0x3F: ("SWI", INH),
    0x40: ("NEGA", INH), 0x43: ("COMA", INH), 0x44: ("LSRA", INH),
    0x46: ("RORA", INH), 0x47: ("ASRA", INH), 0x48: ("ASLA", INH),
    0x49: ("ROLA", INH), 0x4A: ("DECA", INH), 0x4C: ("INCA", INH),
    0x4D: ("TSTA", INH), 0x4F: ("CLRA", INH),
    0x50: ("NEGB", INH), 0x53: ("COMB", INH), 0x54: ("LSRB", INH),
    0x56: ("RORB", INH), 0x57: ("ASRB", INH), 0x58: ("ASLB", INH),
    0x59: ("ROLB", INH), 0x5A: ("DECB", INH), 0x5C: ("INCB", INH),
    0x5D: ("TSTB", INH), 0x5F: ("CLRB", INH),
    0x60: ("NEG", IDX), 0x63: ("COM", IDX), 0x64: ("LSR", IDX),
    0x66: ("ROR", IDX), 0x67: ("ASR", IDX), 0x68: ("ASL", IDX),
    0x69: ("ROL", IDX), 0x6A: ("DEC", IDX), 0x6C: ("INC", IDX),
    0x6D: ("TST", IDX), 0x6E: ("JMP", IDX), 0x6F: ("CLR", IDX),
    0x70: ("NEG", EXT), 0x73: ("COM", EXT), 0x74: ("LSR", EXT),
    0x76: ("ROR", EXT), 0x77: ("ASR", EXT), 0x78: ("ASL", EXT),
    0x79: ("ROL", EXT), 0x7A: ("DEC", EXT), 0x7C: ("INC", EXT),
    0x7D: ("TST", EXT), 0x7E: ("JMP", EXT), 0x7F: ("CLR", EXT),
    0x80: ("SUBA", IMM8), 0x81: ("CMPA", IMM8), 0x82: ("SBCA", IMM8),
    0x83: ("SUBD", IMM16), 0x84: ("ANDA", IMM8), 0x85: ("BITA", IMM8),
    0x86: ("LDA", IMM8), 0x88: ("EORA", IMM8), 0x89: ("ADCA", IMM8),
    0x8A: ("ORA", IMM8), 0x8B: ("ADDA", IMM8), 0x8C: ("CMPX", IMM16),
    0x8D: ("BSR", REL), 0x8E: ("LDX", IMM16),
    0x90: ("SUBA", DIR), 0x91: ("CMPA", DIR), 0x92: ("SBCA", DIR),
    0x93: ("SUBD", DIR), 0x94: ("ANDA", DIR), 0x95: ("BITA", DIR),
    0x96: ("LDA", DIR), 0x97: ("STA", DIR), 0x98: ("EORA", DIR),
    0x99: ("ADCA", DIR), 0x9A: ("ORA", DIR), 0x9B: ("ADDA", DIR),
    0x9C: ("CMPX", DIR), 0x9D: ("JSR", DIR), 0x9E: ("LDX", DIR),
    0x9F: ("STX", DIR),
    0xA0: ("SUBA", IDX), 0xA1: ("CMPA", IDX), 0xA2: ("SBCA", IDX),
    0xA3: ("SUBD", IDX), 0xA4: ("ANDA", IDX), 0xA5: ("BITA", IDX),
    0xA6: ("LDA", IDX), 0xA7: ("STA", IDX), 0xA8: ("EORA", IDX),
    0xA9: ("ADCA", IDX), 0xAA: ("ORA", IDX), 0xAB: ("ADDA", IDX),
    0xAC: ("CMPX", IDX), 0xAD: ("JSR", IDX), 0xAE: ("LDX", IDX),
    0xAF: ("STX", IDX),
    0xB0: ("SUBA", EXT), 0xB1: ("CMPA", EXT), 0xB2: ("SBCA", EXT),
    0xB3: ("SUBD", EXT), 0xB4: ("ANDA", EXT), 0xB5: ("BITA", EXT),
    0xB6: ("LDA", EXT), 0xB7: ("STA", EXT), 0xB8: ("EORA", EXT),
    0xB9: ("ADCA", EXT), 0xBA: ("ORA", EXT), 0xBB: ("ADDA", EXT),
    0xBC: ("CMPX", EXT), 0xBD: ("JSR", EXT), 0xBE: ("LDX", EXT),
    0xBF: ("STX", EXT),
    0xC0: ("SUBB", IMM8), 0xC1: ("CMPB", IMM8), 0xC2: ("SBCB", IMM8),
    0xC3: ("ADDD", IMM16), 0xC4: ("ANDB", IMM8), 0xC5: ("BITB", IMM8),
    0xC6: ("LDB", IMM8), 0xC8: ("EORB", IMM8), 0xC9: ("ADCB", IMM8),
    0xCA: ("ORB", IMM8), 0xCB: ("ADDB", IMM8), 0xCC: ("LDD", IMM16),
    0xCE: ("LDU", IMM16),
    0xD0: ("SUBB", DIR), 0xD1: ("CMPB", DIR), 0xD2: ("SBCB", DIR),
    0xD3: ("ADDD", DIR), 0xD4: ("ANDB", DIR), 0xD5: ("BITB", DIR),
    0xD6: ("LDB", DIR), 0xD7: ("STB", DIR), 0xD8: ("EORB", DIR),
    0xD9: ("ADCB", DIR), 0xDA: ("ORB", DIR), 0xDB: ("ADDB", DIR),
    0xDC: ("LDD", DIR), 0xDD: ("STD", DIR), 0xDE: ("LDU", DIR),
    0xDF: ("STU", DIR),
    0xE0: ("SUBB", IDX), 0xE1: ("CMPB", IDX), 0xE2: ("SBCB", IDX),
    0xE3: ("ADDD", IDX), 0xE4: ("ANDB", IDX), 0xE5: ("BITB", IDX),
    0xE6: ("LDB", IDX), 0xE7: ("STB", IDX), 0xE8: ("EORB", IDX),
    0xE9: ("ADCB", IDX), 0xEA: ("ORB", IDX), 0xEB: ("ADDB", IDX),
    0xEC: ("LDD", IDX), 0xED: ("STD", IDX), 0xEE: ("LDU", IDX),
    0xEF: ("STU", IDX),
    0xF0: ("SUBB", EXT), 0xF1: ("CMPB", EXT), 0xF2: ("SBCB", EXT),
    0xF3: ("ADDD", EXT), 0xF4: ("ANDB", EXT), 0xF5: ("BITB", EXT),
    0xF6: ("LDB", EXT), 0xF7: ("STB", EXT), 0xF8: ("EORB", EXT),
    0xF9: ("ADCB", EXT), 0xFA: ("ORB", EXT), 0xFB: ("ADDB", EXT),
    0xFC: ("LDD", EXT), 0xFD: ("STD", EXT), 0xFE: ("LDU", EXT),
    0xFF: ("STU", EXT),
}

# --- page 0x10 (Y / S / D / CMPD) ---------------------------------------
P10 = {
    0x3F: ("SWI3", INH),
    0x83: ("CMPD", IMM16), 0x8C: ("CMPY", IMM16), 0x8E: ("LDY", IMM16),
    0x93: ("CMPD", DIR), 0x9C: ("CMPY", DIR), 0x9E: ("LDY", DIR),
    0x9F: ("STY", DIR),
    0xA3: ("CMPD", IDX), 0xAC: ("CMPY", IDX), 0xAE: ("LDY", IDX),
    0xAF: ("STY", IDX),
    0xB3: ("CMPD", EXT), 0xBC: ("CMPY", EXT), 0xBE: ("LDY", EXT),
    0xBF: ("STY", EXT),
    0xCE: ("LDS", IMM16), 0xDE: ("LDS", DIR), 0xDF: ("STS", DIR),
    0xEE: ("LDS", IDX), 0xEF: ("STS", IDX),
    0xFE: ("LDS", EXT), 0xFF: ("STS", EXT),
}

# --- page 0x11 (long branches, CMPU / CMPS) -----------------------------
P11 = {
    0x3F: ("SWI2", INH),
    0x83: ("CMPU", IMM16), 0x8C: ("CMPS", IMM16),
    0x93: ("CMPU", DIR), 0x9C: ("CMPS", DIR),
    0xA3: ("CMPU", IDX), 0xAC: ("CMPS", IDX),
    0xB3: ("CMPU", EXT), 0xBC: ("CMPS", EXT),
}
# Long branches live on page 0x10 (0x21-0x2F), not 0x11.
for _i, _m in enumerate(("LBRN", "LBHI", "LBLS", "LBCC", "LBCS", "LBNE",
                        "LBEQ", "LBVC", "LBVS", "LBPL", "LBMI", "LBGE",
                        "LBLT", "LBGT", "LBLE")):
    P10[0x21 + _i] = (_m, REL16)

PAGES = {0x10: P10, 0x11: P11}

# Opcodes whose operand is a code address (branch/jump/call)
TARGET_OPS = {"BRA", "BRN", "BHI", "BLS", "BCC", "BCS", "BNE", "BEQ", "BVC",
              "BVS", "BPL", "BMI", "BGE", "BLT", "BGT", "BLE", "BSR",
              "LBRA", "LBSR", "LBRN", "LBHI", "LBLS", "LBCC", "LBCS",
              "LBNE", "LBEQ", "LBVC", "LBVS", "LBPL", "LBMI", "LBGE",
              "LBLT", "LBGT", "LBLE", "JMP", "JSR"}

# Conditional/unconditional branches (intra-procedural)
BRANCHES = {m for m in TARGET_OPS if m not in ("JMP", "JSR")}


def _signed(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def _postbyte(pb, size_left, next_bytes, pc_after):
    """Decode an indexed post-byte.  Returns (text, extra_bytes, const)."""
    # At the very end of a buffer the caller can only supply one byte; pad
    # instead of raising, so a truncated dump still disassembles.
    if len(next_bytes) < 2:
        next_bytes = bytes(next_bytes) + b"\x00" * (2 - len(next_bytes))
    reg = REG5[(pb >> 5) & 3]
    if not pb & 0x80:
        off = _signed(pb & 0x1F, 5)
        return f"{off},{reg}", 0, None
    ind = pb & 0x10
    mode = pb & 0x0F
    lp, rp = ("[", "]") if ind else ("", "")
    if mode == 0x0:
        return f",{reg}+{rp}", 0, None
    if mode == 0x1:
        return f",{reg}++{rp}", 0, None
    if mode == 0x2:
        return f",-{reg}{rp}", 0, None
    if mode == 0x3:
        return f",--{reg}{rp}", 0, None
    if mode == 0x4:
        return f",{reg}{rp}", 0, None
    if mode == 0x5:
        return f"B,{reg}{rp}", 0, None
    if mode == 0x6:
        return f"A,{reg}{rp}", 0, None
    if mode == 0x8:
        off = next_bytes[0]
        if off & 0x80:
            off -= 0x100
        return f"{off},{reg}{rp}", 1, None
    if mode == 0x9:
        v = (next_bytes[0] << 8) | next_bytes[1]
        if v & 0x8000:
            v -= 0x10000
        return f"{v},{reg}{rp}", 2, None
    if mode == 0xB:
        return f"D,{reg}{rp}", 0, None
    if mode == 0xC:
        d = _signed(next_bytes[0], 8)
        return f"{pc_after + d:04X},PCR{rp}", 1, pc_after + d
    if mode == 0xD:
        v = (next_bytes[0] << 8) | next_bytes[1]
        d = _signed(v, 16)
        return f"{pc_after + d:04X},PCR{rp}", 2, pc_after + d
    if mode == 0xF:
        v = (next_bytes[0] << 8) | next_bytes[1]
        return f"{v:04X}{rp}", 2, None
    return f"?{pb:02X}", 0, None


def decode(code, pos, addr):
    """Decode one instruction.  Returns an Insn; size = len(insn.raw)."""
    op = code[pos]
    page = 0
    if op in PAGES:
        if pos + 1 >= len(code):
            return Insn(addr, bytes([op]), "FCB", INH, f"${op:02X}", set())
        page = op
        op2 = code[pos + 1]
        ent = PAGES[page].get(op2)
        if ent is None:
            raw = bytes([op, op2])
            return Insn(addr, raw, "FCB", INH, raw.hex(" "), set())
        mnem, mode = ent
        pre = 2
    else:
        ent = P0.get(op)
        if ent is None:
            return Insn(addr, bytes([op]), "FCB", INH, f"${op:02X}", set())
        mnem, mode = ent
        pre = 1

    n = MODE_SIZE[mode]
    extra = 0
    operand = ""
    targets = set()

    if mode == IMM8:
        pos2 = pos + pre
        if pos2 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        operand = f"${code[pos2]:02X}"
        extra = 1
    elif mode == IMM16:
        pos2 = pos + pre
        if pos2 + 1 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        operand = f"${(code[pos2] << 8) | code[pos2 + 1]:04X}"
        extra = 2
    elif mode == DIR:
        pos2 = pos + pre
        if pos2 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        operand = f"<${code[pos2]:02X}"
        extra = 1
    elif mode == EXT:
        pos2 = pos + pre
        if pos2 + 1 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        v = (code[pos2] << 8) | code[pos2 + 1]
        operand = f"${v:04X}"
        if mnem in TARGET_OPS:
            targets.add(v)
        extra = 2
    elif mode == REL:
        pos2 = pos + pre
        if pos2 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        tgt = (addr + pre + 1 + _signed(code[pos2], 8)) & 0xFFFF
        operand = f"${tgt:04X}"
        targets.add(tgt)
        extra = 1
    elif mode == REL16:
        pos2 = pos + pre
        if pos2 + 1 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        d = _signed((code[pos2] << 8) | code[pos2 + 1], 16)
        tgt = (addr + pre + 2 + d) & 0xFFFF
        operand = f"${tgt:04X}"
        targets.add(tgt)
        extra = 2
    elif mode == IDX:
        pos2 = pos + pre
        if pos2 >= len(code):
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        pb = code[pos2]
        text, used, const = _postbyte(pb, 0, code[pos2 + 1:pos2 + 3],
                                      addr + pre + 1 + 0)
        if used and code[pos2 + used:] == b"":
            return Insn(addr, code[pos:], "FCB", INH, "", set())
        if const is not None:
            targets.add(const & 0xFFFF)
        operand = text
        extra = 1 + used

    raw = code[pos:pos + pre + extra]
    if len(raw) < pre + extra:
        return Insn(addr, code[pos:], "FCB", INH, "", set())
    return Insn(addr, raw, mnem, mode, operand, targets)


def disasm(code, base, start=0, end=None):
    if end is None:
        end = len(code)
    pos = start
    while pos < end:
        insn = decode(code, pos, base + pos)
        yield insn
        pos += max(len(insn.raw), 1)


def walk(code, base, entries):
    """Recursive walk.  Returns (insns: {addr: Insn}, calls, refs)."""
    insns = {}
    queue = list(entries)
    calls = {}
    refs = {}      # absolute data address -> count
    seen = set()
    while queue:
        addr = queue.pop()
        while True:
            if addr in seen:
                break
            off = addr - base
            if off < 0 or off >= len(code):
                break
            seen.add(addr)
            insn = decode(code, off, addr)
            insns[addr] = insn
            if insn.mode == EXT:
                v = int(insn.operand[1:], 16)
                if insn.mnem in ("JSR", "JMP"):
                    calls[v] = calls.get(v, 0) + 1
                else:
                    refs[v] = refs.get(v, 0) + 1
            if insn.mnem in TARGET_OPS:
                for t in insn.targets:
                    if insn.mnem in ("JSR", "LBSR", "BSR"):
                        queue.append(t)
                    elif insn.mnem == "JMP":
                        queue.append(t)
                        break
                    else:
                        queue.append(t)
            if insn.mnem in ("RTS", "RTI", "JMP", "BRA", "LBRA", "SWI", "SWI2",
                             "SWI3", "CWAI", "SYNC"):
                break
            if insn.mnem in ("PULS", "PULU"):
                # a PULS/PULU that restores PC is a return
                mask = int(insn.operand[1:], 16)
                if mask & 0x80:
                    break
            addr += len(insn.raw)
            if not insn.raw:
                break
    return insns, calls, refs
