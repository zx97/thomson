#!/usr/bin/env python3
"""Static analysis of a Thomson TO7 binary extracted from a .k7 image.

The binary container is a 5-byte header followed by the payload:

    00          block/file kind (0x00 = binary image)
    xxxx        big-endian payload length
    xxxx        big-endian load address

The payload is loaded at the load address; execution starts there.
"""

import sys
from collections import Counter, defaultdict

import d6809


def load(path):
    raw = open(path, "rb").read()
    if raw[0] != 0x00:
        raise SystemExit(f"{path}: not a binary container (first byte "
                         f"{raw[0]:#04x})")
    length = (raw[1] << 8) | raw[2]
    addr = (raw[3] << 8) | raw[4]
    code = raw[5:5 + length]
    if len(code) != length:
        print(f"warning: declared length {length}, got {len(code)}", file=sys.stderr)
    return code, addr


def main(argv):
    path = argv[0]
    code, base = load(path)
    print(f"{path}: {len(code)} bytes at ${base:04X}-${base + len(code) - 1:04X}")

    insns, calls, refs = d6809.walk(code, base, [base])
    print(f"instructions decoded: {len(insns)}")

    lo, hi = base, base + len(code) - 1
    inside_calls = {a: n for a, n in calls.items() if lo <= a <= hi}
    outside_calls = {a: n for a, n in calls.items() if not lo <= a <= hi}
    print(f"code coverage: {sum(len(i.raw) for i in insns.values())}/{len(code)} bytes")

    print("\ncalls inside the image:")
    for a, n in sorted(inside_calls.items(), key=lambda kv: -kv[1]):
        print(f"  ${a:04X}  x{n}")

    print("\ncalls outside the image (ROM / unknown):")
    for a, n in sorted(outside_calls.items(), key=lambda kv: -kv[1]):
        print(f"  ${a:04X}  x{n}")

    print("\nabsolute data references outside the image (hardware & co):")
    ext = Counter({a: n for a, n in refs.items() if not lo <= a <= hi})
    for a, n in sorted(ext.items(), key=lambda kv: -kv[1])[:60]:
        print(f"  ${a:04X}  x{n}")

    # call sites with context, for the ROM entry points
    print("\ncontext around calls to ROM:")
    rev = defaultdict(list)
    for a, insn in insns.items():
        if insn.mnem in ("JSR", "JMP") and insn.mode == d6809.EXT:
            t = int(insn.operand[1:], 16)
            if not lo <= t <= hi:
                rev[t].append(a)
    for t in sorted(rev):
        for site in sorted(rev[t])[:3]:
            prev = [i for a, i in sorted(insns.items()) if site - 12 <= a < site]
            print(f"  -> ${t:04X} from ${site:04X}:")
            for i in prev[-5:]:
                print(f"      {i}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
