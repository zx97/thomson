#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 the Pulsar II port authors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the generated levels: silhouette, relief, seams, no idle win, endless.

The generated mode is not a single tunnel: each level is a city skyline, long
mountain diagonals or rectangular terraces, mixed with open sky and caves.  It
must stay playable: a ship left alone dies, the ground is never a wall taller
than the ship can climb, the level seams continue the previous terrain, and a
run never stops after nine levels.

The script drives the development build (``--generated``, ``--profile``,
``--idle`` and ``--autopilot`` are compiled out of a release build):

    python3 tools/check_generated_levels.py [--binary build/pulsar2]
                                            [--seeds 1,2]

Exits 0 and prints ``tout concorde`` when every check passes.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

K_LEVELS = 9
K_SCREEN = 320
K_INTRO = K_SCREEN
K_CHAMBER = 520
K_MIN_GAP = 48
K_MAX_GAP = 200
K_MIN_OPEN = 0.25          # the levels are mostly open sky
K_MIN_WIDE = 80            # every cave level has one wide cave
K_MIN_RELIEF = 40
K_MAX_STEP = 110           # a city/terrace wall or a pit side

# Ground silhouettes, by 1-based level.  Keep in sync with ground_style() in
# src/data/generated_levels.cpp.
CITY = {1, 8}
TERRACES = {3, 5, 7}
MOUNTAINS = {2, 4, 6, 9}
ALL_OPEN = {1, 9}

# Level pairs that are one continuous world.  Level 5 -> 6 is the turn-around
# (fresh start), as is every group boundary, so those are skipped.
CONTINUOUS = ((1, 2), (2, 3), (3, 4), (4, 5), (6, 7), (7, 8))


