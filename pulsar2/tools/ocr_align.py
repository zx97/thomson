#!/usr/bin/env python3
"""Align an OCRed BIOS listing against the disassembly of the real ROM.

The ROM is ground truth: 6144 bytes at $E800-$FFFF that we have as a binary.
So an OCR error is not a guess—it is a *disagreement* between the OCR and the
byte stream, and the byte stream wins.  This tool finds those disagreements so
they can be fixed instead of silently trusted.

What it does:

  * reads the OCR (a .txt, or a searchable .pdf via `pdftotext -layout`),
  * keeps only the lines that look like an instruction,
  * normalises the glyph confusions OCR makes on hex (O->0, I/l->1, S->5, Z->2),
  * disassembles the ROM with tools/d6809.py,
  * aligns both instruction sequences with difflib and reports the blocks that
    do not match, with enough context to judge which side is wrong.

Usage:
    ocr_align.py listing.txt --rom ../to770.rom
    ocr_align.py listing.pdf --rom ../to770.rom -o report.md
"""

import argparse
import difflib
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import d6809                                 # noqa: E402

# Glyphs OCR confuses with hex digits.  Only applied *inside* a hex token:
# outside one, "S" and "I" are field names and registers.
HEX_FIX = str.maketrans({"O": "0", "o": "0", "I": "1", "l": "1",
                         "|": "1", "S": "5", "Z": "2"})

HEX_TOKEN = re.compile(r"\$?[0-9A-Fa-fOoIl|SZ]{2,4}\b")
INSTRUCTION = re.compile(r"^\s*(?:[0-9A-F]{4}\s+)?"
                         r"(?:[0-9A-F]{2}\s+){0,5}"
                         r"([A-Z]{2,5})\b\s*(.*)$", re.IGNORECASE)

# Every mnemonic the 6809 really has, taken from the disassembler's tables.
MNEMONICS = {name for table in (d6809.P0, d6809.P10, d6809.P11)
             for name, _ in table.values()}

# Directives the disassembler emits for bytes it does not decode as code.
# They are skipped on both sides: we compare instructions, not data.
DIRECTIVES = {"FCB", "FDB", "FCC", "RMB", "EQU", "ORG", "SETDP"}


def read_ocr(path):
    if path.lower().endswith(".pdf"):
        text = subprocess.run(["pdftotext", "-layout", path, "-"],
                              capture_output=True, text=True, check=True).stdout
    else:
        text = open(path, encoding="utf-8", errors="replace").read()
    return text.splitlines()


HEX_LIKE = re.compile(r"\b[0-9A-Fa-fOoIlSZ|]{2,4}\b")


def clean_line(line):
    """Repair OCR glyph confusions token by token.

    A token is repaired only when it is not a real mnemonic, so `LDS` stays
    `LDS` while `$OO1O` becomes `$0010`.  Comments are left untouched.
    """
    code = line.split(";")[0]

    def fix(match):
        token = match.group(0)
        upper = token.upper()
        if upper in MNEMONICS or upper in DIRECTIVES:
            return token
        return token.translate(HEX_FIX)

    return HEX_LIKE.sub(fix, code)


def normalise_operand(operand):
    operand = operand.split(";")[0]          # drop the comment
    operand = operand.strip().rstrip(", \t")
    operand = re.sub(r"\s+", "", operand)
    operand = HEX_TOKEN.sub(lambda m: m.group(0).translate(HEX_FIX), operand)
    operand = operand.replace("[", "[").replace("]", "]")
    return operand.upper()


def parse_line(line):
    """Return (mnemonic, operand) for an instruction line, else None."""
    # A listing line usually starts with an address and/or object bytes.
    match = INSTRUCTION.match(clean_line(line))
    if not match:
        return None
    mnemonic = match.group(1).upper()
    operand = match.group(2)
    if mnemonic not in MNEMONICS:
        return None
    return mnemonic, normalise_operand(operand)


def disassemble_rom(rom_path, base):
    rom = open(rom_path, "rb").read()
    lines = []
    for entry in d6809.disasm(rom, base, 0, len(rom)):
        text = str(entry)
        # d6809 prints "<addr>  <bytes>  <MNEM>  <operand>"
        parts = text.split()
        if len(parts) < 3:
            continue
        mnemonic = None
        for index, token in enumerate(parts):
            if re.fullmatch(r"[A-Z]{2,5}", token):
                mnemonic = token
                operand = " ".join(parts[index + 1:])
                break
        if mnemonic is None or mnemonic in DIRECTIVES:
            continue
        lines.append((int(parts[0], 16), mnemonic, normalise_operand(operand)))
    return lines


