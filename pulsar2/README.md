# Pulsar II — native port

Native, portable rewrite of **Pulsar II** (Loriciels, 1984, Pascal Pellier),
originally released for the Thomson TO7/TO7-70 (Motorola 6809E).
**Eliminator**, **Yeti** and **Coliseum** are planned on the same engine.

There is **no emulation** here: no 6809 core, no BIOS, no ROM.  The original
binary was used as a source of truth; the routines that shape the game (the
terrain painter, the level banks) were translated instruction by instruction
and are checked byte for byte against the machine.  Everything else is
ordinary C++.

## Build and run

```
make -j8              # development build, every test option
./build/pulsar2

make release -j8      # what goes into a package: no debug/cheat/capture option
./build-release/pulsar2
```

Releases and screenshots: <https://github.com/zx97/thomson/releases>.

Requires CMake ≥ 3.20 and SDL3.  The nine levels and their object lists are
decoded at start-up from the player's own `pulsar.bin` (next to the
executable, `./pulsar.bin` or `~/.local/share/pulsar2/pulsar.bin`).  The file
must be the **TO7/TO7-70** program: an MO5 image is a different machine's
binary and is rejected, with the reason on stderr.  The old
`work/game.dat` (10.5 KB, version 5) is only a regression
fixture now, read with `--pack` or when no binary is found.  Start from the
repository root or put the file next to the executable.

## What is faithful

| Element | Origin |
|---|---|
| level terrain | the machine's own painter, `$BE2D`/`$BF4A`, translated and **byte-identical** on all nine levels (3 368 calls, zero differing byte) |
| level colours | the descriptor byte at `$BBEF`: 1 magenta, 2 white, 3 green, 4 cyan, 5 white, 6 cyan, 7 green, 8 white, 9 magenta |
| number of edges | one on levels 1-2 and 9, two (a corridor) on 3-8 — from the descriptor |
| level length | what the machine's stream gives: 3008, 3080, 3120, 3160, 1896, 3128, 3000, 3224 and 3328 pixels |
| title, menu and HUD | drawn by the port (`src/game/screens.cpp`); the original screens came from code plus the TO7 ROM font, which cannot be shipped |
| ship, launcher, rocket, enemies | decoded at run time from the binary's sprite blocks (`$A255`), see `docs/09-sprites.md` |
| HUD text and layout | `Joueur 1:` / `Etape :`, as on the machine |
| rules | Scramble-style: forward shot, bombs on the ground pads, rockets taking off, nine levels then a starfield finale |
| level end | when the level's terrain is exhausted (level 5 ends on the flower) |

The terrain is not a model and not a capture: `src/data/terrain_stream.cpp`
is the machine's routine, with its zero page, its two video planes and its
flags.  `tools/check_stream_port.py` runs the C++ translation and the real
6809 code side by side and compares every byte of every frame.  The translation
is documented in `docs/10-terrain-painter-port.md`, with the six bugs that
stood in the way.

The game currently loads its level profiles from the v5 pack, which was built
from the machine's profiles; wiring the C++ decoder straight into the game is
the next step, and the door to a package with no original data (`docs/11`).

## Controls

| Action | Keyboard | Gamepad |
|---|---|---|
| move (4 directions) | arrows or WASD | left stick |
| fire: held = forward shot, each press = one bomb | space or Z | A / south |
| bomb (same fire input) | X or left Ctrl | X / west |
| pause | P | Start |
| sound on/off (default off) | M | — |
| fullscreen | F11 | — |
| confirm / start | Enter | Start |

The keyboard is read by **keycode**, so AZERTY works (the physical key that
produces `M` mutes, whatever its position).  The ship moves on both axes,
fires straight ahead and drops bombs.  Nine levels, three lives, two players
alternating, high scores with 3+ character names.

## What comes from the original game

| Asset | Origin |
|---|---|
| Palette | TO7/70, 3-bit RGB with the documented gamma |
| Title screen | recovered from the game's video RAM, verified by OCR |
| Title and menu screens | drawn by the port, original layout, free 8x8 font |
| Sprites | decoded from the binary (`$A838`…, `docs/09`) |
| Rules | movement, shot, bomb, scrolling corridor, rockets, nine levels |

The port ships **no** original data: at start-up it reads the user's own
`pulsar.bin` or `.k7` cassette image and decodes the levels, the objects and
the sprites from it; the title, the menu and the HUD are drawn by the port.
Without it, the port plays **generated levels** (open city levels 1 and 9; roofed levels 2-8 with tight gates,
pits full of launchers, a missile barrage before the level-5 flower, cities,
mountains and terraces), nine at a time and endless: a new,
harder group of nine is appended when the last one is passed, with a star in
the HUD for each group completed and a separate high-score table.  Each
series has a seven-character **share code** (shown at the top of the menu
and in the H help): press **C** in game (or tap the **C** button on
a touch screen) to type a friend's code, and **N** in the H help to generate a
new series; `--code CODE` does the same from the command line.  A package
is playable out of the box.  A development build run from the repository finds
`work/extract/PULSAR.bin` and only uses `work/game.dat` as a fixture.  The plan, the addresses and
the acceptance tests are in `docs/11-rom-loader-and-pack-v6.md`.  The font is
`font8x8_basic` (public domain).  See `NOTICE`.

Known gaps: the object-to-sprite dispatch (`$BE27`, `$C3AD`, `$C3FA`,
`$C436`), the spawn animation, and the buzzer music.  The runtime
`pulsar.bin` loader covers the terrain, the objects and the sprites.

## Layout

```
docs/          reverse-engineering notes (English); start with 10 and 11
tools/         offline analysis tools (Python, never shipped)
assets/        reference material and the data pack (never shipped)
src/
  assets/      the free 8x8 font (the only embedded artwork)
  data/        pack reader, terrain painter, object tables, sprites, loader
  gfx/         indexed framebuffer, palette, drawing helpers
  game/        game logic and the port-original title/menu/HUD
  platform/    SDL3 backends: renderer, buzzer
```

The game logic only sees an `Input` and a 320×200 indexed `Frame`, so a future
GPU/3D renderer can consume the same state instead of the frame.

## Analysis tooling (not shipped)

`tools/` decodes the cassettes, disassembles the binaries and runs them in a
Python harness to recover screens and behaviour:

```
python3 tools/k7.py list pulsar-eliminator-yeti_to7.k7
python3 tools/trace.py work/extract/PULSAR.bin --steps 125000 --scale 1 --dump out/
python3 tools/check_stream_port.py          # C++ painter vs machine, 9 levels
python3 tools/check_object_tables.py        # C++ objects vs the real spawner
python3 tools/check_sprites.py              # C++ sprites vs the analysis decoder
python3 tools/check_generated_levels.py    # relief, seams, endless generated mode
./build/pulsar2 --binary work/extract/PULSAR.bin --strips /dev/shm/strips
                                            # the game's own strips from the binary
python3 tools/terrain_port.py --level 1 --compare 376
python3 tools/rom_terrain.py all            # regenerate the reference profiles
python3 tools/pack_from_rom.py              # rebuild game.dat (v5)
```

The `.k7` cassette images are **not** part of the port and are never
published: this repository carries the code, the tools and the icons, nothing
that comes from the game itself.
