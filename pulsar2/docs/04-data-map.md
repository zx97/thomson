# 04 — Extracted data map

> **Status (2026-12-02).**  The descriptor table, the binary map and the
> extracted regions below are still valid.  The **stream arithmetic** in
> "Level stream format" is not: it describes `$C5A1`, another renderer, and
> reads the runs as one vertical jump per command.  The real painter
> (`$BE2D`/`$BF4A`) consumes the runs column by column and is translated and
> proven in [`10-terrain-painter-port.md`](10-terrain-painter-port.md).  The
> "level columns" table in this note is therefore historical; the machine's
> own lengths are 3008, 3080, 3120, 3160, 1896, 3128, 3000, 3224 and 3328
> pixels.

Everything below comes from `tools/extract_data.py`, which writes
`work/data/<name>.bin` plus `manifest.json`. The point is to inspect and render
the data without re-running the harness.

## Level table — `$BBEF`, 9 × 14 bytes

Read by the level set-up at `$BD64`: `LDA 3,Y` (level), `DECA`, `LDB #$0E`,
`MUL`, `ADDD #$BBEF`, `TFR D,X`, then a run of `LDU ,X+ / STU <var>`.

| +0 | stream 1 pointer | edge drawn from `vram1` |
| +2 | object list | loaded into `<$22>` |
| +4 | stream 2 pointer | second edge (`$0000` = none) |
| +6 | pointer 4 | `<$20>` |
| +8 | vram 1 | start address of edge 1 (`$4000 + y*40`) |
| +10 | vram 2 | start of edge 2 (`$0000` = none) |
| +12 | timing byte | `<$3B>` |
| +13 | colour byte | `<$1D>`, the colour written with the edge |

| Level | stream 1 | stream 2 | vram 1 | vram 2 | edges |
|---|---|---|---|---|---|
| 1 | `$AF7B` | — | `$5F40` | — | ground only |
| 2 | `$B089` | — | `$5180` | — | ground only |
| 3 | `$B203` | `$B5AA` | `$5CC0` | `$43E8` | corridor |
| 4 | `$B315` | `$B652` | `$5F40` | `$48E8` | corridor |
| 5 | `$B3F7` | `$B752` | `$5B80` | `$4528` | corridor |
| 6 | `$CD9B` | `$D601` | `$57C0` | `$4B68` | corridor |
| 7 | `$CE87` | `$D6F5` | `$5E00` | `$51A8` | corridor |
| 8 | `$CF73` | `$D797` | `$5180` | `$42A8` | corridor |
| 9 | `$D0E9` | — | `$5CC0` | — | ground only |

Levels 1-5 stream from the binary. Levels 6-9 stream from `$CD9B` and `$D601`,
the two banks built at start-up by the unpacker at `$A4A6`/`$A4BF`: the same
transform (2-byte groups backwards, bit 7 of the second byte toggled) applied to
`$AF7B-$B408` and `$B463-$B763`. `tools/render_level.py` rebuilds those banks
offline, so all nine levels can be rendered without running the machine.

**This also explains level 1**: it has no second stream, hence no ceiling, which
matches the original — my first attempt invented a corridor, and the 3-byte
table I had read at `$BC6D` was in fact a fragment of this one, shifted by one
level.

Rendered previews: `work/reference/levels/level01..09.png`.

## Level stream format

A stream is a list of 2-byte commands, read by the terrain renderer at `$BF4A`:

```
+0  count      horizontal run length, in columns (0 = end of stream)
+1  command    bit 7  1 = the terrain goes down, 0 = it goes up
               bit 6  selects row-scale table B instead of A; with bits 5-0
                      all zero it means a solid fill instead of an edge
               bits 5-0 index into that table
```

The vertical move happens **once per command**, not per column:

```
table = code & 0x40 ? ROWSCALE_B : ROWSCALE_A
rows  = table[code & 0x3F]
D     = ((rows * count) & 0xFF) * 40      ; 8-bit product, then *40, 16-bit
U     = U + D   (or - D when bit 7 is clear)
```

so the terrain is a **staircase**: a flat run of `count` columns, then a vertical
jump. Reading it as a per-column slope (my first attempt) produced overlapping
edges and nonsense — the assembly negates `D` when bit 7 is *clear*, which is the
opposite of the intuitive reading.

