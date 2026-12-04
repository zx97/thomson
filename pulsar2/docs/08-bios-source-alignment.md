# 08 — Aligning an OCRed BIOS listing with the ROM

The TO7/70 monitor ($E800–$FFFF, 6144 bytes) exists as a binary and as a
printed listing.  The binary is ground truth; the listing carries what the
binary cannot: the labels, the equates and the comments of the original
author.  This note is the method for using both without trusting the OCR.

## The principle

An OCR error is not a guess, it is a **disagreement**:

```
OCR      :  LDA   $E7C3      ; select the colour plane
d6809    :  LDA   $E7C3
           -> agree: the line is right

OCR      :  STA   $E7CB      ($E7C3 with 0 read as B)
d6809    :  STA   $E7C3
           -> disagree: either the OCR or the disassembler is wrong
```

So the OCR never has to be perfect.  `tools/ocr_align.py` pairs the two
sequences and prints the blocks that differ, with a verdict that says which
side to suspect:

| verdict | meaning |
|---|---|
| `operand: OCR likely wrong (same shape)` | same mnemonic, same operand length — a glyph was misread |
| `mnemonic: OCR likely wrong (same shape)` | same length — a letter was misread |
| `missing in OCR` | the line was lost or the parser rejected it |
| `extra in OCR (not in ROM)` | the listing has an instruction the ROM does not, or a stream misalignment |
| `shape differs: check both sides` | a real disagreement: look at the page image |

This is the same method that found the three CPU bugs: the runtime is the
reference, the document is the claim, and the disagreement is the signal.

## What the tool does to make the comparison possible

1. Reads a `.txt` or a searchable `.pdf` (`pdftotext -layout`, so the columns
   survive).
2. Repairs OCR glyph confusions **token by token** — `O`→`0`, `I`/`l`→`1`,
   `S`→`5`, `Z`→`2` — but never inside a real mnemonic, so `LDS` stays `LDS`
   and does not become `LD5`.
3. Drops data directives (`FCB`, `FDB`, …) on both sides: instructions are
   compared, not bytes.
4. Aligns with `difflib` and confines the report to the region the listing
   actually covers, so a fragment of the ROM does not drown in false
   "missing" lines.

Verified on a synthetic listing built from the disassembly and damaged on
purpose (one line deleted, `0`→`O` in an address, `1`→`l` in an operand):
208 instructions recovered, 207 identical, the single remaining block being
the deliberately deleted line.

## OCR settings that matter for an assembly listing

Language is not the lever; glyphs and layout are.

* 300–400 dpi, grayscale or 1-bit.  Below 300 the `8`/`B` and `0`/`O`
  confusion rate climbs quickly.
* **Keep the page image**: a searchable PDF with an invisible text layer lets
  the doubtful lines be re-read from the picture at higher resolution.
* Disable dictionary-based correction.  It "fixes" hexadecimal into words and
  destroys the object-code column.
* Keep the object-code column if the listing has one: it is an independent
  check on the address column.
* French + English language data (for the comments), but do not let the
  engine reflow or hyphenate.

## What the listing is expected to settle

| Question | Why the binary alone cannot answer it |
|---|---|
| the keyboard matrix order and the decode table | the BIOS reads the PIA and builds a code; the mapping is a data table with no comment in the binary |
| the meaning of the PRC bits at `$E7C3` | only bits 0 and 2 are confirmed experimentally; the listing should name them |
| the equates (names of `$E7C3`, `$E7C6`, the work area) | so the harness can be written with the original vocabulary |
| the cassette block constants | to confirm the `.k7` decoder against the author's own header layout |
