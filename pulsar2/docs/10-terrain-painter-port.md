# 10 — The terrain painter and its driver, ported and proven

This note is the knowledge base for the terrain code: what `$BE2D` and
`$BF4A..$C0BE` do, how they were translated, how the translation is proven
against the machine, and which mistakes cost time.  It supersedes the
renderer model in `06-terrain-renderer.md` and the stream arithmetic in
`04-data-map.md`: those described a different routine (`$C5A1`) and a
per-command vertical move that the real painter does not make.

## 1. What was ported, and where

| Artefact | Role |
|---|---|
| `tools/rom_terrain.py` | the oracle: runs the real 6809 code (`$BE2D`/`$BF4A`) in the interpreter of `tools/m6809.py` and reads the shape plane |
| `tools/terrain_port.py` | the same routines translated to Python, one instruction per line |
| `src/data/terrain_stream.{h,cpp}` | the same translation in C++, used by the game |
| `tools/check_stream_port.py` | runs both and compares every byte of every frame |

The Python port and the C++ port are two translations of the same listing;
they are kept in lockstep.  The oracle needs no game boot, no BIOS and no
recording: it sets the zero page the way the level initialiser `$BD2F` does
and calls `$BE2D` once per frame.

## 2. Zero page, direct page `$CC`

| Variable | Meaning |
|---|---|
| `<$02>` (word) | video address the current pass started from; reloaded every screen |
| `<$04>` | 1 = second edge pass (no objects), 0 = first edge pass |
| `<$14>` | thickness for the `bit 6` stroked family |
| `<$16>` | pixel pattern being built, starts at `$80`, shifts right |
| `<$17>` | inner counter for the `bit 6` stroked family |
| `<$18>` | copy of the current run length, counted down per column |
| `<$1D>` | edge colour byte |
| `<$20>` (word) | object column counter, incremented once per call |
| `<$22>` (word) | pointer into the level's object table |
| `<$26>` | row step: `+40` (down) or `-40` (up) |
| `<$2B>` (word) | video address of the first edge's current column |
| `<$2D>` (word) | video address of the second edge's current column |
| `<$2F>` (word) | pointer into the level's first command stream |
| `<$31>` (word) | saved `<$2F>` (unused by the painter itself) |
| `<$33>` (word) | pointer into the level's second command stream (0 = none) |
| `<$35>` | column counter within the screen, 0..40 |
| `<$36>` | columns left before the first edge's screen is full |
| `<$37>` | columns left before the second edge's screen is full |
| `<$39>` | columns left in the first stream's current command |
| `<$3A>` | columns left in the second stream's current command |
| `<$46>` (word) | status block; `+3` holds the level number (1..9) |

The direct page register is `$CC`; the variables live at `$CC00 + offset`.

## 3. Video memory

* `$4000-$5FFF` is the screen window: 8000 bytes per plane, 40 bytes per row,
  one byte = eight horizontal pixels, bit 7 leftmost.
* Bit 0 of `$E7C3` (the PRC) selects the plane: **1 = shape, 0 = colour**.
* A colour byte is `(edge_colour << 3) | background`, i.e. `$F8` = white edge
  on black; the painter always writes `< $1D>` as the colour byte.
* **Only `$4000-$5FFF` is video memory.**  The painter computes addresses with
  16-bit arithmetic and can go outside the window; the machine simply does not
  write there.  The port must drop such writes instead of wrapping the
  address into a byte array, otherwise a column aimed at the zero page lands
  on the top rows of the screen.

## 4. The painter `$BF4A`

One call paints byte columns until the current command's run is exhausted or
the screen is full (column counter reaches 41).  A command is two bytes:
`(run length, code)`; `run length` is the number of byte columns the command
covers, `code` selects the shape of the edge.

### Entry

```asm
BF4A  LDA <$36      ; columns left before the screen is full
BF4C  STA <$35
BF4E  CLR <$04      ; this is the first edge: objects may be drawn
BF50  LDU <$2B      ; video address of the column
BF52  LDX <$2F
BF54  LEAX 1,X      ; X points at the code byte
BF56  LDB <$39      ; columns left in the current command
BF58  BRA $BF5C
BF5A  LDB ,X+       ; next command: load its run length, advance X
BF5C  LBEQ $C00E    ; run length 0 = end of stream
BF60  STB <$18      ; remember it for the per-column loop
BF62  LDB ,X        ; the code byte
BF64  BITB #$40
BF66  LBNE $C00F    ; bit 6 set: the filled/thick family
BF6A  ANDB #$3F
BF6C  BNE  $BF98    ; non-zero: a plain stroke
```

