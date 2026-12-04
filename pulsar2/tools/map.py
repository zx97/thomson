#!/usr/bin/env python3
"""Produce a code/data map of a Thomson binary.

Runs the recursive walker, marks every byte covered by a decoded instruction,
then reports contiguous regions.  Data regions referenced by an immediate
index-register load are listed with their pointers, which is how the game's
graphics/tables blobs are located.
"""

import sys
from collections import defaultdict

import d6809
from analyze import load


def main(argv):
    code, base = load(argv[0])
    end = base + len(code)
    insns, calls, refs = d6809.walk(code, base, [base])

    covered = bytearray(len(code))
    for a, insn in insns.items():
        off = a - base
        for k in range(len(insn.raw)):
            if 0 <= off + k < len(covered):
                covered[off + k] = 1

    # immediate pointers -> data
    ptrs = defaultdict(list)          # target -> [site]
    for a, insn in insns.items():
        if insn.mnem in ("LDX", "LDU", "LDY") and insn.mode == d6809.IMM16:
            t = int(insn.operand[1:], 16)
            ptrs[t].append(a)

    print(f"# {argv[0]}  {len(code)} bytes at ${base:04X}\n")
    print("## regions")
    pos = 0
    while pos < len(code):
        val = covered[pos]
        start = pos
        while pos < len(code) and covered[pos] == val:
            pos += 1
        kind = "CODE" if val else "DATA"
        a0, a1 = base + start, base + pos - 1
        blob = code[start:pos]
        extra = ""
        if not val:
            tags = sorted({f"${t:04X}" for t in ptrs if a0 <= t <= a1})
            if tags:
                extra = "  ptr: " + ",".join(tags[:8])
            sample = "".join(chr(c) if 32 <= c < 127 else "." for c in blob[:12])
            extra += f"  |{sample}|"
        print(f"  ${a0:04X}-${a1:04X} {kind} {len(blob):5d}{extra}")

    print("\n## data pointers from immediates")
    for t in sorted(ptrs):
        where = "in-image" if base <= t < end else "outside"
        print(f"  ${t:04X} ({where}) <- " +
              ", ".join(f"${s:04X}" for s in sorted(ptrs[t])[:6]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
