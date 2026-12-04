# 11 — From `pulsar.bin` to a game with no original data

The port must be distributable without any Loriciels data in the package:
the terrain, the sprites, the title and the menu all have to be decoded from
the **user's own `pulsar.bin`** at start-up.  When that file is absent, the
game must still start and be playable, with generated levels and artwork that
belongs to the port.

This note records what is already decodable, where each thing lives in the
binary, and the order in which to build the loader.  Since 2026-12-03 the
game decodes its nine levels, their object lists and the sprites from
`pulsar.bin` at start-up (steps 1-3 below, all proven against the machine).
The title, the menu and the HUD icons still ship as data (step 4).

## 1. What is original data today

| File | Size | Origin | Must go? |
|---|---|---|---|
| `work/game.dat` | 10 533 B | **fixture only**: terrain and objects are decoded at run time | yes (packages) |
| ~~`src/assets/title.cpp`, `menu.cpp`~~ | — | **removed**: port-original screens (`src/game/screens.cpp`) | done |
| ~~`src/assets/sprites.cpp`~~ | — | **removed**: the shapes are decoded at run time (`src/data/sprites.cpp`) | done |
| ~~`src/assets/hud.cpp`~~ | — | **removed**: port-original icons (`src/game/screens.cpp`) | done |
| `src/assets/font.cpp` | 13 KB | `font8x8_basic`, public domain | no |

The font is now the only embedded visual asset.  Everything else is either
decoded at run time from `pulsar.bin` (levels, objects, sprites) or drawn by
the port (title, menu, HUD).

`NOTICE` currently says the artwork is included for preservation; once the
assets above are gone it must say that the port contains no original data and
reads the user's binary, and that the original cassette images are not
distributed.

## 2. The binary the user supplies

The `.k7` cassette images are containers; the game itself is a 10 990-byte
payload loaded at `$A000`, preceded by a 5-byte block header:

```
00        kind (binary)
xx xx     payload length, big-endian (10 990)
xx xx     load address, big-endian ($A000)
...       payload
```

`tools/analyze.py` strips that header.  `tools/k7.py` reads
`pulsar-eliminator-yeti_to7.k7` and writes `PULSAR.bin` (11 000 bytes: the
5-byte header + 10 990 payload + 5 trailing bytes that are not part of the
program).  The loader must:

1. accept a raw `.bin` (with or without the header) and a `.k7`;
2. find the payload and its load address (do not assume `$A000`, but reject
   anything whose payload would leave the 64 KB image);
3. detect the machine variant from the first payload byte pair:
   `86 8C` = TO7, `86 CC` = TO7/70.  Only the TO7/70 image has been studied;
   the terrain routines and tables are at the same addresses in both, but the
   video initialisation differs and must not be guessed.

The image used for all the work so far is the TO7/70 one; its payload starts
`86 CC 1F 8B 8E 00 00 9F`.

## 3. What the binary contains, and how far decoding got

| Data | Address | Format | Status |
|---|---|---|---|
| level descriptors | `$BBEF`, 9 × 14 B | stream1, objects, stream2, ptr4, vram1, vram2, timing, colour | **decoded and used** |
| level end table | `$BC6D`, 9 × 3 B | end address of the stream, colour | **decoded and used** |
| terrain streams | `$AF7B`…`$B764` | 2-byte `(run, code)` commands | **fully decoded, frame-exact** |
| mirrored banks 6-9 | built at `$A4A6` into `$CD9B`, `$D601` | same format | **decoded** |
| object tables | one block `$B7D5`–`$BBED`, 262 records; per-level pointers at `$BBEF+2`; 6-9 built by `$A4D8` into `$D233` | 4-byte `(type, variant, column)`, `$FF` ends | **decoded and used** (step 2) |
| object spawning | `$BEFA` in `$BE2D` | queue at `$CD94`, 7-byte records | consumption rule **reproduced**; queue/animation **not ported** |
| sprite pointer table | `$A7BA`, 9 entries | each → a 6-byte record whose last word lists sprites for the level, 0-terminated | documented in `09-sprites.md` |
| sprites | `$A838`… | blocks: `$80|colour`, `width`, `height`, bitmap, `$00` | **decoded and used** (step 3) |
| object → sprite dispatch | `$BE27`, `$C3AD`, `$C3FA`, `$C436` | code | **not decoded** |
| title / menu | code at `$A5B8-$A7B9`, sprite routine `$A255` | drawn by code, not stored as a screen | **not decoded** |
| HUD | shapes at `$ABFA`, text via the ROM charset | sprite + charset | partially known |

