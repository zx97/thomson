# 07 — The terrain streams, decoded and validated

> **Status (2026-12-02).**  The measurements in this note (no block copy, one
> column per frame, the two planes) hold.  The stream semantics it proposes
> (a table lookup and one vertical move per command) do **not**: they belong
> to `$C5A1`.  The painter reads a two-byte `(run, code)` command, bit 7 is
> the direction, bit 6 the filled family, and it draws one byte column per
> call; see [`10-terrain-painter-port.md`](10-terrain-painter-port.md).  The
> per-level lengths and command counts in §4 are superseded by the machine's
> own: 376, 385, 390, 395, 237, 391, 375, 403 and 416 calls.

This note replaces the "the world is blocked" conclusion of the previous
sessions.  It was wrong, and the measurement that killed it is at the end.

## 1. What the frame loop really does

`$BE2D` is called once per frame.  It draws **one column** of terrain (the
video pointer `<$2B>` walks `$5F40 → $5F3F → … → $5F18`, i.e. right to left,
40 columns per screen) and then, when the screen is full, the whole scene is
**redrawn**: there is no block-copy of the video memory anywhere.  The
impression of scrolling comes from the scene being redrawn one column
further along the level stream.

Evidence: the only video *reads* of a frame are at `$C02C`, `$C051` and
`$C05D` — the filled-stroke code of `$BF4A` — never a loop reading 8000
bytes and writing them back.

Measured shift between consecutive frames (best alignment over the 40 byte
columns, rows 30–199):

| shift | frames |
|---|---|
| 1 column | 84 of 100 |
| 0 columns | 15 of 100 |
| more | 1 of 100 |

So the world advances, and occasionally pauses.  Nothing is stuck.

## 2. The stream format, as implemented

A level's terrain is a list of two-byte commands `(run length, height code)`
pointed at by the level descriptor table at `$BBEF`.

```
code bit 7 : direction, 1 = the edge goes down, 0 = up
code bit 6 : selects row-scale table B ($AC62) instead of A ($AC5F)
code 5..0  : index into that table
```

| table | address | values |
|---|---|---|
| A | `$AC5F` | `0, 8, 4` |
| B | `$AC62` | `1, 8, 16, 24` |

The decoder is therefore three lines long:

```python
step = (B if code & 0x40 else A)[code & 0x3F]
for _ in range(run):
    row += step if code & 0x80 else -step
```

Both tables are short (3 and 4 bytes).  A code that indexes past them cannot
come from a terrain stream: it means the stream boundary is wrong.  That
check is what found the second bug below.

### Stream boundaries

The streams carry **no end marker**: a level's stream ends where the next one
begins.  Reading until a zero run length runs straight into the next level
and produces plausible but wrong terrain (this is what produced the bogus
"5686 columns" figure of the earlier notes; level 1 is 768 columns).

## 3. Validation against the reference screenshot

`ref/l1.ppm` is a screenshot of the real game (museum capture).  Extracting
its ground profile and aligning it with the decoded level 1:

```
decoded  : 199×16, 195 191 183 175 159 135 111 087 071 063 063 063 079 ...
reference: 199×16, 195 191 183 175 159 135 111 087 071 063 063 078 102 ...
```

Three pixels of mean error over 40 columns, all of it a one-pixel offset of
the stroke plus one column too many on the plateau at 63.  The hill, the
peak, the plateau and the descent are all there, in the right order.

The same profile was also read off the **emulated machine** frame by frame
(frames 41–52 of `$BF4A`: `195 191 183 175 159 135 111 87 71 63`), which
agrees with the decoder exactly — the emulator and the data confirm each
other.

## 4. What each level now decodes to

| level | colour | edge | start row | commands | columns |
|---|---|---|---|---|---|
| 1 | magenta (5) | ground | 199 | 135 | 768 |
| 2 | white (7) | ground | 112 | 189 | 937 |
| 3 | green (2) | ground | 184 | 137 | 2846 |
| 3 | green (2) | ceiling | 25 | 84 | 1438 |
| 4 | cyan (6) | ground | 200 | 113 | 739 |
| 4 | cyan (6) | ceiling | 57 | 128 | 859 |
| 5 | white (7) | ground | 176 | 53 | 396 |
| 5 | white (7) | ceiling | 33 | 8 | 77 |

