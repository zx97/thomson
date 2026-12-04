# 02 — Target machine: TO7/70 with extended RAM

The games write `$4000-$5FFF` for the screen, keep their code at `$A000+`, a
direct page at `$CC00` and the stack just below it. That is **not** a base 8 KB
TO7: the target is a TO7/70-class machine with the full RAM extension.

## Memory map

| Range | Size | Use |
|---|---|---|
| `$0000-$3FFF` | 16 KB | MEMO7 cartridge (BASIC). Unused by the games. |
| `$4000-$5FFF` | 8 KB window | Video RAM: 8 KB shape + 8 KB colour, one plane mapped at a time |
| `$6000-$7FFF` | 8 KB | base RAM |
| `$8000-$DFFF` | 24 KB | RAM extension |
| `$E7C0-$E7C7` | | MC6846: timer, 8-bit port, 2 KB internal ROM window, buzzer on CP2 |
| `$E7C8-$E7CB` | | PIA 0: system (keyboard matrix, cassette, sound) |
| `$E7CC-$E7CF` | | PIA 1: game port (two 8-direction pads) |
| `$E800-$EFFF` | 2 KB | MC6846 ROM (BIOS entry table at `$E803`) |
| `$F000-$FFFF` | 4 KB | monitor ROM |

The `$E7C3` register is the **PRC** (screen pointer / plane selector). The games
repeatedly do `LDA $E7C3 / ANDA #$C7 / ORA #$xx / STA $E7C3`, i.e. they only
ever touch the low bits; those bits select the plane and the byte offset used
for the `$4000-$5FFF` window.

## Screen format

320 × 200 pixels, 8 fixed colours, 40 bytes per line, 25 rows of 8 × 8 blocks.
Each 8-pixel run is coded twice:

- **shape** plane: one byte, bit 7 = leftmost pixel, 1 = second palette entry;
- **colour** plane: one byte holding two 3-bit indices.

The `$4000-$5FFF` window shows one plane at a time; bit 0 of the PRC (`$E7C3`)
selects which:

| PRC bit 0 | Plane mapped at `$4000-$5FFF` |
|---|---|
| 1 | shape |
| 0 | colour |

Verified on the running program: the plane selected with bit 0 set contains the
"PULSAR II" lettering as 1-bit rows, the other one is fully populated with
colour bytes.

Within a colour byte, **bits 5-3 are the colour of the pixels whose shape bit
is 1**, and **bits 2-0 the colour of the pixels whose shape bit is 0**.  Bits 7
and 6 are not part of the two indices (bit 6 is always set in the artwork, bit 7
looks like a flag).

Verified against a reference screenshot of the title: colour byte `$D0` gives
green (2) on black, `$E0` gives blue (4) on black — reading the fields at bits
6-4 instead, as I did at first, produced magenta and cyan.

## Palette

Fixed 3-bit RGB (values from MAME's TO7/70 palette, gamma 2.8):

| # | Name | RGB (4-bit) |
|---|---|---|
| 0 | black | `000` |
| 1 | red | `F00` |
| 2 | green | `0F0` |
| 3 | yellow | `FF0` |
| 4 | blue | `00F` |
| 5 | purple | `F0F` |
| 6 | cyan | `0FF` |
| 7 | white | `FFF` |

Screen output = `255 * (v/15)^(1/2.8)` per channel.

## I/O used by the three games

| Address | Access | Meaning |
|---|---|---|
| `$E7C0` | read | MC6846 composite status (CSR) |
| `$E7C1` | read/write | MC6846 peripheral control (CRC); bit 3 toggled for sound, bit 0 wired to the video plane |
| `$E7C2` | read/write | MC6846 data direction (DDRC) |
| `$E7C3` | read/write | MC6846 data register, used as the **PRC** (video plane / border) |
| `$E7CC` | read/write | PIA 1 port A — joystick, and the "is a game extension present" probe |
| `$E7CD` | read | PIA 1 port B — joystick buttons |

The probe is the same in all three games:

```
        LDD  #$A55A
        STD  $E7CC
        CMPD $E7CC      ; read back
        BNE  no_game_port
```

## ROM entry points actually used

Only three, all in the MC6846 ROM jump table:

| Entry | Called with | Observed use |
|---|---|---|
| `$E803` | `B = $14` | one call at startup, right after `LDS` |
| `$E806` | — | returns a code in `B`, compared with 8, 3, 2 → keyboard |
| `$E809` | — | polled in a loop, returns via the carry flag |

No interrupt vector is installed (`$FFF8-$FFFF` never referenced): the games
poll everything, which makes a rewrite straightforward.
