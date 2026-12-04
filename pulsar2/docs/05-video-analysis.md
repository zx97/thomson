# 05 — The recorded playthrough as ground truth

Reference: a TO7 capture of the whole game, 579 s, "musique originale" included.

Extracted with `tools/video_frame.py`, which maps a video frame back to the
native 320×200 screen (the recording is 520×360, i.e. 1.625× the screen) by
sampling each native pixel at its block centre and snapping to the palette.

## Level order, read from the terrain colour

Sampling one frame every 3 s and counting the colours below the HUD gives the
phases below.  They line up with the `edge_colour` field of the descriptor table
at `$BBEF` (see `docs/04-data-map.md`):

| Time | Dominant colour | Expected | Level |
|---|---|---|---|
| 0-9 s | cyan, full screen | — | VGM player card |
| 15-30 s | green + blue | — | title logo (green letters, blue shadow) |
| 33-93 s | **magenta** | 5 = magenta | **level 1** |
| 96-159 s | **white** | 7 = white | **level 2** |
| 162-378 s | **green** | 2 = green | **level 3** (and next ones reusing green) |
| 396-537 s | **cyan** | 6 = cyan | corridor levels (4, 6) |
| 483-486 s | red flash (49 755 px) | — | player hit / death |
| 537-540 s | white then green + blue | — | end of the run, back to the title |

That the first three levels come out magenta, white and green **in that order**
is an independent confirmation of the level table: the colours were read from the
descriptors, not fitted to the video.

## Sprites, recovered from the frames

`tools/video_frame.py` plus a majority vote over 83 frames of the same object
gives the original shapes back at native resolution, in
`work/reference/sprites/`:

| File | Size | What |
|---|---|---|
| `ship.txt` | 24×14 | the player's yellow delta jet, nose to the right |
| `launcher.txt` | 24×14 | the cyan rocket on its pad, the thing that takes off |
| `enemy.txt` | 24×14 | the red creature |

Each file is character art: `1`-`7` are palette indices, `.` is transparent.

## What the frames confirm about the terrain

* levels 3 and up really do have **two edges** (ceiling and floor), levels 1-2
  only one — matching the `vram2 == 0` entries in the table;
* the edges are **thin lines**, drawn in the level's colour;
* the profile is angular: flat runs, near-vertical steps, and rectangular
  pillars hanging from the ceiling or rising from the floor.  A square wave of
  column heights, not a smooth curve.

The remaining unknown is the exact vertical step, which `docs/04-data-map.md`
records as an open question.

## Audio

The soundtrack is the TO7's one-bit buzzer.  `audio.wav` (22 050 Hz mono) is
extracted for analysis; the note table has not been transcribed yet.

## Heritage: Scramble, Super Cobra and Zaxxon

Pulsar II follows **Scramble** (Konami, 1981) and its successor **Super Cobra**
(1981).  Neither was ported to the Thomson machines, so this is the reference
family the port should be measured against:

| Scramble mechanic | In Pulsar II |
|---|---|
| horizontal scroller, ship flies right, world scrolls left | yes, the level strips are ~5 700 columns long |
| corridor with a floor and, in cave sections, a ceiling | yes: one edge on levels 1-2, two from level 3 |
| rockets taking off from pads | the cyan `launcher` sprite on the floor |
| forward shot | yes |
| bombs dropped on ground targets | yes, and this is what the bomb is for |
| sections with different terrain, then a final base | later sections are the corridor levels, then a starfield |

### The bar under the HUD is not a fuel gauge

Scramble's signature mechanic is the fuel gauge, so the segmented bar at the top
looked like one.  Measuring it frame by frame across level 1 (t = 38 s to 90 s)
gives a constant 84 pixels and the same colour counts throughout:

```
t= 38  x 85..168  width  84  [(4, 115), (1, 53), (7, 19)]
t= 62  x 85..168  width  84  [(4, 115), (1, 53), (7, 17)]
t= 90  x 85..168  width  84  [(4, 115), (1, 53), (7, 19)]
```

So it is a static decoration (the level bar), not a depleting gauge: Pulsar II
kept Scramble's structure but not its fuel constraint.

### The last section

At t = 478 s the playfield turns into a **starfield**: white terrain lines, grey
stars scattered, the same yellow ship and cyan rockets, and the bar at the top
rendered in blue/white.  That is the final Scramble-style space section.  The
run ends with a red flash at 483-486 s (the player dies) and the title comes
back at 537 s.

### Zaxxon, the isometric cousin

Some write-ups also place Pulsar II in the **Zaxxon** (Sega) lineage.  The
*mechanics* overlap — a fortified run, gun emplacements on the ground,
rockets, a stronghold to break — but the *projection* is the opposite choice,
and that distinction matters for this port.

The dates first, because they are often remembered the wrong way round:

| Game | Arcade | Reached French micros |
|---|---|---|
| Scramble (Konami) | 1981 | — |
| Super Cobra (Konami) | 1981 | — |
| Zaxxon (Sega) | 26 Dec 1981 (JP, limited), Jan 1982 (wide), Jul 1982 (EU arcade) | ColecoVision EU 1983, C64 Feb 1984, Atari 8-bit UK 1984, Spectrum / MSX / SG-1000 1985 |
| Pulsar II (Loriciels, Pascal Pellier) | — | 1984 |

So Zaxxon the arcade game is **older** than Pulsar II by two years, but the
home versions most French players actually saw landed in 1983–1985, i.e.
around or after Pulsar II.  That is where the feeling of "Zaxxon came later"
comes from: it is true of the ports, not of the arcade cabinet.

| | Zaxxon (Sega, 1982) | Pulsar II (1984) |
|---|---|---|
| projection | isometric, three-quarter view | strict side view, flat plane |
| altitude | tracked explicitly, with a shadow under the ship | none: only up/down inside the screen |
| gauges | fuel and altimeter | none — the bar under the HUD is decoration |
| corridor | drawn in depth, the ship flies into the screen | drawn edge-on, the world scrolls left |
| video | raster, colour, 224×256 | 320×200, one bit per pixel plus an 8-pixel colour cell |

So Zaxxon can inform the **feature list** (emplacements, stronghold, rocket
pads), never the **rendering**: a faithful Pulsar II stays a flat side view.
Drawing it isometrically would be a modernised mode, not a more accurate one.

The isometric reading is nonetheless the natural direction for a later 3D
mode, because Zaxxon already solved what a side view cannot show: the depth
of the corridor and the ship's altitude above it.
