# 13 — Port rules and UI decisions

These are decisions of the **port**, not facts read from the 1984 binary.
They are recorded so a later session does not undo them by accident, and so
the "no original data" work keeps the same behaviour.

## States

`Title → Menu → Playing ⇄ Paused`, then `GameOver`, `Victory`, `NameEntry`
and `HighScores`; all of them return to the title or the menu.  The high-score
table is reachable from the menu; a demo run never writes it.

## Players, lives, scores

* **Five lives** per player, as the machine's HUD shows five ship icons
  (`lives_of_[2] = 5`).
* One or two players.  The two players share the world; the turn passes on
  every lost life (`switch_player`), each keeps their own score and lives.
* A life is lost on a collision; the ship explodes, the level keeps its
  scroll position (unless the level restarts), a 40-tick banner shows whose
  turn it is, and the ship respawns after 30 ticks with 60 ticks of
  invulnerability.
* Five high-score entries, names of **3 to 8** characters, uppercase, letters,
  digits, space, `-` and `.`; accepted with fire/enter, erased with
  Backspace.  Persisted in `hiscores.txt` (next to the executable or the data
  file).
* Practice mode (`E` in the menu) and `--infinite-lives` are **never**
  recorded (`score_eligible_ = !training_ && !infinite_lives_`).

## Difficulty

* Slider 1..9, default **5**, centred in the menu; arrows change it.
* Below 5: extra warning distance for half of the launchers
  (`trigger = 48 + (5 - d) * 10` px), so the run is easier.
* Above 5: launchers fire closer (`trigger = max(24, 48 - (d - 5) * 10)` px).
* Above 1: `(d - 1) * 2` extra launchers spread between world column 420 and
  the end minus 640 px, so a run is never empty.
* Above 6: the scroll is `5 %` faster per point (`scroll_speed_ *= 1.05`),
  the world itself unchanged.
* The difficulty is not persisted across launches: it starts at 5 every
  time, and the menu's heart slider is drawn from it.

## Flight and scroll

* Ship speed: **1.4 px/tick** on both axes (60 ticks/s, so 84 px/s).
* Scroll: `kPixelsPerTick = 6 * 8 * 0.02 = 0.96 px/tick` (≈ 58 px/s), fixed by
  the recording (level 1: 62 s for 2999 px).
* Play area starts at row **20** (below the HUD, `kTopMargin`); the ship is
  clamped to it and to a safe y on the terrain when it respawns.
* The level ends when the scroll reaches the level's width (terrain
  exhausted).  Level 5 is the exception: the flower holds the scroll.

## Levels, colours, transitions

* Nine levels; colours from the descriptor: 1 magenta, 2 white, 3 green,
  4 cyan, 5 white, 6 cyan, 7 green, 8 white, 9 magenta; the starfield finale
  is the last level's sky.
* The colour switches on the column where the new terrain starts.
* Levels 2-5 and 7-9 are one continuous world: the level swap happens on the
  duplicated screen and the ship keeps its position.  The opening banner is
  suppressed there (`banner_ = 0`).
* Level 5 → 6 is a turn-around: the screen is cleared, the ship returns to
  the left, a 70-tick `ETAPE 6` banner and a 60-tick (one second) hold before
  the world scrolls; the ship blinks while the hold lasts.
* Level 5 ends on the big flower: the scroll stops with it on screen; when it
  is shot, the world freezes, the explosion bursts for **120 ticks (2 s)**,
  then the level is over.  The chamber behind it is closed by the pack's
  `close_end`, so carrying on would fly into its wall.
* A new level opens with a 70-tick `ETAPE n` banner.

## Input

* Keyboard is read by **keycode**, not scancode: AZERTY works (the key that
  prints `M` mutes, wherever it is).  Letter keycodes are uppercase in SDL3.
* One fire key (`space` or `Z`, gamepad A/south); `X`/left Ctrl and gamepad
  X/west are accepted aliases.  Holding it fires the forward shot
  continuously; each new press drops one bomb, with three bombs in flight
  maximum.
* Arrows or WASD to fly; `P` pauses; `M` mutes; `F11` fullscreen; `Esc` asks
  `O = Oui   N = Non` (the prompt exists in the release build too).
* Keys are released when the window loses focus.
* Touch controls live in the black bands on either side (never over the 4:3
  picture); the layout is 4:3-safe.

## Builds

* `make` = development: every option in `--help` plus the hidden
  `--screens`, `--menu-test`, `--stream-vram`.
* `make release` (`-DPULSAR_RELEASE=ON`) = ship build: no debug, cheat or
  capture option; unknown options are rejected.  See `docs/12`.