Levels 6–9 point into `$CD9B` and `$D601`, which the game **builds at
start-up**.  The dumps used at first were wrong: they had been produced
without running the builder.  Starting the harness at the real entry point
`$A000` (which calls `$A024 JSR $A4A6`) fills both banks, and every level
then decodes:

| level | colour | edge | start row | commands | columns |
|---|---|---|---|---|---|
| 6 | cyan (6) | ground | 152 | 118 | 799 |
| 6 | cyan (6) | ceiling | 73 | 122 | 671 |
| 7 | green (2) | ground | 192 | 118 | 2519 |
| 7 | green (2) | ceiling | 113 | 81 | 1607 |
| 8 | white (7) | ground | 112 | 187 | 1147 |
| 8 | white (7) | ceiling | 17 | 182 | 635 |
| 9 | magenta (5) | ground | 184 | 161 | 929 |

Level 9 has a single edge, as its descriptor says (`vram2 = $0000`).

The builder is:  The routine is `$A4A6`, called from the cold start at `$A024`
(which my forced entry at `$A04D` skips — that is why the region is zero in
the harness):

```asm
A4A6  LDX  #$B409        ; source, read backwards
A4A9  LDU  #$CD9B        ; destination
A4AC  LDA  ,-X           ; first byte read is the code
A4AE  BEQ  +2
A4B0  EORA #$80          ; flip the direction bit
A4B2  LDB  ,-X           ; then the run length
A4B4  STB  ,U+           ; store (run, code)
A4B6  STA  ,U+
A4B8  CMPX #$AF7B
A4BB  BHI  $A4AC
A4BD  CLR  ,U+           ; terminator
```

So a built bank is the source region **walked backwards**, with each pair
swapped and the direction bit inverted.  The second bank is the same trick
over `$B764..$B462` into `$D601`.

Replaying that transform in Python does not reproduce the bank, because the
game patches the routine's operands at run time.  The reliable way is to let
the machine do it: run the harness from `$A000`, then read `$CD9B..$D233`
and `$D601..$D903`.  That is what `work/reference/data/bank_*.bin` now hold.

## 5. The unit trap: a column is eight pixels

The profiles hold one row **per byte column**, because that is the granularity
of the video memory: one byte is eight horizontal pixels.  The port indexed
them as if they were pixels, which made every slope eight times too steep and
shrank level 1's opening plateau from a full screen (320 px) to 40 px — the
terrain looked jagged and did not start flat, unlike the original.

Corrected: every x in the game stays in pixels, the terrain is sampled at
`x / 8`, and the level length is `columns * 8`.  The scroll speed becomes
14.8 columns per second times 8 = 2.37 pixels per 20 ms tick.

The stroke also matters.  One cell is eight pixels wide and the original
draws the edge with a slope of **one row per pixel**, i.e. seven rows across
the eight pixels of the cell, then a vertical jump for the remainder.  Drawing
a pixel column at a time produces a staircase that does not exist on the
machine; clamping the slope at eight instead of seven leaves a two-row jump at
the end of every cell, which shows up as a notch on every slope.

## 6. The 72-frame period: the level restarts when the ship is destroyed

Sampling the rightmost column frame by frame over 1200 frames shows the
profile repeating with a period of exactly 72 frames.  It is not a terrain
loop: the ship is stationary (no joystick in the harness), gets destroyed
by a rocket, and the level restarts.  Level 1 is flat for its first 40
columns and the hill begins at column 40, so 40 + 32 columns of hill is
exactly the 72-frame cycle.

Consequence for capture: the harness must either dodge, survive, or
capture from the decoded stream (which is what we do now).

## 7. Corrected claims

| previous claim | status |
|---|---|
| "the world freezes after 40 columns" | **wrong** — the scene is redrawn one column further each frame |
| "level 1 is 5686 columns" | **wrong** — 768; the stream had no boundary and ran into level 2 |
| "IRQs could pace the game" | eliminated — I and F stay set for 3 000 000 instructions |
| "a video auto-increment counter shifts the image" | eliminated — no block copy exists |
| `$C48A` advances the terrain | wrong — it dispatches sprites |

## 8. Tools

* `tools/levelgen.py` — decodes the streams into `work/reference/data/terrain.json`.
* `tools/terrain_capture.py` — captures the running machine frame by frame
  (used to confirm the decoder; the pixel-shift stitcher proved unreliable on
  a thin line over an empty background and is kept only as a cross-check).
