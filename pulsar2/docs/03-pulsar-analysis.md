# 03 — Pulsar: analysis notes

`PULSAR.BIN`, 10 990 bytes loaded at `$A000`, entry point `$A000`. Same skeleton
in `ELIMIN.BIN` (`$7000`) and `YETI.BIN` (`$A000`).

## Startup sequence (`$A000`)

```
A000  86 CC        LDA  #$CC
A002  1F 8B        TFR  A,DP          ; direct page = $CC00
A004  8E 00 00     LDX  #$0000
A007  9F 3D        STX  <$3D          ; clear $CC3D
A009  10 CE CB FE  LDS  #$CBFE         ; stack, just under the direct page
A00D  C6 14        LDB  #$14
A00F  BD E8 03     JSR  $E803          ; BIOS init
A012  B6 E7 C3     LDA  $E7C3
A015  84 C7        ANDA #$C7
A017  8A 04        ORA  #$04
A019  B7 E7 C3     STA  $E7C3          ; set video mode bits
...
A029  4F 5F        CLRA / CLRB
A02B  FD E7 CE     STD  $E7CE          ; joystick PIA probe
A02E  CC A5 5A     LDD  #$A55A
A031  FD E7 CC     STD  $E7CC
A034  10 B3 E7 CC  CMPD $E7CC
A038  26 0D        BNE  $A047          ; no game port
```

`<$0C>` becomes a "game extension present" flag; the game then works with
keyboard and/or joystick.

## Code map

`tools/map.py` walks the code recursively from the entry point. Of 10 990
bytes, 4 524 are decoded as instructions; the rest is data.

| Range | Kind | Notes |
|---|---|---|
| `$A000-$A358` | code | startup, machine setup, main loop |
| `$A4A6-$A50A` | code | asset unpacker (three banks) |
| `$A50B-$A5B7` | code | screen clear / plane copy, drawing routine `$A568` |
| `$A5B8-$A7B9` | code | title screen, menus, delays |
| `$A7BA-$AD9D` | data | tables, sprite index (`$AB0C`, `$AB1B`, `$ABDD` …) |
| `$ADBE-$BC89` | data | artwork blobs |
| `$BC8A-$C9E2` | code | game logic, scoring, demo mode |
| `$CA2C-$CAED` | data | level / shape tables |

## Asset pipeline

Three banks are unpacked from the binary into RAM at fixed addresses:

| Source | Destination | Transform |
|---|---|---|
| `$AF7B-$B409` (1 166 B) | `$CD9B` | pairs read backwards, bit 7 of the second byte toggled |
| `$B462-$B764` (770 B) | `$D601` | same |
| `$B7D5-$BB99` | `$D233` | word table: `0x0590 - word`, plus a 2-byte payload per entry |

`$BB99` is read as a sprite directory. Each entry gives a pointer and a length,
which is how individual sprites are addressed.

### What the banks are *not*

Replaying the same transform in Python and rendering the result as
1-byte-per-row bitmaps (`tools/gfx_probe.py`) gives noise, and a byte histogram
that is far too flat for hand-drawn 1984 artwork. Combined with the source
bytes themselves (`25 55 42 40 24 24` in `$AF03-$B408`), the conclusion is that
this region holds **colour-plane data** (two 3-bit indices per byte), not shape
bitmaps. The shape data must come from elsewhere.

### Corrected code/data boundary

`$ADBE-$ADCB` is a short **code stub**, not data:

```
ADBE  E6 C0     LDB  ,U+
ADC0  27 F9     BEQ  $ADBB
ADC2  10 AE C1  LDY  ,U++
ADC5  8D D7     BSR  $AD9E
ADC7  BD C9 A2  JSR  $C9A2
ADCA  20 F2     BRA  $ADBE
```

So the artwork/table data really starts at `$ADCC`. The region map produced by
`tools/map.py` is consequently off by a few bytes at each code/data boundary,
which matters when decoding tables.

### Sprite drawing (`$A568`) — verified

The routine draws **3 bytes per row** (24 pixels wide) and N rows, reading one
shape byte per VRAM byte from `X`, and *generating* the colour byte from a ramp
(`$F8`, `$F0`, `$E8` … then wrapped by `ANDA #$38`). So at least one class of
sprite has no colour data at all: its colours are computed by the sprite routine.

## Blitter (`$A568`)

