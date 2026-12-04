# 06 — The terrain renderer, disassembled and annotated

> **Status (2026-12-02).**  The disassembly below is useful, with two
> corrections.  `PSHS $40` / `PULS $40` at `$BFA7`/`$BFBF` save and restore
> **U** (mask bit 6), not B — that is what puts the video pointer back after
> the clear loop; the annotations were wrong.  And the "other half `$C5A1`"
> is a *different* renderer: the painter itself advances the cursor, one byte
> column per call.  The complete, validated translation is in
> [`10-terrain-painter-port.md`](10-terrain-painter-port.md).

`$BF4A` is the routine that draws the ground and the ceiling.  It is called from
the per-frame routine `$BE2D`, once per frame, and draws the columns that have
just scrolled in.

The block below is the exact disassembly produced by `tools/d6809.py` on
`PULSAR.BIN`; the comments are mine.

## State it works on

| Variable | Meaning |
|---|---|
| `<$2F>` | pointer into the level command stream |
| `<$39>` | columns left in the current command |
| `<$2B>` | video address of the column being drawn (`$4000 + y*40`) |
| `<$35>` | column counter within the screen, 0..40 |
| `<$36>` | columns left in this screen |
| `<$1D>` | colour of the edge |
| `<$04>` | 0 = draw the objects too, 1 = edges only |
| `<$18>` | copy of the current run length |
| `<$26>` | row step: `+40` (down) or `-40` (up) |
| `<$16>` | pixel pattern being built, starts at `$80` |

## Entry and command dispatch

```asm
BF4A  96 36      LDA  <$36          ; x = columns left in this screen
BF4C  97 35      STA  <$35
BF4E  0F 04      CLR  <$04          ; objects will be drawn
BF50  DE 2B      LDU  <$2B          ; U = video address of the column
BF52  9E 2F      LDX  <$2F
BF54  30 01      LEAX 1,X           ; point at the command byte
BF56  D6 39      LDB  <$39
BF58  20 02      BRA  $BF5C
BF5A  E6 80      LDB  ,X+           ; next run length
BF5C  10 27 00 AE LBEQ $C00E        ; 0 = end of stream
BF60  D7 18      STB  <$18          ; remember the run length
BF62  E6 84      LDB  ,X            ; the command byte
BF64  C5 40      BITB #$40
BF66  10 26 00 A5 LBNE $C00F        ; bit 6 set -> filled form
BF6A  C4 3F      ANDB #$3F
BF6C  26 2A      BNE  $BF98         ; height != 0 -> line form
```

So a command is `({run length}, {height code})`, and the height code has three
forms: zero, a plain value, or a "bit 6" variant with its own two sub-cases.

## Form 1 — height 0 (a single point)

```asm
BF6E  96 35      LDA  <$35
BF70  81 28      CMPA #$28          ; outside the screen?
BF72  24 08      BCC  $BF7C
BF74  6F C4      CLR  ,U            ; clear the shape byte
BF76  0D 35      TST  <$35
BF78  10 27 00 BF LBEQ $C03B        ; first column: remember the base
BF7C  33 5F      LEAU -1,U          ; one column left
BF7E  C6 FF      LDB  #$FF
BF80  E7 C4      STB  ,U            ; shape byte = all pixels
BF82  B6 E7 C3   LDA  $E7C3         ; select the colour plane
BF85  84 FE      ANDA #$FE
BF87  B7 E7 C3   STA  $E7C3
BF8A  96 1D      LDA  <$1D
BF8C  A7 C4      STA  ,U            ; write the edge colour
BF8E  B6 E7 C3   LDA  $E7C3         ; back to the shape plane
BF91  8A 01      ORA  #$01
BF93  B7 E7 C3   STA  $E7C3
BF96  20 59      BRA  $BFF1
```

A zero-height command draws **one full byte** (8 pixels) of the edge colour: a
vertical stroke.

## Form 2 — a plain height (the line form)