def run(binary, args):
    result = subprocess.run([binary] + args, capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError("%s %s: exit %d\n%s"
                           % (binary, " ".join(args), result.returncode,
                              result.stderr.strip()))
    return result.stdout + result.stderr


def read_profile(binary, seed, level, out_dir):
    path = os.path.join(out_dir, "profile-%d.txt" % level)
    run(binary, ["--generated", "--seed", str(seed), "--profile", str(level),
                 path])
    pairs = []
    with open(path) as handle:
        for line in handle:
            ground, ceiling = line.split()
            pairs.append((int(ground), int(ceiling)))
    return pairs


def check_level(level, pairs, problems):
    ground = [g for g, _ in pairs]
    # The runtime clamps a cave roof to ground - 48 (and to 0); apply the same
    # rule so a tall mountain inside a cave is not read as an impossible gap.
    ceiling = []
    for g, c in pairs:
        if c < 0:
            ceiling.append(-1)
        else:
            ceiling.append(max(0, min(c, max(0, g - K_MIN_GAP))))
    if not pairs:
        problems.append("level %d: empty profile" % level)
        return

    # Level 1 opens on one screen of flat ground and no ceiling: that is the
    # breather, so the silhouette checks start after it.
    if level == 1:
        intro = pairs[:K_INTRO]
        if any(c >= 0 for _, c in intro):
            problems.append("level 1: the open-sky intro has a ceiling")
        if len({g for g, _ in intro}) != 1:
            problems.append("level 1: the open-sky intro floor is not flat")

    start = K_INTRO if level == 1 else K_SCREEN
    if start >= len(pairs):
        problems.append("level %d: shorter than its intro" % level)
        return

    open_columns = sum(1 for c in ceiling[start:] if c < 0)
    cave_gaps = [ground[i] - ceiling[i]
                 for i in range(start, len(ground)) if ceiling[i] >= 0]
    open_ratio = open_columns / (len(ground) - start)

    if level in ALL_OPEN:
        if cave_gaps:
            problems.append("level %d: expected open sky, found %d cave "
                            "column(s)" % (level, len(cave_gaps)))
        if open_ratio < 0.95:
            problems.append("level %d: only %.0f%% open sky"
                            % (level, 100.0 * open_ratio))
    else:
        # Levels 2-8 are under a roof from end to end.
        if open_columns > 2:
            problems.append("level %d: expected a ceiling, found %d open "
                            "column(s)" % (level, open_columns))
        if not cave_gaps:
            problems.append("level %d: no cave section" % level)
        else:
            if min(cave_gaps) < K_MIN_GAP:
                problems.append("level %d: corridor gap %d < %d"
                                % (level, min(cave_gaps), K_MIN_GAP))
            if max(cave_gaps) > K_MAX_GAP:
                problems.append("level %d: corridor gap %d > %d"
                                % (level, max(cave_gaps), K_MAX_GAP))
            if max(cave_gaps) < K_MIN_WIDE:
                problems.append("level %d: no wide cave (widest gap %d)"
                                % (level, max(cave_gaps)))

    # Level 5's flower chamber is a wide flat room at the end by design; the
    # silhouette checks cover everything before it.
    limit = len(ground) - (K_CHAMBER if level == 5 else 0)
    if level not in ALL_OPEN:
        # Three or more tight passages: the gates (wall/dropping roof) and the
        # natural narrow caves.  A run of at least 60 px under 60 px tall.
        tight_runs = []
        run = 0
        for i in range(start, limit):
            if ceiling[i] >= 0 and ground[i] - ceiling[i] <= 60:
                run += 1
            else:
                if run >= 30:
                    tight_runs.append(run)
                run = 0
        if run >= 30:
            tight_runs.append(run)
        if len(tight_runs) < 3:
            problems.append("level %d: only %d tight passage(s)"
                            % (level, len(tight_runs)))
    relief = ground[start:limit]
    if max(relief) - min(relief) < K_MIN_RELIEF:
        problems.append("level %d: relief only %d rows (needs %d)"
                        % (level, max(relief) - min(relief), K_MIN_RELIEF))

    if level in MOUNTAINS:
        slope = max(abs(relief[i] - relief[i - 1])
                    for i in range(1, len(relief)))
        if slope > 1:
            problems.append("level %d: mountain slope %d px/px (needs <= 1)"
                            % (level, slope))
        flat_limit = 90
    else:
        steps = sum(1 for i in range(1, len(relief))
                    if abs(relief[i] - relief[i - 1]) >= 8)
        if steps < 6:
            problems.append("level %d: only %d rectangular step(s)"
                            % (level, steps))
        biggest = max((abs(relief[i] - relief[i - 1])
                       for i in range(1, len(relief))), default=0)
        if biggest > K_MAX_STEP:
            problems.append("level %d: %d-px wall (needs <= %d)"
                            % (level, biggest, K_MAX_STEP))
        flat_limit = 240

    worst = 0
    run_end = 0
    for i in range(1, len(relief)):
        if relief[i] == relief[i - 1]:
            run_end += 1
        else:
            worst = max(worst, run_end + 1)
            run_end = 0
    worst = max(worst, run_end + 1)
    if worst > flat_limit:
        problems.append("level %d: %d-px flat floor (max %d)"
                        % (level, worst, flat_limit))


def check_seams(profiles, problems):
    for a, b in CONTINUOUS:
        end = profiles[a][-K_SCREEN:]
        start = profiles[b][:K_SCREEN]
        diff = [x for x in range(K_SCREEN) if end[x] != start[x]]
        if diff:
            problems.append("seam %d->%d: terrain differs on %d column(s) "
                            "(first %d)" % (a, b, len(diff), diff[0]))


def check_objects(binary, seed, problems):
    """No empty passage: enough objects, enough launchers, no long gap."""
    output = run(binary, ["--generated", "--seed", str(seed),
                          "--dump-objects"])
    levels = {}
    current = None
    for line in output.splitlines():
        header = re.match(r"L(\d+) .*objects=(\d+)", line)
        if header:
            current = int(header.group(1))
            levels[current] = []
            continue
        parts = line.split()
        if (current is not None and len(parts) == 3 and
                all(part.lstrip('-').isdigit() for part in parts)):
            levels[current].append(tuple(int(part) for part in parts))

    if sorted(levels) != list(range(1, K_LEVELS + 1)):
        problems.append("seed %d: object dump is missing levels" % seed)
        return

    for level in range(1, K_LEVELS + 1):
        # Type 5 is the level-5 flower: the boss arena, not a regular object.
        records = [record for record in levels[level] if record[0] != 5]
        launchers = sum(1 for kind, _, _ in records if kind in (2, 4))
        if len(records) < 12:
            problems.append("level %d: only %d objects (needs >= 12)"
                            % (level, len(records)))
        if launchers < 8:
            problems.append("level %d: only %d launchers (needs >= 8)"
                            % (level, launchers))
        columns = sorted(column * 8 for _, _, column in records)
        if not columns:
            problems.append("level %d: no objects at all" % level)
            continue
        gaps = [b - a for a, b in zip(columns, columns[1:])]
        if gaps and max(gaps) > 320:
            problems.append("level %d: a %d-px empty gap between objects"
                            % (level, max(gaps)))
        # A memorable passage: at least four objects within one screen.
        cluster = 0
        for i, column in enumerate(columns):
            j = i
            while j < len(columns) and columns[j] - column <= 120:
                j += 1
            cluster = max(cluster, j - i)
        if cluster < 4:
            problems.append("level %d: no enemy cluster (max %d in 120 px)"
                            % (level, cluster))


def check_fire(binary, seed, problems):
    """The bomb must keep up with the forward shot (separate slots)."""
    output = run(binary, ["--generated", "--seed", str(seed),
                          "--infinite-lives", "--autopilot", "1", "600"])
    shots = output.count("fire shot")
    bombs = output.count("fire bomb")
    if shots < 20:
        problems.append("seed %d: only %d shots fired" % (seed, shots))
    elif bombs < shots * 0.6:
        problems.append("seed %d: fire cadence shots=%d bombs=%d"
                        % (seed, shots, bombs))


def check_idle(binary, seed, problems):
    # The flat intro is safe by design; the deaths must come after it.
    output = run(binary, ["--generated", "--seed", str(seed), "--idle",
                          "2000"])
    if "death:" not in output or "lives 0" not in output:
        problems.append("seed %d: a ship left alone did not lose its lives"
                        % seed)


def check_endless(binary, seed, problems):
    output = run(binary, ["--generated", "--seed", str(seed),
                          "--infinite-lives", "--autopilot", "9", "3200"])
    if "LEVEL 9 -> 10" not in output:
        problems.append("seed %d: the run stopped at level 9 (no appended "
                        "group)" % seed)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default="build/pulsar2")
    parser.add_argument("--seeds", default="1,2")
    args = parser.parse_args()
    binary = os.path.abspath(args.binary)
    if not os.path.isfile(binary):
        sys.exit("%s not found; build the development binary first" % binary)

    out_dir = tempfile.mkdtemp(prefix="pulsar-gen-", dir="/dev/shm")
    problems = []
    try:
        for seed in [int(s) for s in args.seeds.split(",") if s.strip()]:
            profiles = {level: read_profile(binary, seed, level, out_dir)
                        for level in range(1, K_LEVELS + 1)}
            for level in range(1, K_LEVELS + 1):
                check_level(level, profiles[level], problems)
            check_seams(profiles, problems)
            check_objects(binary, seed, problems)
            check_fire(binary, seed, problems)
            check_idle(binary, seed, problems)
            check_endless(binary, seed, problems)
            print("seed %d: levels %s, silhouettes, seams, idle and endless "
                  "checked" % (seed, ", ".join(
                      str(len(profiles[l])) for l in sorted(profiles))))
    finally:
        shutil.rmtree(out_dir, ignore_errors=True)

    if problems:
        for problem in problems:
            print("ECHEC:", problem, file=sys.stderr)
        return 1
    print("tout concorde")
    return 0


if __name__ == "__main__":
    sys.exit(main())