The terrain and the object lists are proven against the machine (byte for
byte, record for record).  The rest is a normal reverse-engineering job, and
the same method applies: run
the machine in `tools/trace.py`, log what it reads and writes, then translate
the routine and check the output against the machine.

## 4. Target architecture

```
pulsar.bin (user)                      port (GPL, no original bytes)
      |                                       |
      |  loader: container, variant           |
      +--> MachineImage ----------------------+
              |  build_mirrored_banks ($A4A6)
              |  decode_level($BBEF + $BE2D/$BF4A) --> ground/ceiling
              |  read objects($B7D5…, $A4D8)      --> object records
              |  read sprites($A7BA, $A255 blocks) --> shapes
              +--> GameData (colour, width, terrain, objects)
                        |
                        +--> game (rasterise, scroll, rules)

absent or unreadable:
      +--> generated levels (port-original) + port-original sprites
```

The C++ pieces all exist and are wired (step 1 is done):

```cpp
pulsar::data::MachineImage image;
image.load(payload, load_address);
pulsar::data::build_mirrored_banks(image);
pulsar::data::TerrainEdges edges;
pulsar::data::decode_level(image, level, edges);   // level 0..8
```

`pulsar::data::load_from_machine` (in `src/data/game_data.cpp`) is the bridge
into `GameData`: it reads the file (a container or a raw payload), checks the
machine variant, decodes the nine levels, applies the gameplay transforms
below, calls `rasterise_level` and fills `LevelData::colour/width/ground/
ceiling/terrain/close_end`.  `--binary <file>` forces that path and `--pack
<game.dat>` keeps the v5 pack for regression; without either option the game
looks for `pulsar.bin` next to the executable, in the working directory and
in `~/.local/share/pulsar2/`.  Objects and `start_column` come from the
binary too: the block at `$B7D5`, the mirrored tables at `$A4D8`, and the
spawner's rule (`$BEFA`: `<$20>` starts at the descriptor's `ptr4`, one step
per painted column, a record is taken while `column <= ptr4 + frames`).

## 5. Order of work, with acceptance tests

### Step 1 — wire the terrain into the game — **done, 2026-12-03**

* `pulsar::data::load_from_machine(const std::string& path, GameData&,
  MachineImageInfo*, std::string& error)` lives in `src/data/game_data.cpp`.
* It fills the nine `LevelData` from the descriptors and the painter and calls
  `rasterise_level` (the pack's `rasterise`, now public in `game_data.h`).
* The v5 pack path stays as a development fallback (`--pack game.dat`).
* **Accept, met**: `./build/pulsar2 --binary work/extract/PULSAR.bin --strips
  <dir>` matches the machine's painter on all nine levels (the v5 pack
  fixture still carries the historical level-1 trim, so level 1 is compared
  with the binary and the stream, levels 2-9 with the pack).  `--state 3000`
  / `--autopilot 1 2000` run, and `tools/check_stream_port.py` ends with
  `tout concorde`.

The loader also accepts a raw payload (no 5-byte header) and a `.k7` cassette
image (it walks the tape blocks, picks the Pulsar program and strips its
5-byte header), and warns when the payload is the TO7 build (`86 8C`,
unvalidated) instead of the TO7/70 (`86 CC`).

The pack transforms it reproduces (gameplay decisions of the port, not facts
of the binary):

| Transform | Why it exists |
|---|---|
| level 5 cut at the flower, `close_end` | the scroll stops on the flower and the shot ends the level |
| levels 6-9 = mirror of 4-1 | `$A4A6` builds them; the game's own tables do too |
| level L starts with the last 320 px of L-1 | the level swap happens on that duplicate screen |
| seam between levels forced identical | avoids a one-screen jump at the swap |