```asm
BF98  86 28      LDA  #$28          ; 40 bytes = one row
BF9A  6D 84      TST  ,X
BF9C  2B 01      BMI  $BF9F
BF9E  40         NEGA               ; bit 7 clear -> go up
BF9F  97 26      STA  <$26          ; row step = +40 or -40
BFA1  D6 35      LDB  <$35
BFA3  C1 28      CMPB #$28          ; only inside the screen
BFA5  24 1A      BCC  $BFC1
BFA7  34 40      PSHS U             ; mask $40 = U (not A, not B)
BFA9  E6 84      LDB  ,X
BFAB  C4 3F      ANDB #$3F
BFAD  58         ASLB               ; height * 2
BFAE  C1 04      CMPB #$04
BFB0  27 02      BEQ  $BFB4
BFB2  C6 08      LDB  #$08          ; 8 rows, unless the code doubled to 4
BFB4  6F C4      CLR  ,U            ; clear the gap
BFB6  33 C6      LEAU A,U
BFB8  5A         DECB
BFB9  26 F9      BNE  $BFB4
BFBB  0D 35      TST  <$35
BFBD  27 7A      BEQ  $C039         ; first column: remember the base
BFBF  35 40      PULS U             ; restore the video pointer
```

The `height * 2` test is the only place the height value itself is used: it
picks **4 rows instead of 8** for one particular code.  Everything else in this
form is a fixed 8-row stroke.

## The stroke

```asm
BFC1  33 5F      LEAU -1,U           ; one column left
BFC3  C6 80      LDB  #$80
BFC5  D7 16      STB  <$16           ; pattern = leftmost pixel
BFC7  96 16      LDA  <$16
BFC9  E6 84      LDB  ,X
BFCB  C5 02      BITB #$02
BFCD  27 04      BEQ  $BFD3
BFCF  04 16      LSR  <$16
BFD1  9A 16      ORA  <$16           ; bit 1 set -> two-pixel wide stroke
BFD3  A7 C4      STA  ,U             ; shape
BFD5  B6 E7 C3   LDA  $E7C3         ; colour plane
BFD8  84 FE      ANDA #$FE
BFDA  B7 E7 C3   STA  $E7C3
BFDD  96 1D      LDA  <$1D
BFDF  A7 C4      STA  ,U
BFE1  B6 E7 C3   LDA  $E7C3         ; shape plane
BFE4  8A 01      ORA  #$01
BFE6  B7 E7 C3   STA  $E7C3
BFE9  96 26      LDA  <$26
BFEB  33 C6      LEAU A,U            ; one row down or up
BFED  04 16      LSR  <$16
BFEF  24 D6      BCC  $BFC7          ; eight pixels
```

Eight iterations, each writing one shape byte and one colour byte, moving one
row per pixel.  The pattern starts at `$80` and shifts right, so the stroke is a
**diagonal**: that is what makes the sloped edges of the terrain.

## End of a column

```asm
BFF1  0D 04      TST  <$04
BFF3  26 03      BNE  $BFF8
BFF5  BD C3 AD   JSR  $C3AD          ; draw the objects of this column
BFF8  96 35      LDA  <$35
BFFA  4C         INCA
BFFB  81 29      CMPA #$29
BFFD  24 0F      BCC  $C00E          ; screen full -> return
BFFF  97 35      STA  <$35
C001  33 42      LEAU 2,U            ; next column, one byte apart
C003  0A 18      DEC  <$18
C005  10 26 FF 59 LBNE $BF62         ; repeat for the whole run
C009  30 01      LEAX 1,X
C00B  7E BF 5A   JMP  $BF5A          ; next command
```

## Form 3 — bit 6 set

Two sub-cases, selected by the low six bits:

```asm
C00F  C4 3F      ANDB #$3F
C011  27 63      BEQ  $C076         ; zero -> solid block
C013  D7 14      STB  <$14          ; otherwise a thicker stroke
```

* **`$C076` (zero)**: clears `<$18>` rows (the whole run) and then draws one
  solid byte per column — a filled rectangle, the "wall" of a cave.
* **`$C013` (non-zero)**: clears `height*8` rows, then draws a stroke of
  `height` pixels repeated over the run — a thicker, stepped edge.

## What this tells us, and what it does not

**Established.** A command is a run length plus a height code; the edge is drawn
as a diagonal stroke of eight pixels, one column at a time, and the video plane
is selected through bit 0 of `$E7C3`.  The 4-versus-8 row choice and the
`bit 6` variants are visible in the code above.

**Not established.** Where the *magnitude* of a slope comes from.  The
`table * count` arithmetic I modelled earlier lives at `$C60B`, inside the
routine at `$C5A1` — a **different** renderer, not this one.  So my "rows *
count per command" model was applied to the wrong routine, which is why the
port's terrain never matched.