def align(ocr, reference):
    a = [f"{m} {o}" for m, o in ocr]
    b = [f"{m} {o}" for _, m, o in reference]
    matcher = difflib.SequenceMatcher(a=a, b=b, autojunk=False)
    return matcher, a, b


def classify(ocr_line, ref_line):
    """Say which side is more likely wrong."""
    if ocr_line is None:
        return "missing in OCR"
    if ref_line is None:
        return "extra in OCR (not in ROM)"
    om, _, oo = ocr_line.partition(" ")
    rm, _, ro = ref_line.partition(" ")
    if om == rm and len(oo) == len(ro):
        return "operand: OCR likely wrong (same shape)"
    if om != rm and len(om) == len(rm):
        return "mnemonic: OCR likely wrong (same shape)"
    return "shape differs: check both sides"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ocr", help="listing .txt or searchable .pdf")
    parser.add_argument("--rom", default="to770.rom")
    parser.add_argument("--base", default="0xE800", type=lambda s: int(s, 0))
    parser.add_argument("-o", "--out", default=None)
    parser.add_argument("--context", type=int, default=3)
    args = parser.parse_args()

    raw = read_ocr(args.ocr)
    ocr = []
    for number, line in enumerate(raw, 1):
        parsed = parse_line(line)
        if parsed is not None:
            ocr.append((number,) + parsed)

    reference = disassemble_rom(args.rom, args.base)

    matcher, a, b = align([(m, o) for _, m, o in ocr], reference)
    blocks = matcher.get_matching_blocks()
    same = sum(block.size for block in blocks)

    # The listing is usually a fragment of the ROM: compare only inside the
    # region it actually covers, otherwise every data byte beyond the end of
    # the OCR looks like a missing instruction.
    matched = [block for block in blocks if block.size]
    covered = (matched[0].b, matched[-1].b + matched[-1].size) if matched else (0, 0)

    out = []
    out.append(f"# OCR alignment report\n")
    out.append(f"- OCR source: `{args.ocr}` ({len(raw)} lines, "
               f"{len(ocr)} instructions)")
    out.append(f"- ROM: `{args.rom}` from ${args.base:04X} "
               f"({len(reference)} instructions)")
    out.append(f"- identical: **{same}** / {len(ocr)} OCR instructions "
               f"({100.0 * same / max(1, len(ocr)):.1f} %)")
    if matched:
        first = reference[covered[0]][0]
        last = reference[covered[1] - 1][0]
        out.append(f"- the listing covers ROM bytes ${first:04X}..${last:04X}\n")
    else:
        out.append("- no instruction matched at all: check the base address\n")

    if same == len(ocr) == len(reference):
        out.append("Every instruction agrees. The listing can be trusted.")
    else:
        out.append("## Disagreements\n")
        out.append("Each block shows the OCR on the left and the ROM on the "
                   "right; `+`/`-` are difflib's view, the verdict column says "
                   "which side to suspect.\n")
        for tag, i1, i2, j1, j2 in matcher.get_opcodes():
            if tag == "equal":
                continue
            if covered != (0, 0) and (j2 <= covered[0] or j1 >= covered[1]):
                continue        # outside what the OCR claims to cover
            out.append(f"### OCR line {ocr[i1][0] if i1 < len(ocr) else '?'}"
                       f" .. {ocr[i2 - 1][0] if i2 and i2 <= len(ocr) else '?'}"
                       f"  (opcode `{tag}`)\n")
            out.append("| | OCR | ROM | verdict |")
            out.append("|---|---|---|---|")
            span = max(i2 - i1, j2 - j1)
            for step in range(span):
                ocr_entry = ocr[i1 + step] if i1 + step < i2 else None
                ref_entry = reference[j1 + step] if j1 + step < j2 else None
                ocr_text = f"{ocr_entry[1]} {ocr_entry[2]}" if ocr_entry else "—"
                ref_text = f"{ref_entry[1]} {ref_entry[2]}" if ref_entry else "—"
                verdict = classify(
                    f"{ocr_entry[1]} {ocr_entry[2]}" if ocr_entry else None,
                    f"{ref_entry[1]} {ref_entry[2]}" if ref_entry else None)
                out.append(f"| {step + 1} | `{ocr_text}` | `{ref_text}` | {verdict} |")
            out.append("")

    report = "\n".join(out)
    if args.out:
        open(args.out, "w").write(report)
        print(f"report -> {args.out}")
    print(report[:4000])


if __name__ == "__main__":
    main()