The level-1 trim was a port decision, not a fact of the binary: the original
level 1 opens on a flat stretch.  The player's binary path keeps it; only the
old v5 pack fixture (`work/game.dat`) still has the trimmed profile.

### Step 2 — objects — **done, 2026-12-03**

* The object data is **one contiguous block**: `$B7D5`–`$BBED`, 262 records of
  4 bytes, ended by a `$FF` type byte.  The per-level pointers in the
  descriptors (`$BBEF+2`) are *indices* into that block (0, 60, 125, 169,
  243), not five separate lists.
* `$A4D8` builds the mirrored tables for levels 6-9 at `$D233`: it walks the
  block backwards from `$BB99` (241 records, so it stops before level 5's
  list) and writes `column' = $0590 - column`, `+1` for the rocket types 2
  and 4, terminated by `$FF 00`.  The mirrored pointers (0, 351, 686, 1049)
  partition those columns per level.
* The **spawner's own rule** cuts a level's list, and it is not the next
  pointer: `$BD2F` loads `<$20>` with the descriptor's `ptr4`, `$BEFA`
  increments it once per painted column, and a record is taken while
  `column <= ptr4 + frames`, until a bit-7 type byte.  That is why level 2
  legitimately takes one record that sits in level 3's pointer slice.
* `load_from_machine` now fills `objects` and `start_column = ptr4`
  (`start_column = ptr4`; the level-1 flat opening is kept).  Nothing is read from the
  pack any more when a binary is used; `--pack` stays as a regression
  fixture.