`$BF5C` is also a public entry point: the driver calls it directly for the
second edge, with `U`, `X`, `B` and `<$35>` already loaded.  The translation
therefore has to accept an entry at `$BF5C` without running the prologue.

The `B` loaded at `$BF62` is the code byte, and `$BF5C` tests it for zero
(`LBEQ $C00E`).  That is the **only** end-of-stream test: a zero *run length*
is the terminator.

### Form A — code low bits zero (`$BF6E`)

```asm
BF6E  LDA <$35
BF70  CMPA #$28     ; BCC when A >= 40 (inside the screen)
BF72  BCC  $BF7C
BF74  CLR  ,U       ; clear the shape byte at the base
BF76  TST  <$35
BF78  LBEQ $C03B    ; first column of a screen: remember the base
BF7C  LEAU -1,U
BF7E  LDB  #$FF
BF80  STB  ,U       ; a full byte of edge pixels
BF82  ...           ; colour plane: write <$1D> at the same address
BF96  BRA  $BFF1
```

A zero code draws a **flat run of eight pixels** at one row: a horizontal
plateau.

### Form B — plain height (`$BF98`)

```asm
BF98  LDA #$28
BF9A  TST ,X
BF9C  BMI $BF9F
BF9E  NEGA          ; bit 7 clear = the edge goes up
BF9F  STA <$26      ; step = +40 (down) or -40 (up)
BFA1  LDB <$35
BFA3  CMPB #$28
BFA5  BCC $BFC1     ; outside the screen: skip the clear
BFA7  PSHS $40      ; <-- saves U (mask bit 6), NOT A
BFA9  LDB ,X
BFAB  ANDB #$3F
BFAD  ASLB          ; height * 2
BFAE  CMPB #$04
BFB0  BEQ $BFB4
BFB2  LDB #$08      ; 8 rows, except the code that doubles to 4
BFB4  CLR ,U
BFB6  LEAU A,U      ; A is a SIGNED byte: -40 goes up
BFB8  DECB
BFB9  BNE $BFB4
BFBB  TST <$35
BFBD  BEQ $C039     ; first column: remember the base
BFBF  PULS $40      ; restores U
```

The `height * 2 == 4` case is the only use of the height value: it selects
**four rows instead of eight**.  Everything else is a fixed eight-row stroke.

### The diagonal stroke (`$BFC1`)

```asm
BFC1  LEAU -1,U
BFC3  LDB #$80
BFC5  STB <$16      ; pattern: leftmost pixel
BFC7  LDA <$16
BFC9  LDB ,X
BFCB  BITB #$02
BFCD  BEQ  $BFD3
BFCF  LSR  <$16
BFD1  ORA  <$16     ; bit 1 set: two-pixel-wide stroke
BFD3  STA  ,U       ; shape byte
BFD5  ...           ; colour plane: write <$1D> at ,U
BFE9  LDA <$26
BFEB  LEAU A,U      ; one row down or up
BFED  LSR <$16
BFEF  BCC $BFC7     ; eight pixels: the carry is the last bit shifted out
```

Eight iterations, one row per pixel, pattern shifted right: a 45-degree
diagonal within the byte column.  The stroke ends one byte past its last
pixel, which the next column's `LEAU -1,U` (or `LEAU 2,U`) compensates.

### End of a column (`$BFF1`)

```asm
BFF1  TST <$04
BFF3  BNE $BFF8
BFF5  JSR $C3AD     ; objects of this column (first edge only)
BFF8  LDA <$35
BFFA  INCA
BFFB  CMPA #$29
BFFD  BCC  $C00E    ; 41 = screen full, return
BFFF  STA  <$35>
C001  LEAU 2,U
C003  DEC  <$18
C005  LBNE $BF62    ; next column of the same command
C009  LEAX 1,X      ; next command
C00B  JMP  $BF5A
```

