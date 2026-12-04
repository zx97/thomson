#!/usr/bin/env python3
"""Inspect the TO7 BIOS: the three entry points the game uses, and the font.

Run this once a `to7.rom` image (6144 bytes, $E800-$FFFF) is available:

    python3 rom_probe.py ../work/rom/to7.rom

Analysis only — the ROM is never shipped and is not part of the port.
"""

import sys

import d6809

ROM_BASE = 0xE800
ENTRIES = (0xE803, 0xE806, 0xE809)


def disasm_range(rom, start, count):
    offset = start - ROM_BASE
    for insn in d6809.disasm(rom, ROM_BASE, offset, min(offset + count, len(rom))):
        marker = "  <-- RTS" if insn.mnem in ("RTS", "RTI") else ""
        print(f"  {insn}{marker}")
        if insn.mnem in ("RTS", "RTI"):
            break


def show_font(rom, chars="ABCP0123<>"):
    print("\nfont (glyph c at $E745+8c, rows read backwards):")
    for ch in chars:
        code = ord(ch)
        base = 0x745 + code * 8 - ROM_BASE + 1
        rows = []
        for row in range(8):
            rows.append(rom[base - 1 - row])
        print(f"  {ch!r}:")
        for bits in rows:
            print("     " + "".join("#" if bits & (0x80 >> i) else "." for i in range(8)))


def main(argv):
    path = argv[0] if argv else "../work/rom/to7.rom"
    rom = open(path, "rb").read()
    print(f"{path}: {len(rom)} bytes")

    for entry in ENTRIES:
        offset = entry - ROM_BASE
        if offset + 3 > len(rom):
            print(f"\n${entry:04X}: outside the image")
            continue
        op = rom[offset]
        if op == 0x7E:                      # JMP extended
            target = (rom[offset + 1] << 8) | rom[offset + 2]
            print(f"\n${entry:04X}: JMP ${target:04X}")
            print(f"  target ${target:04X}:")
            disasm_range(rom, target, 96)
        else:
            print(f"\n${entry:04X}: not a JMP, disassembly:")
            disasm_range(rom, entry, 48)

    show_font(rom)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