```
        JSR  $A201          ; screen address from (x,y) -> U
        LDA  #$F8
        STA  <$1B          ; colour byte generator
        LDB  #3            ; three rows
row:    LDA  ,X+           ; shape byte from source
        STA  ,U            ; to shape plane
        ... set PRC to colour plane ...
        LDA  <$1B
        STA  ,U+
        SUBA #8            ; next colour index
        ANDA #$38
        BNE  keep
        LDA  #$F8          ; wrap
keep:   ... set PRC back to shape plane ...
        DECB
        BNE  row
```

Colour is generated procedurally (`$F8`, `$F0`, `$E8` …: two 3-bit indices
decrementing by one per row) — a vertical shading ramp reused for many sprites.

## Compression

The artwork blobs use a three-byte RLE command `00 nn vv` = `nn` copies of `vv`,
anything else is a literal byte. Because the screen is mostly empty, one full
blank line is a single `00 28 00` command; hundreds of them appear in the
graphics region.

## Open questions

1. Exact semantics of the three PRC bit combinations (plane selection).
2. Which sprite directory entry maps to which game object.
3. The 17-byte `.BAS` stub present identically on all three games (probably a
   chained BASIC loader, still to be decoded).
4. Sound: the buzzer pattern is driven from `$E7C1`; needs a pass on the game
   loop to recover the effect table.

## Offline harness (`tools/trace.py`)

Static analysis alone could not decide what the artwork blobs are, so the
binaries can be *run* in a Python harness: a 6809 interpreter (`tools/m6809.py`)
plus a minimal machine (RAM, a banked video window, I/O latches) and stubs for
the three BIOS entry points. It is an analysis tool and is never linked into the
port.

Two design choices make it assumption-free:

* every write to `$4000-$5FFF` is stored in a **separate 8 KB bank keyed by the
  PRC low nibble**, so nothing depends on knowing the plane selection in
  advance; the real shape plane simply stands out when the banks are rendered;
* the BIOS entries are intercepted before execution, so no ROM image is needed.

Result at 125 000 instructions of `PULSAR.BIN`:

```
$ python3 tools/trace.py work/extract/PULSAR.bin \
          --steps 125000 --idle 10000000 --scale 1 --dump out/
  bank 0x05:   17824 writes, 1824 non-zero bytes   <- shape plane
  bank 0x04:    9824 writes, 8000 non-zero bytes   <- colour plane
```

The composited screen is `work/reference/title.png`: **"PULSAR II"**, magenta
with a cyan drop shadow, which also confirms the cartridge title. The `.BAS`
stub and the cassette label only say "PULSAR".

Running further (310 000 instructions) reaches the game's idle/demo loop at
`$BF14`: the program has cleared the screen and is waiting for a key through
`$E806`, which the harness answers with "no key". Driving keys is the next step.

## Text, keys and menus

**Character generator.** The text routine at `$A1E4` does `LDX #$E74D`, adds
`code * 8`, then reads 8 bytes *backwards*. The glyphs therefore live at
`$E745 + code*8`, i.e. `$E845` and up for printable ASCII — inside the MC6846
ROM. The game uses the BIOS font; the harness injects a substitute 8×8 table at
that address (`work/reference/font/8x8.bin`, converted from a Linux console font) so the
text is readable. The port will need its own font anyway.

**Key codes.** `tools/brutekeys.py` runs the same binary once per candidate code
and compares the sequence of screens. Only two codes change anything:

| Code | Effect |
|---|---|
| 8 | a single extra screen (matches the `CMPB #8` test at `$A712`) |
| 9 | leaves the menu and reaches the game |

**Menu layout** (recovered from the character log, `work/reference/menu.png`):

```
 row  93   Auteur: Pascal PELLIER
 row 105   Copyright (C) 1984 LORICIELS
 row 120   Meilleur score: 00000
 row 140  Niveau:              [slider]
 row 152       Facile                        Difficile
 row 165  Selectionnez le niveau avec les fleches
 row 180  Selectionnez <1> ou <2> joueurs
 row 192  ou le mode Entrainement <E>
```

The title logo scrolls up out of the screen before the menu appears; the game
then animates a selection slider between "Facile" and "Difficile".