`$C3AD` (draw the column's objects) is stubbed out of the port: it does not
touch the terrain.

### Form C — bit 6 set (`$C00F`)

Two sub-cases selected by the low six bits:

```asm
C00F  ANDB #$3F
C011  BEQ  $C076    ; zero: a solid block
C013  STB  <$14     ; otherwise: `height` rows per pixel
```

* **`$C076` (zero)**: clears `<$18>` rows along the step (`$C087`), then writes
  a `$80` byte per column, one row apart (`$C09A`) — the wall of a cave,
  filled across the whole run.  At the first column of a screen the base is
  not saved; the pass restarts from `<$02>`.
* **`$C013` (non-zero)**: clears `8 * height` rows (`$C02A`), then the loop at
  `$C04D` writes the mask at every row, `height` times, and halves the mask
  (`$C06F`) until the eight pixels are done — a **thick stepped edge**.

The loop at `$C04D` branches back while the carry is **clear** (`BCC`); the
first version branched while it was set, so it ran two iterations instead of
sixteen and ate a column of the level.

## 5. The driver `$BE2D`

```asm
BE2D  LDX <$2F / STX <$31      ; save the stream pointer (unused later)
BE31  LDX <$33 / BEQ $BE7F     ; no second stream -> skip its pass
BE35  LDA <$37 / STA <$35
BE39  LDU <$2D                 ; second edge's video address
BE3B  LDX <$33 / LEAX 1,X      ; its code byte
BE3F  LDB <$3A                 ; its current run
BE41  LDA #$01 / STA <$04      ; objects are not drawn on this pass
BE45  JSR $BF5C                ; paint the second edge (no prologue)
BE48  LDA <$37 / BEQ $BE56
BE4C  DEC <$37 / LDU <$2D / LEAU -1,U / STU <$2D
BE54  BRA $BE7F
BE56  LDU <$02 / STU <$2D      ; screen full: restart from the saved base
BE5A  ...                      ; advance the second stream (same code as
                               ; the first one, one variable set lower)
BE7F  LDX #$CC75 / TST ,X / BEQ ...
BE86  JSR $C48A                ; animate objects (stubbed)
BE89  JSR $BF4A                ; paint the first edge
BE8C  LDA <$36 / BEQ $BE9A
BE90  DEC <$36 / LDU <$2B / LEAU -1,U / STU <$2B
BE98  BRA $BEFA
BE9A  LDU <$02 / STU <$2B      ; screen full
BE9E  LDX <$2F
BEA0  LDA 1,X / ANDA #$7F / CMPA #$40
BEA6  BNE  $BEAE
BEA8  LEAX 2,X / LDA ,X / STA <$39
BEAE  DEC <$39 / BNE $BEF8
BEB2  LEAX 2,X / LDA ,X / STA <$39
BEB8  PSHS C                   ; keep X across the level-end test
BEBA  ...  CMPX <end of level N> -> next level, colour, JSR $BCED
BEE1  CMPX #$B08B              ; end of the first region?
BEE6  LDU #$B462 / STU <$33    ; switch to the second stream
BEEB  LDA ,U / STA <$3A
BEEF  LDU #$42A8 / STU <$2D    ; its video base
BEF4  LDA #$28 / STA <$37
BEF8  STX <$2F
BEFA  ...                      ; spawn objects (see §9)
```

Notes that matter:

* The second edge is painted **first**, directly into `$BF5C`.  Its base is
  `<$2D>`, its column counter `<$37>`, its run `<$3A>`.
* `$B08B` is a **wall inside the first stream**: when the first pointer
  reaches it, the ceiling continues from `$B462` with base `$42A8`.  That is
  how level 2 gets a roof although its descriptor declares a single stream.
* The level-end test compares `X` with `(*($BC6D + 3*(level-1)))`.  When it
  matches, the *game* advances the level; the painter itself has no notion of
  level length.
* `LDX #$CC75` is an immediate load (byte `8E`), not an absolute read; the
  disassembler prints it without the `#`.

## 6. The mirrored banks (`$A4A6`)

Levels 6-9 never exist in the binary: at start-up the game builds two banks
by walking `$AF7B-$B409` and `$B462-$B764` **backwards**, storing each pair
swapped and flipping bit 7 of the code byte.  The translation is six lines
(see `build_mirrored_banks` in C++ and Python):

```
for x from top down to bottom+1:
    code = mem[x], if code != 0: code ^= 0x80
    run  = mem[x-1]
    mem[u] = run; mem[u+1] = code; u += 2
mem[u] = 0
```

With the banks built, levels 6-9 decode exactly like 1-5.

## 7. From frames to a ground/ceiling profile

`rom_terrain.py` assembles the level strip from the frames.  The model is
empirical and checked, not assumed:

* **screen pixel x of frame k is world pixel `8k + x`**; the harness lays
  every frame at that offset and keeps the first value it finds.  The check is
  the number of columns where two frames place a world pixel at rows more
  than one apart: zero on all nine levels, so the model is exact;
* for every byte column, the profile takes the first and last row of each of
  its eight pixels (the shape byte's bits, MSB = leftmost);
* a column with a set pixel gives the ground (last row); it gives a ceiling
  (first row) only when the span exceeds 12 rows;
* ceilings shorter than three columns are dropped: a vertical wall in the
  ground puts two separated pixels in one byte column and reads as a roof;
* the first 320 pixels of the assembly belong to the screen before the level
  starts, so the level's own column 0 is at offset 320;
* the number of pixels is `8 * frames`; level 5 stops at `$B461` (its table
  entry points into the mirrored bank on purpose, because the scroll stops on
  the flower).

This is what `rom_level01..09.json` hold, and what the v5 pack encodes.

## 8. The five bugs that blocked the port

Recorded because each one produced a plausible but wrong picture, and each is
easy to reintroduce.

| # | Symptom | Cause | Fix |
|---|---|---|---|
| 1 | every stroke went the wrong way / off by one row | `LEAU A,U` with `A` = `$D8` treated as unsigned | sign-extend the byte (`signed(a)`) |
| 2 | one column differed at the first screen edge | `CMPx` carry was read backwards | carry means **borrow** (`A < M`); `BCC` branches when it is clear |
| 3 | thick edges were one column short | `$C04D`'s outer loop branched on carry **set** | branch on carry **clear** (sixteen iterations, not two) |
| 4 | the pointer after a clear was four rows off | `PSHS $40` / `PULS $40` save **U**, mask bit 6; the port saved A | push/pop `U` |
| 5 | the second screen used the previous command's code | `$BF62` was cached across the loop | reload the code byte from `,X` every iteration |

A sixth, unrelated to the algorithm: the C++ test harness loaded the whole
`.bin` file **including its 5-byte container header**, shifting every address
by five.  `tools/analyze.py` strips it (`kind, length big-endian, load
address big-endian`); the C++ loader must do the same.

## 9. What is not ported yet

* `$C3AD` (objects of a column), `$C48A` (object animation), `$C9A2` (sound)
  are stubs in the oracle and absent from the port.  The object spawner at
  `$BEFA` **is** understood: `<$20>` counts columns, each 4-byte record is
  `(type, variant, column word)`, the record is consumed when `<$20> >=
  column`, and a spawned object is written into the queue at `$CD94` (7-byte
  records: counter, x, `$50`, type, 0, 1, optional value from `$A170` for
  type 7).
* The port does not reproduce the level change inside `$BE2D` (it stops at
  the end address instead); the game owns level progression.
* `$CC75` is a flag that enables object animation; in the harness it is zero.

## 10. Validation protocol

```
make -j8
python3 tools/check_stream_port.py
```

The tool runs the C++ painter and the machine harness level by level and
compares:

1. every one of the 8000 bytes of the shape plane, after every call;
2. the assembled ground and ceiling profiles with `work/data/rom_levelNN.json`.

Result at commit `924fbb2` + the C++ port:

| Level | Calls | Frames differing | Bytes | Profile |
|---|---|---|---|---|
| 1 | 376 | 0 | 0 | 3008 px, 0/0 |
| 2 | 385 | 0 | 0 | 3080 px, 0/0 |
| 3 | 390 | 0 | 0 | 3120 px, 0/0 |
| 4 | 395 | 0 | 0 | 3160 px, 0/0 |
| 5 | 237 | 0 | 0 | 1896 px, 0/0 |
| 6 | 391 | 0 | 0 | 3128 px, 0/0 |
| 7 | 375 | 0 | 0 | 3000 px, 0/0 |
| 8 | 403 | 0 | 0 | 3224 px, 0/0 |
| 9 | 416 | 0 | 0 | 3328 px, 0/0 |

3368 calls, zero differing byte.  The Python port gives the same result with
`python3 tools/terrain_port.py --level N --compare M`.

## 11. C++ API

`src/data/terrain_stream.h`:

```cpp
namespace pulsar::data {

class MachineImage {           // 64 KB of the machine's memory
  public:
    bool load(const std::vector<std::uint8_t>& bytes, std::uint16_t address);
    std::uint8_t read(std::uint16_t) const;
    void write(std::uint16_t, std::uint8_t);
};

struct TerrainEdges {
    std::vector<std::int16_t> ground;    // one row per pixel column, -1 = none
    std::vector<std::int16_t> ceiling;
};

void build_mirrored_banks(MachineImage&);          // $A4A6
bool decode_level(MachineImage&, int level, TerrainEdges&);   // 0-based
}
```

`decode_level` reads the descriptor where the machine reads it (`$BBEF +
14*level`), builds the mirrored banks beforehand, runs `$BE2D` until the end
address (with the level-5 override), and returns the assembled profiles.  It
costs a few milliseconds per level at most; it is meant to run at load time.

The debug option `--stream-vram <level> <out> <pulsar.bin>` dumps the shape
plane after every call (one 8192-byte record per call) for the checker.  It
is compiled only in the development build, and it refuses to write over its
input.