The next step is to read `$C5A1` the same way: it is the other half of the
system, and it is the one that uses the two row-scale tables at `$AC5F` and
`$AC62`.

## The other half — `$C5A1`, the column advance

This is where the two row-scale tables are used, and where a command actually
*moves* the drawing pointer:

```asm
C5A1  34 30      PSHS X,U
C5A3  DE 2B      LDU  <$2B          ; edge 1: video address of the column
C5A5  9E 2F      LDX  <$2F          ; and its stream
C5A7  D6 39      LDB  <$39          ; columns left in the command
C5A9  0F 38      CLR  <$38
C5AB  20 2B      BRA  $C5D8
; two other entry points load the same state for edge 2 ($C5CC) and for a
; partial command ($C5AD)

C5D8  0C 1E      INC  <$1E          ; column counter for the level
C5DA  96 38      LDA  <$38
C5DC  91 19      CMPA <$19          ; screen width reached?
C5DE  27 65      BEQ  $C645
C5E0  30 01      LEAX 1,X
C5E2  20 08      BRA  $C5EC
C5E4  96 38      LDA  <$38
C5E6  91 19      CMPA <$19
C5E8  27 5B      BEQ  $C645
C5EA  E6 80      LDB  ,X+           ; run length
C5EC  5D         TSTB
C5ED  27 AB      BEQ  $C59A          ; 0 = end of stream
C5EF  0F 0E      CLR  <$0E
C5F1  A6 84      LDA  ,X
C5F3  84 7F      ANDA #$7F
C5F5  81 40      CMPA #$40
C5F7  27 12      BEQ  $C60B          ; bit 6 form
C5F9  96 19      LDA  <$19
C5FB  90 38      SUBA <$38          ; remaining columns on this screen
C5FD  D7 1A      STB  <$1A
C5FF  91 1A      CMPA <$1A
C601  24 04      BCC  $C607
C603  0C 0E      INC  <$0E          ; the command straddles the screen edge
C605  1F 89      TFR  A,B           ; clip it
C607  A6 84      LDA  ,X
C609  84 7F      ANDA #$7F
C60B  10 8E AC 5F LDY  #$AC5F        ; first row-scale table
C60F  85 40      BITA #$40
C611  27 06      BEQ  $C619
C613  10 8E AC 62 LDY  #$AC62        ; second row-scale table
C617  84 3F      ANDA #$3F
C619  A6 A6      LDA  A,Y           ; rows per column
C61B  34 04      PSHS B
C61D  3D         MUL                ; D = rows * run length
C61E  86 28      LDA  #$28          ; 40 bytes per row
C620  3D         MUL                ; D = low(D) * 40
C621  6D 84      TST  ,X
C623  2B 06      BMI  $C62B
C625  DD 00      STD  <$00
C627  4F 5F      CLRA / CLRB
C629  93 00      SUBD <$00          ; bit 7 clear -> negate
C62B  33 CB      LEAU D,U           ; <-- the vertical move of the whole command
C62D  35 04      PULS B
C62F  A6 80      LDA  ,X+
C631  84 7F      ANDA #$7F
C633  81 40      CMPA #$40
C635  27 B3      BEQ  $C5EA
C637  33 C5      LEAU B,U           ; ... and the horizontal move
C639  DB 38      ADDB <$38
C63B  D7 38      STB  <$38
C63D  0D 0E      TST  <$0E
C63F  27 A3      BEQ  $C5E4
C641  30 1E      LEAX -2,X          ; rewind: the command continues next screen
C643  20 9F      BRA  $C5E4
```

The key line is `$C62B`: **the pointer moves vertically once per command**, by
`((table * run length) & 0xFF) * 40` bytes, and bit 7 clear means "go up".  The
horizontal move is the same run length, in columns.  `$C603` is the clipping
that lets a command span a screen boundary.

So the geometry I modelled *is* here — but it belongs to this routine, not to
`$BF4A`, and the drawing then happens at the new pointer.  That is why the port
looked plausible in structure but wrong in detail: I had the arithmetic right
and the pipeline wrong.

To finish, the remaining question is only *which* routine runs first for a given
column and how `< $19>` (the screen width in columns) is set.  Both are visible
in the state: `<$19>` is written by the level set-up, and the entry point used
tells us which edge is being advanced.