| Code | Table A (`$AC5F`) | Table B (`$AC62`) |
|---|---|---|
| 0 | 0 | 1 |
| 1 | 8 | 8 |
| 2 | 4 | 16 |
| 3 | - | 24 |

A level is therefore a **long horizontal strip** that scrolls past a 320-pixel
window:

| Level | columns | screens (320 px) | edges |
|---|---|---|---|
| 1 | 5 686 | 17.8 | 1 (ground) |
| 2 | 4 918 | 15.4 | 1 (ground) |
| 3 | 3 981 | 12.4 | 2 |
| 4 | 1 639 | 5.1 | 2 |
| 5 | 780 | 2.4 | 2 |
| 6 | 5 394 | 16.9 | 2 |
| 7 | 4 595 | 14.4 | 2 |
| 8 | 2 076 | 6.5 | 2 |
| 9 | 929 | 2.9 | 1 (ground) |

`work/reference/levels/level01..09.png` are these strips at full width, one
pixel per column, 200 pixels tall.

## Terrain renderer — `$BF4A`

```
BF4A  LDA <$36 / STA <$35      x = current column
BF50  LDU <$2B                 U = VRAM address of the current column
BF52  LDX <$2F                 X = level stream
BF62  LDB ,X                   height code
BF64  BITB #$40 / LBNE $C00F   bit 6 has its own path
BF98  LDA #$28 / (NEG if bit7) step = +/-40, one row
BFB4  CLR ,U ; LEAU A,U (x8)   clear 8 rows in the column
BFC3  LDB #$80 / STB <$16      pixel pattern, MSB first
BFC7  ... write shape byte at ,U, switch PRC, write colour byte
BFED  LSR <$16 / BCC $BFC7     next pixel down
C001  LEAU 2,U                 next column (+2)
```

Two things are established: the terrain is drawn as a **thin line** (one to
three pixels per column, the rest is cleared), and each column advances the
cursor by **2 bytes** while a row is 40 bytes — so the playfield grid is not the
naive 40 bytes per row.

## Why the harness shows no terrain

`<$2B>` is the VRAM address of the column being drawn, and it is reloaded from
`<$02>` each time a batch of columns ends (`$BE9A`). In the harness runs, `<$02>`
stays at `$0000`, so `<$2B>` walks `$FFFF, $FFFE, …` and the terrain is written
into **RAM at `$0000`** instead of video memory. That is exactly the bug found
by logging `<$2B>` at `$BF4A`:

```
 steps   <$2B>  <$2F>  x35 x36 x39
315486 $0000 $AF7B   40  40   1
387953 $FFFF $AF7B   40  39   1
388856 $FFFE $AF7B   40  38   1
```

So one variable is missing at the point where the play state is entered. Finding
who initialises `<$02>` (and which of the two 8 KB planes it points at) unlocks
true screen captures of every level, and then the sprite bank formats.

## What the port uses

`tools/export_cpp.py` turns `levels.json` into `src/assets/levels.cpp`: per
level, the two streams, the **VRAM start address** of each edge and the colour.
Two bugs were found while wiring it up, both worth recording:

* the encoder first passed the *stream address in the binary* (`$AF7B`) where
  the engine expects the *VRAM start* (`$5F40`), which put the whole profile
  off screen and made the terrain look flat;
* the corridor fix-up cast `int16_t` to `int&`, writing four bytes over a
  two-byte element and destroying the profile — also flat terrain.

With both fixed the port draws the level-1 hill with its slopes and plateaus,
matching the style of the recorded playthrough.

## Static previews

`tools/render_level.py` walks a stream with the interpretation above and fills
the ground; `work/reference/levels/level01..04.png` are the result. Level 1 is a
**single profile with no ceiling**, which matches the original.

## Other extracted regions

| File | Address | Size | What |
|---|---|---|---|
| `table.sine64.bin` | `$AC1F` | 64 | signed slope table |
| `strings.menu.bin` | `$AC66` | 311 | menu and status strings |
| `blob.shapes_rle.bin` | `$ADCC` | 311 | RLE shapes |
| `blob.colours.bin` | `$AF03` | 1286 | colour bytes |
| `blob.stream2.bin` | `$B462` | 770 | second stream (ceiling / islands) |
| `table.sprites.bin` | `$BB99` | 80 | 4-byte sprite entries |