* **Accept, met**: `tools/check_object_tables.py` runs the real spawner
  (`rom_terrain`'s harness, plus `$A4D8`) and compares every record with
  `pulsar2 --dump-objects`: 60, 66, 44, 74, 19, 75, 42, 73 and 56 records,
  identical in order, start columns 0, 336, 681, 1031, 1386, 0, 351, 686,
  1049.  Terrain-only strips are unchanged on all nine levels; strips with
  objects change exactly where the v5 pack was wrong (levels 2, 6-9).

The pack's columns were historical: level 1 was shifted by the old 320-pixel
trim, levels 3-5 by `ptr4` (correct), but **level 2 by `ptr4 + 20` columns**
and levels 6-9 mirrored within the strip width (`width - column`) instead of
by `$0590`.  The binary loader now follows the machine and keeps the original
level-1 opening; the v5 pack fixture in `work/game.dat` still carries the old
trim and is development-only.

What is still not ported: the spawn queue at `$CD94` and its animation
(`$C3AD`, `$C48A`), i.e. objects are static placements decided at load time,
as the port's engine has always done.

### Step 3 — sprites — **done, 2026-12-03**

* `src/data/sprites.cpp` decodes all 31 named shapes at run time from the
  addresses the code loads into X (`$A838`…`$AEF6`), with the sprite routine's
  format (`$A255`): `$80|colour` sets the pen, then `width`, `height`,
  `width*height` bytes (bit 7 leftmost), `$00` ends.  The pen is
  `$80 | (form << 3) | background`, and a block is **opaque**: a set bit is
  the form colour, a clear bit the background colour.  Palette 0 is left
  transparent, as the char art the port used before was.
* They live in `GameData::sprites` (`SpriteSet`); `gfx::draw_sprite` blits
  them.  `src/assets/sprites.cpp` is deleted (`git rm`) and no longer in the
  build.
* **Accept, met**: `tools/check_sprites.py` decodes the same addresses with
  the independent tool `tools/sprites.py` and compares every pixel of every
  shape: `tout concorde`.  The nine `--strips` PPMs from the binary are
  byte-identical to the build that shipped the baked shapes.
* `$A7BA`'s per-level shape sets are **not** used: the port's object model
  draws one fixed shape per type, as it always has.  Porting the per-level
  sets belongs with the object animation (step 2's remaining queue work).
* Without a binary (pack or generated levels) `make_placeholder_sprites`
  draws the port's own sprites: a yellow ship, a magenta oil drum, a green
  dish on a yellow base for the radar, a blue derrick, the cyan "flower" for
  level 5, red/yellow explosions, at the machine's own sizes and with its
  palette.  The drawings are the port's; nothing is decoded.

### Step 4 — title and menu — **original layout, port-original banner

The screens are **drawn by code**, not stored as blobs.  The code at
`$A5B8-$A7B9` composes them from a 2x13-byte tile map, ASCII strings and
sprite draws through `$A255`.  The port keeps everything that can be taken
from the user's file and redraws only what it must:

| What | Source | Port |
|---|---|---|
| layout, colours | measured from the captures (see table) | kept |
| words | the binary: `$ACA4` author, `$ACBB` copyright, `$AD6A` score label, `$AD44` level label, `$AD4C`/`$AD53` easy/hard, `$AD00`/`$ACE0`/`$AD28` instructions, `$ACD8`/`$ACDC`/`$AD40` markers | read at load into `GameData::text` |
| gauge line, end ticks, cursor | sprites `$AAE6`, `$AB03`, `$AB0C` | decoded at load (31 shapes) |
| text glyphs | TO7 ROM charset `$E74D` | **free 8x8 font** (the ROM is not in `pulsar.bin`) |
| 320x48 logo | tile map `$AF03`, tiles `$AEC2` | **port-original ANSI-style banner** (owner's call: the design is a generic block title) |

Geometry, in pixels (the machine's coordinate word is `row << 8 | x/4`):

| Element | x | y | Colour |
|---|---|---|---|
| banner | 12 (59 cells x 5 px) | 22 | green body, blue double lines, 4-step blue extrusion; drawn on **both** screens |
| author | 72 | 93 | green |
| copyright | 48 | 105 | yellow |
| best-score label / digits | 72 / 200 | 120 | cyan / white |
| level label | 0 | 140 | white |
| gauge line (`$AAE6`, 192x1) | 88 | 144 | green |
| end ticks (`$AB03`) | 88, 272 | 145 | blue |
| difficulty cursor (`$AB0C`) | 96..272 | 138 | red |
| easy / hard | 72 / 248 | 152 | white |
| instruction lines | 8 / 32 / 48 | 165 / 180 / 192 | red |
| markers `<1>` `<2>` `<E>` | inside the lines | — | magenta, blinking |

* `src/game/screens.cpp` draws both screens; the menu repeats the title's
  banner and words and adds the options, as the machine composes them.
  Without a binary (`GameData::text` empty) the same layout is used with
  `port_text()`'s own words, and the title adds "NIVEAUX GENERES" (or
  "DONNEES DE DEMO" for the pack) and "placez pulsar.bin".
* `src/assets/{title,menu,hud}.cpp` are deleted; `src/assets/font.cpp` is the
  only embedded artwork.
* **Accept, met**: `--screens <dir>` renders `title.ppm`, `menu.ppm`, …;
  the menu bands match the reference capture (author 72..246, score 72..238,
  gauge 0..279 with 185 green / 30 red / 8 blue, instructions 8/32/48, …)
  plus the logo band 22..71, with differences confined to glyph shapes.
  `--attract-shot <out.ppm>` checks the demo -> key -> screen path: the
  banner is on both the title and the menu.  `--menu-test` passes and the
  nine strips are unchanged.

### Step 5 — the no-binary fallback — **done, 2026-12-03**

With neither `pulsar.bin` nor the development pack, the port generates
playable levels (`src/data/generated_levels.cpp`) instead of refusing:

* a seeded xorshift builds a **varied landscape**, not one permanent tunnel.
  The ground silhouette rotates: a **city skyline** on levels 1 and 8 (flat
  tops, vertical sides, steps under 44 px, each building 6+ px different from
  the previous), **irregular mountains** on 2, 4, 6 and 9 (random summits
  55-190, slope <= 1, plateaus 10-50 px) and **rectangular terraces** on 3, 5
  and 7 (platforms 40-150 px, steps 10-34 px).  **Only levels 1 and 9 are
  open sky; levels 2-8 are under a roof from end to end**, with cave widths
  from wide (140-96 px) to medium (100-72) and narrow (64-48, shrinking with
  the group).  The cave gap also breathes +/-14 px every 160 px;
* level 1 of each group opens on **one screen (320 px, about 7 s) of flat
  ground and open sky** (rows 140-160).  The ship is spawned low, just above
  the ground, so a roof can appear without dropping on it;
* levels 1 and 9 are fully open (level 1 city, level 9 mountain finale and
  starfield); the ground stays between rows 55 and 190.  The ship climbs
  1.4 px/tick against 0.96 px/tick of scroll, so a one-pixel slope is always
  followable, and a building or terrace wall is visible on the right of the
  screen before it arrives.  A ship left alone dies on the relief, a
  building or in a cave;
* levels 2-8 have **three to five tight gates** (three at the first group,
  one more every two groups): a wall to climb on city/terrace ground, a roof
  that drops on mountains, or the two together — the “mountains almost
  joining” passage.  The gate gap is 48-50 px; level 2's first gate is at 15
  % of the level, like the original's first ceiling squeeze.  The roof moves
  at most one pixel per pixel and `row - 48` is a hard floor, so the corridor
  never closes below the ship; the player has to slow down, climb/dive, and
  sometimes back up;
* **pits in series**: deep flat-bottomed holes in the ground (city/terrace
  levels and level 1) and flat-topped recesses in the roof (levels 2-8),
  three to five in a row, each holding a launcher.  The rocket is hidden in
  the hole until it climbs or dives out; the player flies over the pit or
  shoots into it;
* level 5 keeps one narrow screen before its flower chamber, so the boss
  detector picks the chamber's wide run and not a wide cave before it;
* objects are dense enough that no screen is empty: 100-160 px apart at first
  (70-100 later), a launcher at least every 160 px plus a third of the random
  slots, and static scenery between them.  Every level also has **two or
  three clusters** of four to six objects (70 % launchers) at about 1/4, 1/2
  and 3/4 of its length: several rockets rise at once and must be shot or
  dodged.  Objects start after the copied opening (or after level 1's
  one-screen intro): that screen repeats the previous level, so a new enemy
  there would pop into terrain the player has already passed.  The first
  objects are discovered by the scroll.  The pits add their own launchers in
  series.  At the default difficulty the generated mode adds sixteen bonus
  launchers;
* level 5 ends on a wide chamber (172/92, 520 px, gap 80) with `close_end`
  and a type-5 object: the game parks its flower there and the shot ends the
  level.  The entry ramp is long enough that neither edge moves more than one
  pixel per pixel (no wall);
* level L>1 opens with the last 320 px of level L-1 (level 6 excepted), the
  same duplicated screen the loader uses for the binary's levels.  The relief
  starts after that screen at the previous level's last row and previous
  ceiling gap, so the seam has no cliff: a level end and the next level's
  first screen render the same terrain (checked for every continuous pair).
  Level 9 is the exception: it has no copied opening (it must be fully open
  for the starfield) and starts fresh, so the 8->9 pair is not a seam;
* the loader also accepts a **`.k7` cassette image** directly: it walks the
  tape blocks (0x3C sync, namefile/data/EOF, checksum), picks the PULSAR.BIN
  program and decodes it exactly as a `.bin`.  A tape with several games is
  searched by name, then by a payload that starts with 86 CC/86 8C.  Only the
  **TO7/TO7-70** image is usable: an **MO5** cassette is a different program
  and a different dump dialect, recognised and reported as incompatible (see
  `01-k7-format.md`), never silently ignored;
* a run is **not limited to nine levels**: when the last level of the current
  group is reached, `append_generated_group` adds nine more with the next
  group's difficulty (narrower corridor, closer objects, ceiling launchers
  after the second group).  The HUD shows one yellow star per complete group
  of nine, at the right of the top row;
* each generated series has a **share code**: seven base32 characters (no
  I/O/0/1), shown at the top of the menu and in the **H** help.
  The same code reproduces exactly the same levels and groups.  **C** in game
  opens a prompt where the code is typed with the OS keyboard (so it works on
  Android and Sailfish too; touch devices also get a **C** button in the black
  band); **N** in the H help generates a new series (and therefore a new
  code); the command line accepts `--code CODE` (and `--seed N`), and both run
  the generated levels when no binary is present or after the G switch;
* the generated mode keeps its own high-score table
  (`hiscores-generated.txt`); the original game's `hiscores.txt` is never
  touched, and vice versa;
* objects every 150-330 px (storage tanks, radars, derricks, pumpjacks, a
  missile), with the port's own drawn sprites; the screens use the port's own
  layout and say "NIVEAUX GENERES / placez pulsar.bin".

`--generated` forces it and `--seed N` reproduces a set; a release build with
no data generates them at start-up (verified: the message and a window under
the dummy driver).  Acceptance met: the autopilot runs through levels 1->11
(two group boundaries, with the level-5 flower), a run with no input loses its
lives on the relief, level 5's flower closes the level, and the binary still
contains no Loriciels bytes (`tools/check_no_assets.py`).  The regression
script `tools/check_generated_levels.py` checks seeds 1-3 for relief, the
level seams, the idle death and the appended group, and prints `tout
concorde`.

### Step 6 — packaging

* Release packages carry the executable, the GPL font and the licence files;
  no `game.dat`, no PNG, no `pulsar.bin`.
* The README explains how to obtain `pulsar.bin` from the user's own cassette
  and where to put it (`./pulsar.bin`, `~/.local/share/pulsar2/pulsar.bin`,
  next to the executable).
* `NOTICE` is rewritten accordingly.

## 6. Pack v6, and why it is optional

A v6 pack could store the **streams** (2 KB) plus descriptors and objects
instead of the decoded profiles (10.5 KB), and let the engine run the painter
at load.  It would be a useful A/B fixture while the runtime loader is built,
but it is **not** a distribution format: the streams are still original data.

Recommendation: keep `game.dat` v5 in `work/` for regression tests, build
the runtime loader from `pulsar.bin`, and drop the pack from packages as soon
as Step 1 passes.  If a cache is wanted, write the decoded `GameData` next to
the user's `pulsar.bin`; it is derived from their own file.

## 7. Traps already paid for

* The container header is **five bytes**; loading the file raw shifts every
  address and the painter writes outside the screen (silent empty terrain).
* `$BC6D`'s entry for level 5 points into the mirrored bank: the level ends
  at `$B461`, on the flower.
* Level 2 has one stream and still a ceiling: the painter switches to
  `$B462`/`$42A8` when the first stream reaches `$B08B`.
* The title and menu text is drawn with the **BIOS character generator**
  (`$E74D`, ROM), not with data in `pulsar.bin`: an exact screen copy cannot
  be produced from the user's file, which is why the port draws its own.
* The sprite sprite routine's pen command has bit 7 set (`$80|colour`); a plain
  colour byte is a width.  The pen is `(form << 3) | background` and a block
  paints **both**: clear bits take the background colour.  Dropping them made
  the oil drum's blue body vanish.
* Palette 0 is not drawn by the port (the char art wrote it as '.'), so the
  runtime decoder keeps the same convention; a shape's black parts show the
  terrain behind, exactly as before the port had run-time shapes.
* The shape addresses overlap by construction (`radar_2` at `$A896`,
  `radar_3` at `$A898`): each stream ends with `$00`, so decoding from either
  address is valid and gives a different frame, not a corrupt one.
* `$A7BA` is a table of pointers to records, not a table of shapes: the last
  word of each record is the level's shape list.
* The descriptors of levels 6-9 point outside the payload **for the streams
  and for the objects** (`$CD9B`, `$D601`, `$D233`): those are the banks
  `$A4A6`/`$A4D8` build at run time.  An image check that demands every
  address be inside the file rejects a valid image.
* The pack's `bridge()` used **Python's `round()`**, which halves to even.  A
  C++ `std::round` (halves away from zero) changes a bridged row by one on
  the exact half cases and breaks the byte-for-byte match with the pack; the
  loader uses an integer half-to-even helper.
* The per-level object pointers are **not** the ends of the lists: the
  machine cuts by column (`ptr4 + frames`), so level 2 takes one record that
  lives in level 3's pointer slice, and the mirrored tables' pointers
  partition the reversed block by column rather than by source slices.
* `$A4D8` mirrors only `$B7D5`–`$BB99` (241 records), not the whole block:
  level 5's records are not mirrored and never need to be.
* The headless and capture modes are found **by name**, not at `argv[1]`:
  `--binary` and `--pack` may come first (`--binary pulsar.bin --strips dir`),
  and the old positional dispatch dropped into the game window.
