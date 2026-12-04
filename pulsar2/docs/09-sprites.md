# 09 — The sprites, decoded from the binary

> **Status (2026-12-02).**  This note is still the reference for the sprite
> format, the inventory and the per-level sets.  The port must eventually
> decode them at runtime from the user's `pulsar.bin` instead of embedding
> them; the loader plan and the remaining object→sprite dispatch are in
> [`11-rom-loader-and-pack-v6.md`](11-rom-loader-and-pack-v6.md).

Nothing here is traced from the video: every shape is read out of
`PULSAR.BIN` and rendered by `tools/sprites.py`.

## The format

The sprite routine at `$A255` consumes a stream of blocks:

```
$80|colour    set the pen (bit 7 marks the command)
width, height a bitmap of `width` bytes by `height` rows
...           width*height bytes, most significant bit leftmost
$00           end of the sprite
```

Each pixel is drawn as: the shape byte OR-ed into the shape plane, then the
pen colour written into the colour plane at the same address (the plane is
selected by bit 0 of `$E7C3`, called "Forme" in the monitor listing).  A
sprite can therefore mix colours block by block — the oil drum is magenta,
with black text and a blue base.

## How the code names each shape

Two independent ways were used, and they agree:

1. **Runtime**: hook every `JSR $A255` and log the return address with the
   pointer in X.  That attributes each shape to the routine that draws it.
2. **Static**: collect every `LDX #imm` in the code that points into the
   shape area.

```
$C1A4  ship        (157 calls in 200 frames)
$BE27  AAD9        the per-frame object list
$C884  ABF2        the fire routine  -> the player's shot
$C3FA  A93A/A91D   rockets
$C436  A9B6/A991   enemies
$C47C  AB28        explosion
$C713  ABDD        the blue/red capsule
```

## Inventory

| Address | Size | Name | Evidence |
|---|---|---|---|
| `$A838` | 16×16 | **oil drum** | magenta body, black "OIL" text, blue base |
| `$A869` `$A896` `$A8C3` `$A8F0` | 16×16 | radar (4 variants) | green dish on a yellow/white base; first four entries of the level 1/2 object table |
| `$A91D` `$A93A` `$A957` `$A974` | 8×16 | rocket (4 variants) | cyan; drawn by `$C3FA`/`$C436` |
| `$A991` `$A9B6` | 16×16 | **derrick** (2) | blue lattice tower on a base |
| `$A9DB` | 24×23 | star | yellow 8-pointed star, level 6 set |
| `$AA25` | 16×16 | starburst | white, level 7 set |
| `$AA4A` `$AA77` | 16×16 | **pumpjack** (2 frames) | cyan beam on green body: the oil well that pumps |
| `$AAA4` | 24×16 | **ship** | drawn by `$C1A4` |
| `$AAD9` | 8×8 | object ship | drawn by the object list at `$BE27` |
| `$AAE6` | 192×1 | line | title/menu |
| `$AB03` `$AB0C` | 8×4, 8×6 | title pieces | `$A65x` |
| `$AB1B` | 8×8 | small object | `$C45A`… |
| `$AB28` | 16×16 | explosion | `$C47C` |
| `$ABDD` | 8×12 | **capsule** | red tip, blue body |
| `$ABF2` | 24×1 | **shot** | white dash, drawn by the fire routine at `$C884` |
| `$ABFA` | 24×8 | frame | `$BD03`, HUD element |
| `$AEC2` `$AECF` `$AEDC` `$AEE9` `$AEF6` | 8×8 | debris | solid/triangular blocks |

## What the level really contains (correction)

An earlier version of this note claimed level 1 held only radars.  That was
wrong, and the recorded playthrough says so plainly: level 1 shows **oil
wells**.  At 4x zoom the ground objects are unambiguous:

* a cyan beam on a green body with splayed legs — a **pumpjack**, and `$AA4A`
  and `$AA77` are its two animation frames (the beam up and down);
* a cyan lattice tower on a blue platform — a **derrick**, `$A991`/`$A9B6`;
* the green dish on its yellow base — a radar, `$A869`/`$A896`/`$A8C3`/`$A8F0`;
* the magenta drum spelling OIL in black — the fuel drum, `$A838`.

## The object tables

Each level descriptor points at a table of **four-byte records**
`(type, variant, column)`, terminated by a record whose type byte has bit 7
set.  The tables are contiguous in the binary and their columns form one
continuous sequence across the game:

| Level | Table | Records | Types | Columns |
|---|---|---|---|---|
| 1 | `$B7D5` | 60 | 0–3 | 60–367 |
| 2 | `$B8C5` | 65 | 0–3 | 379–701 |
| 3 | `$B9C9` | 44 | 0–4 | 716–1048 |
| 4 | `$BA79` | 74 | 0–4, 7 | 1083–1406 |
| 5 | `$BBA1` | 19 | 2, 4–6 | 1477–1578 |

So level 1 alone places 60 objects, roughly one every five columns — an
order of magnitude denser than the interval the port uses today.

## The per-level sprite set

`$A7BA` holds nine pointers, one per level, each to a six-byte record whose
last word points at a **list of sprites for that level**, terminated by
`$0000`:

| Level | Sprites |
|---|---|
| 1, 2 | `$A869 $A896 $A8C3 $A8F0` — the four radars |
| 3 | `$A91D $A93A` — rockets |
| 4 | `$A991 $A9B6` — blue enemies |
| 5 | `$A957 $A974` — rockets |
| 6 | `$A9DB` — star |
| 7 | `$AA25` — starburst |
| 8 | `$AA4A $AA77` — creatures |

So level 1 really does contain **only radars** (plus the oil drum and the
capsule, which come from the object list, not from this table).  Anything
that looks like a pumpjack on level 1 is therefore either the drum or the
capsule, or it belongs to another level.

## Not settled yet

The object table (`$B7D5` for level 1) is a list of four-byte records
`(type, variant, column)`, and types 0–3 are used.  Which sprite a type maps
to lives in the object drawing routine (`$BE27`, `$C3AD`, `$C3FA`, `$C436`);
until that dispatch is decoded, the port places objects by interval, which is
the main remaining infidelity.