**The playfield is mostly black by design.** Once past the menu the game draws
the HUD (`Joueur 1: 00000`, `Etape :`) and a nearly empty screen. That is not a
harness bug: the game is a corridor shooter whose field is black, with two lines
(ground and ceiling) and rockets, all of which scroll.

## Verification by OCR

`tools/ocr.py` runs tesseract over the recovered screens, so the content is
checked by an independent tool rather than by eye.

Plain OCR on the title fails, by design: it is a **wordmark**, not type — the
letters carry a 3-D shadow and touch each other. Isolating the magenta face
layer separates the glyphs:

```
$ python3 tools/ocr.py work/reference/title.png --layer
  psm 7: 'PULSAF Ll'
```

`R` read as `F` and the two `I` as `Ll` are the usual confusions on a stylised
wordmark, so the title is **PULSAR II**, confirmed.

The menu, drawn with the character generator, comes out almost verbatim:

```
$ python3 tools/ocr.py work/reference/menu.png
  psm 6: 'Auteur: Pascal PELLIER Copyright C) 1984 LORICIELS
          Meilleur score: Hb666 Hiveau: es, Facile Difficile
          Selectionnez le niveau avec les fleches
          Selectionnez 17> ou t27> joueurs
          ou le mode Entrainement <b>'
```

(`Hb666` = `00000`, `Hiveau` = `Niveau`, `17>`/`t27>` = `<1>`/`<2>`,
`<b>` = `<E>`.) That matches the layout rebuilt from the character log, line for
line, which is a good independent check of both.

## Input: keyboard in the menus, joystick in flight

`$C9A2` is the single input entry point (called from seven places):

```
C9A2  PSHS A,B,X
C9A4  TST  <$48          ; in game?
C9A6  BEQ  $C9C9         ;   no  -> keyboard path
C9A8  JSR  $E809         ;   yes -> BIOS poll
C9AB  LBCS $A5CC         ;         carry -> back to the menu
C9AF  TST  <$0C          ; game extension present?
C9B1  BEQ  $C9C7         ;   no  -> nothing to read
C9B3  LDA  $E7CC / ANDA #$0F / CMPA #$0F / LBNE $A5CC   ; direction
C9BE  LDA  $E7CD / ANDA #$40 / LBEQ $A5CC               ; button
C9C7  PULS A,B,X / RTS
C9C9  JSR  $E806 / CMPB #3 / LBEQ $A5CC   ; key 3: leave
C9D2  CMPB #2 / BNE ...                  ; key 2: pause/wait
```

So:

| Context | Source | Codes |
|---|---|---|
| menu | keyboard, `$E806` | 8 and 9 (arrows), the only two that change the screen |
| in game | **game port**, `$E7CC` bits 0-3 | direction, **active low** |
| in game | **game port**, `$E7CD` bit 6 | fire button |
| in game | keyboard | 2 = pause, 3 = back to the menu |

The ship is therefore **joystick-driven**; there is no keyboard flight control.
The harness reproduces this: holding a direction long enough makes the ship hit
the ground and the game prints `Joueur 1` (game over), which is how the input
path was confirmed.

## PRC semantics (documented, finally)

Two independent sources agree:

* the EPI bulletin on the Thomson machines: *"L'adresse du PRC système est E7C3
  sur TO7-TO9"*, with the canonical sequence `POKE PRC, PEEK(PRC) AND 254` to
  select the colour bank, then `OR 1` to come back to the shape bank;
* the TO8 technical manual, which gives the MC6846 register map used here:

| Address | Register |
|---|---|
| `$E7C0` | composite status (CSR) |
| `$E7C1` | peripheral control (CRC) |
| `$E7C2` | data direction (DDRC) |
| `$E7C3` | peripheral data (**PRC**) |
| `$E7C4-$E7C7` | timer status / control / high / low |

So `$E7C3` is the 6846 data register, wired as the video PRC on the TO family,
and **bit 0 selects the plane** (1 = shape, 0 = colour) — exactly what the
harness assumed from the start.

There is **no hardware scroll register** on this machine. The world therefore
scrolls in software, and the raw VRAM contents are already the final picture;
the harness needs no offset when compositing.

What `<$18>` (values `$74, $64 … $04`) does through `ORA <$18>` on the PRC is
still unexplained: those writes touch PRC bits 4-6, which MAME models as the
border colour. It may be a bit-level write offset used to place sprites at
sub-byte positions. It does not affect the recovered screens.

## Open questions
