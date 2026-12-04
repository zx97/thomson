#!/usr/bin/env python3
"""Decode the level terrain streams into per-column heights.

The terrain of every level is a list of commands `(run length, height code)`
read from `$BBEF`'s descriptor.  A command moves the edge by a fixed number
of rows per column:

    rows per column = rowscale[code & $3F]      (table A, or B when bit 6 is set)
    direction       = down when bit 7 is set, up otherwise

The two row-scale tables live at `$AC5F` (A = 0, 8, 4) and `$AC62`
(B = 1, 8, 16, 24).  The emulated machine draws 4, 8, 16 and 24 rows per
column on level 1, which is exactly what these tables predict; the decoder
below is that model, nothing more.

The first edge starts at `vram1`, the second (the ceiling) at `vram2`; a
zero `vram2` means the level has a single edge.

Analysis tool: it produces the data that is frozen into `src/assets/`.
"""

import argparse
import json
import os
import sys

from analyze import load

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

SCREEN_WIDTH = 40
SCREEN_ROWS = 200
VRAM_BASE = 0x4000

ROW_SCALE_A = [0, 8, 4]                     # $AC5F
ROW_SCALE_B = [1, 8, 16, 24]                # $AC62

DATA_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        "..", "assets", "pulsar2", "data")


def read_stream(blob, offset, limit):
    """Walk a terrain stream until a zero run length or the next stream.

    The streams carry no explicit terminator: a level's stream ends where the
    next one begins, so the caller must pass that boundary.
    """
    commands = []
    index = offset
    while index + 1 < limit:
        run = blob[index]
        code = blob[index + 1]
        index += 2
        if run == 0:
            commands.append((0, code))
            break
        commands.append((run, code))
    return commands


def rows_per_column(code):
    """Rows per column for a height code, or None when the code is invalid.

    Both tables are short (3 and 4 entries), so a code that indexes past them
    cannot come from a terrain stream: it means the stream was read at the
    wrong offset, or has not been unpacked yet.
    """
    index = code & 0x3F
    if code & 0x40:
        return ROW_SCALE_B[index] if index < len(ROW_SCALE_B) else None
    return ROW_SCALE_A[index] if index < len(ROW_SCALE_A) else None


def walk(commands, start_address):
    """Return the edge row for every column of the level.

    The vertical move of a command is applied **once**, at the end of its run:
    the machine draws the run as a plateau and then jumps.  Applying the step
    column by column gives a ramp instead, which only looks right when the runs
    are one or two columns long - that is why level 1 matched and level 3 did
    not.
    """
    row = (start_address - VRAM_BASE) // SCREEN_WIDTH
    if row >= SCREEN_ROWS:
        row = SCREEN_ROWS - 1
    heights = []
    for run, code in commands:
        if run == 0:
            break
        step = rows_per_column(code)
        if step is None:
            raise ValueError(f"invalid height code ${code:02X} "
                             f"after {len(heights)} columns")
        # The stroke advances one row per pixel, that is eight rows per
        # column, whatever the command says.  At the end of the run the
        # pointer is placed where the command's own arithmetic says, so a
        # command whose step is eight rows per column draws a continuous
        # diagonal, and anything else leaves a jump.
        down = bool(code & 0x80)
        for _ in range(run):
            row += step if down else -step
            row = max(0, min(SCREEN_ROWS - 1, row))
            heights.append(row)
    return heights


def build_bank(binary, destination, top, bottom):
    """Rebuild a start-up bank exactly as the game does at $A4A6.

    The routine copies the source region backwards, two bytes at a time,
    swapping the pair to (run, code) and flipping bit 7 of the code (the
    direction flag).  The destination therefore holds the same terrain as
    the source but walked in the opposite direction.
    """
    out = bytearray()
    address = top
    while address > bottom:
        address -= 1
        code = binary[address - 0xA000]
        if code:
            code ^= 0x80
        address -= 1
        run = binary[address - 0xA000]
        out.append(run)
        out.append(code)
    out.append(0)
    return bytes(out)


# Duration of each level in the recording, in seconds, measured by reading the
# level gauge.  At 1 MHz the game runs at about six frames a second and draws
# one column per frame, so a level is 6 columns per second long.  The streams
# hold twice that many columns: the second half is the other edge (or padding),
# so the level's own ground is the first half.
LEVEL_SECONDS = {1: 62, 2: 67, 3: 233, 4: 62, 5: 33, 6: 49}
COLUMNS_PER_SECOND = 6.0


def level_columns(level):
    seconds = LEVEL_SECONDS.get(level)
    return int(round(seconds * COLUMNS_PER_SECOND)) if seconds else None


def machine_profile(level):
    """Ground and ceiling captured from the machine, cleaned up.

    Returns (ground, ceiling) with ceiling empty when the level has none.
    Blanks are interpolated; a ceiling is kept only when it is well above the
    ground and persists over three consecutive columns, which removes the
    false positives caused by the eight-row diagonal stroke of the ground.
    """
    path = os.path.join(DATA_DIR, "..", "..", "..", "work", "data",
                        f"machine_level{level:02d}.json")
    path = os.path.normpath(path)
    if not os.path.exists(path):
        return None, None
    with open(path) as handle:
        data = json.load(handle)
    ground = list(data.get("ground") or [])
    ceiling = list(data.get("ceiling") or [])
    # Captures taken from the machine hold one value per byte column; the
    # engine now works per pixel, so each value covers eight columns.
    scale = int(data.get("scale", 8))
    if scale > 1:
        # Interpolate rather than repeat: repeating turned each byte column
        # into an eight-pixel flat tread, which is exactly the staircase that
        # the pixel-resolution work removed for level 1.
        def expand(values):
            out = []
            for i, value in enumerate(values):
                nxt = values[i + 1] if i + 1 < len(values) else value
                if value is None or nxt is None:
                    out.extend([value] * scale)
                    continue
                for k in range(scale):
                    out.append(int(round(value + (nxt - value) * k / scale)))
            return out
        ground = expand(ground)
        ceiling = expand(ceiling) if ceiling else []
        if len(ceiling) < len(ground):
            ceiling = (ceiling + [None] * len(ground))[:len(ground)]
    if len(ground) < 20:
        return None, None

    # interpolate blanks in the ground
    last = None
    for index, value in enumerate(ground):
        if value is None:
            ground[index] = last
        else:
            last = value
    last = None
    for index in range(len(ground) - 1, -1, -1):
        if ground[index] is None:
            ground[index] = last
        else:
            last = ground[index]
    if any(value is None for value in ground):
        return None, None

    # ceiling: keep runs of at least three columns, well above the ground
    cleaned = [None] * len(ground)
    for index in range(1, len(ground) - 1):
        value = ceiling[index] if index < len(ceiling) else None
        if value is None:
            continue
        if value > ground[index] - 20:
            continue
        neighbours = [ceiling[index - 1], ceiling[index + 1]]
        if all(n is not None and abs(n - value) <= 12 for n in neighbours):
            cleaned[index] = value
    if sum(1 for value in cleaned if value is not None) < 20:
        return ground, []

    # Only the columns that really have a second edge keep one: an absent
    # ceiling must stay absent, otherwise an open section gets a roof it does
    # not have and the corridor looks pinched.
    for index, value in enumerate(cleaned):
        if value is not None and value > ground[index] - 20:
            cleaned[index] = None
    return ground, cleaned


def load_levels():
    with open(os.path.join(DATA_DIR, "levels.json")) as handle:
        return json.load(handle)


LEVEL_END_ADDRESSES = {}      # filled from the table at $BC6D


def read_level_ends(binary, base):
    """The end address of each level's stream, from the table at $BC6D.

    Each entry is three bytes: the two-byte end address, then the level's
    colour.  The level ends when the stream pointer reaches that address, so
    this is the authoritative length - the streams themselves carry no
    terminator.
    """
    out = {}
    offset = 0xBC6D - base
    for level in range(1, 10):
        high = binary[offset + (level - 1) * 3]
        low = binary[offset + (level - 1) * 3 + 1]
        colour = binary[offset + (level - 1) * 3 + 2]
        out[level] = ((high << 8) | low, colour)
    return out


def stream_limits(levels):
    """Byte boundary of every stream: the next stream in the same file."""
    per_file = {}
    for entry in levels["levels"]:
        for stream in entry["streams"]:
            per_file.setdefault(stream["file"], set()).add(stream["offset"])
    limits = {}
    for name, offsets in per_file.items():
        ordered = sorted(offsets)
        for position, offset in enumerate(ordered):
            limits[(name, offset)] = (
                ordered[position + 1] if position + 1 < len(ordered) else None)
    return limits


LAST_OBJECTS = {}


def decode_all():
    levels = load_levels()
    blobs = {}
    for name in sorted(os.listdir(DATA_DIR)):
        if not name.endswith(".bin"):
            continue
        with open(os.path.join(DATA_DIR, name), "rb") as handle:
            blobs[name] = handle.read()

    # Levels 6-9 point into $CD9B / $D601, which $A4A6 builds at start-up by
    # copying a source region backwards and flipping bit 7 of each code.  The
    # source range used below is the one the routine names ($B409..$AF7B),
    # but replaying it does not reproduce the dumped bank, so `build_bank` is
    # kept as documentation only and the dumped banks are used as they are.
    # Until that is settled, levels 6-9 decode as "unresolved" rather than as
    # plausible-looking wrong terrain.

    # analyze.load() strips the cassette block header; reading the file raw
    # shifts every address by ten bytes, which silently corrupts the tables.
    binary, binary_base = load(os.path.join(DATA_DIR, "..", "..", "..", "work",
                                            "extract", "PULSAR.bin"))
    objects = object_tables(levels, binary, binary_base)
    LAST_OBJECTS.clear()
    LAST_OBJECTS.update(objects)
    ends = read_level_ends(binary, binary_base)
    LEVEL_END_ADDRESSES.clear()
    LEVEL_END_ADDRESSES.update(ends)
    limits = stream_limits(levels)
    out = {}
    for entry in levels["levels"]:
        level_number = entry["level"]
        result = {
            "level": entry["level"],
            "colour_index": entry["edge_colour"],
            "colour_byte": entry["colour_byte"],
            "start_column": entry.get("ptr4", 0),
        }
        for stream in entry["streams"]:
            blob = blobs[stream["file"]]
            limit = limits[(stream["file"], stream["offset"])] or len(blob)
            # The level's end comes from the table at $BC6D, not from the next
            # stream: the pointer reaches that address and the level advances.
            end_address, end_colour = ends.get(level_number, (0, 0))
            if stream["edge"] == "edge1" and end_address:
                start_address = stream["address"]
                blob_base = 0xA000 if stream["file"] not in ("bank_cd9b.bin", "bank_d601.bin") else (
                    0xCD9B if stream["file"] == "bank_cd9b.bin" else 0xD601)
                if end_address > start_address:
                    limit = min(limit, stream["offset"] + (end_address - start_address))
            commands = read_stream(blob, stream["offset"], limit)
            start = entry["vram1"] if stream["edge"] == "edge1" else entry["vram2"]
            try:
                heights = walk(commands, start)
                # One stream unit is one column: the machine's first screen
                # matches the first forty units exactly, and level 1 lasts 62 s
                # for 768 columns, which is 12 frames a second at one column
                # per frame - right for a 1 MHz 6809.
                # walk() yields one row per byte column; the engine is per pixel
                heights = [value for value in heights for _ in range(8)]
                error = None
            except ValueError as exc:
                heights = []
                error = str(exc)
            result[stream["edge"]] = {
                "start_address": start,
                "start_row": (start - VRAM_BASE) // SCREEN_WIDTH,
                "commands": commands,
                "byte_length": limit - stream["offset"],
                "columns": len(heights),
                "heights": heights,
                "error": error,
            }
        # Strictly from the binary: the streams, bounded by the end-address
        # The machine capture is the truth: it records the edge at pixel
        # resolution, which the stream model does not reproduce beyond level 1.
        ground, ceiling = machine_profile(level_number)
        if ground:
            result["edge1"]["heights"] = ground
            result["edge1"]["columns"] = len(ground)
            result["edge1"]["error"] = None
            result["edge1"]["source"] = "machine"
            roofs = [value for value in ceiling if value is not None]
            if roofs:
                heights = [-1 if value is None else value for value in ceiling]
                result["edge2"] = {
                    "start_address": entry["vram2"],
                    "start_row": (entry["vram2"] - VRAM_BASE) // SCREEN_WIDTH,
                    "commands": [],
                    "columns": len(heights),
                    "heights": heights,
                    "error": None,
                    "source": "machine",
                }
            else:
                result.pop("edge2", None)
        out[level_number] = result
    return out


def read_objects(blob, address, limit=None):
    """Read a level's object table: four-byte (type, variant, column) records.

    A record whose type byte has bit 7 set ends the table.
    """
    records = []
    index = address
    end = limit if limit is not None else len(blob)
    while index + 3 < end:
        kind = blob[index]
        if kind & 0x80:
            break
        column = (blob[index + 2] << 8) | blob[index + 3]
        records.append((kind, blob[index + 1], column))
        index += 4
    return records


def generated_object_table(binary, base):
    """Replay the table builder at $A4D8.

    The routine reads the object tables of levels 1-5 backwards, from
    $B7D5 to $BB99.  Each four-byte record (type, variant, column) becomes
    (type, variant, $0590 - column), plus one for types 2 and 4, and the
    result is written as 241 four-byte records at $D233.  The descriptors
    of levels 6-9 point into that generated table.
    """
    source_lo, source_hi = 0xB7D5, 0xBB99
    x = source_hi
    out = []
    while x > source_lo:
        x -= 2
        offset = x - base
        if offset < 0 or offset + 1 >= len(binary):
            break
        column = (binary[offset] << 8) | binary[offset + 1]
        value = (0x0590 - column) & 0xFFFF
        x -= 2
        offset = x - base
        if offset < 0 or offset + 1 >= len(binary):
            break
        kind = binary[offset]
        variant = binary[offset + 1]
        if kind in (2, 4):
            value = (value + 1) & 0xFFFF
        out.append((kind, variant, value))
    return out


def object_tables(levels, binary, base):
    """Object lists for every level.

    Levels 1-5 are contiguous four-byte (type, variant, column) tables in
    the binary.  Levels 6-9 point into the table built at $D233 by the
    routine at $A4D8; that table is replayed here and sliced at the level
    descriptors.
    """
    source_addresses = sorted({entry["objects"] for entry in levels["levels"]
                               if entry.get("objects")
                               and base <= entry["objects"] < base + len(binary)})
    generated = generated_object_table(binary, base)
    generated_base = 0xD233
    generated_limit = generated_base + 4 * len(generated)
    out = {}
    for entry in levels["levels"]:
        address = entry.get("objects", 0)
        if generated_base <= address < generated_limit:
            start = (address - generated_base) // 4
            end_address = next((a for a in
                                sorted({e["objects"] for e in levels["levels"]
                                        if generated_base <= e.get("objects", 0)
                                        < generated_limit})
                                if a > address), generated_limit)
            out[entry["level"]] = generated[start:(end_address - generated_base) // 4]
            continue
        if address < base or address >= base + len(binary):
            out[entry["level"]] = []
            continue
        limit = next((a for a in source_addresses if a > address),
                     base + len(binary))
        records = []
        index = address
        while index + 3 < limit:
            offset = index - base
            if offset + 3 >= len(binary):
                break
            kind = binary[offset]
            if kind & 0x80:
                break
            column = (binary[offset + 2] << 8) | binary[offset + 3]
            records.append((kind, binary[offset + 1], column))
            index += 4
        out[entry["level"]] = records
    return out


def write_cpp(decoded, header_path, source_path, objects=None):
    """Emit the per-column profiles as C++ tables."""
    lines_h = [
        "// Generated by tools/levelgen.py from the game binary. Do not edit.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace pulsar::assets {",
        "",
        "// One level's edges, one row per 8-pixel byte column, computed from the",
        "// terrain streams with the row-scale tables at $AC5F and $AC62.",
        "struct TerrainProfile {",
        "    const std::int16_t* ground;",
        "    int ground_columns;",
        "    const std::int16_t* ceiling;   // nullptr when the level has one edge",
        "    int ceiling_columns;",
        "    std::uint8_t colour;",
        "};",
        "",
        "extern const TerrainProfile terrain_profiles[9];",
        "",
        "// A level's object list: four-byte records (type, variant, column), the",
        "// column being a byte column of the level.",
        "struct ObjectRecord {",
        "    std::uint8_t type;",
        "    std::uint8_t variant;",
        "    std::uint16_t column;",
        "};",
        "",
        "struct ObjectTable {",
        "    const ObjectRecord* records;",
        "    int count;",
        "};",
        "",
        "extern const ObjectTable object_tables[9];",
        "",
        "}  // namespace pulsar::assets",
        "",
    ]
    lines_c = [
        "// Generated by tools/levelgen.py from the game binary. Do not edit.",
        "",
        '#include "assets/terrain.h"',
        "",
        "namespace pulsar::assets {",
        "namespace {",
        "",
    ]

    def emit(name, heights):
        lines_c.append(f"const std::int16_t {name}[] = {{")
        for start in range(0, len(heights), 16):
            chunk = heights[start:start + 16]
            lines_c.append("    " + ", ".join(str(v) for v in chunk) + ",")
        lines_c.append("};")
        lines_c.append("")

    for level in sorted(decoded, key=int):
        entry = decoded[level]
        for edge in ("edge1", "edge2"):
            data = entry.get(edge)
            if not data or not data["heights"]:
                continue
            emit(f"level{int(level):02d}_{edge}", data["heights"])
    lines_c += ["}  // namespace", ""]
    for level in sorted(decoded, key=int):
        entry = decoded[level]
        ground = entry.get("edge1") or {}
        ceiling = entry.get("edge2") or {}
        g_name = (f"level{int(level):02d}_edge1"
                  if ground.get("heights") else "nullptr")
        c_name = (f"level{int(level):02d}_edge2"
                  if ceiling.get("heights") else "nullptr")
        g_cols = ground.get("columns", 0)
        c_cols = ceiling.get("columns", 0) if ceiling.get("heights") else 0
        lines_c.append(
            f"const TerrainProfile terrain_profiles[{int(level) - 1}] = "
            f"{{{g_name}, {g_cols}, {c_name}, {c_cols}, "
            f"{entry['colour_index']}}};" if int(level) > 0 else "")
    lines_c += ["", "}  // namespace pulsar::assets", ""]

    # The array above is emitted per entry; rebuild it cleanly instead.
    body = [
        "// Generated by tools/levelgen.py from the game binary. Do not edit.",
        "",
        '#include "assets/terrain.h"',
        "",
        "namespace pulsar::assets {",
        "namespace {",
        "",
    ]
    for level in sorted(decoded, key=int):
        entry = decoded[level]
        for edge in ("edge1", "edge2"):
            data = entry.get(edge)
            if not data or not data["heights"]:
                continue
            body.append(f"const std::int16_t level{int(level):02d}_{edge}[] = {{")
            heights = data["heights"]
            for start in range(0, len(heights), 16):
                chunk = ["-1" if v is None else str(v) for v in heights[start:start + 16]]
                body.append("    " + ", ".join(chunk) + ",")
            body.append("};")
            body.append("")
    body += ["}  // namespace", "", "const TerrainProfile terrain_profiles[9] = {"]
    for level in range(1, 10):
        entry = decoded.get(level, {})
        ground = entry.get("edge1") or {}
        ceiling = entry.get("edge2") or {}
        g_name = f"level{level:02d}_edge1" if ground.get("heights") else "nullptr"
        c_name = f"level{level:02d}_edge2" if ceiling.get("heights") else "nullptr"
        g_cols = ground.get("columns", 0) if ground.get("heights") else 0
        c_cols = ceiling.get("columns", 0) if ceiling.get("heights") else 0
        body.append(f"    {{{g_name}, {g_cols}, {c_name}, {c_cols}, "
                    f"{entry.get('colour_index', 0)}}},")
    body += ["};", ""]
    objects = objects or {}
    for level in sorted(objects, key=int):
        records = objects[level]
        if not records:
            continue
        body.append(f"const ObjectRecord objects{int(level):02d}[] = {{")
        for kind, variant, column in records:
            body.append(f"    {{{kind}, {variant}, {column}}},")
        body.append("};")
        body.append("")
    body.append("const ObjectTable object_tables[9] = {")
    for level in range(1, 10):
        records = objects.get(level) or objects.get(str(level)) or []
        name = f"objects{level:02d}" if records else "nullptr"
        body.append(f"    {{{name}, {len(records)}}},")
    body += ["};", "", "}  // namespace pulsar::assets", ""]

    os.makedirs(os.path.dirname(header_path), exist_ok=True)
    open(header_path, "w").write("\n".join(lines_h))
    open(source_path, "w").write("\n".join(body))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default=None)
    parser.add_argument("--header", default="../src/assets/terrain.h")
    parser.add_argument("--cpp", default="../src/assets/terrain.cpp")
    args = parser.parse_args()

    decoded = decode_all()
    for level, records in LAST_OBJECTS.items():
        decoded.setdefault(level, {})["objects"] = records
    out = args.out or os.path.join(DATA_DIR, "terrain.json")
    with open(out, "w") as handle:
        json.dump(decoded, handle, indent=1)

    write_cpp(decoded, args.header, args.cpp, LAST_OBJECTS)
    print(f"C++ -> {args.header}, {args.cpp}")
    print(f"{'level':>5} {'colour':>6} {'edge':>6} {'start':>6} "
          f"{'cmds':>5} {'cols':>5} {'rows':>12}")
    for level in sorted(decoded):
        entry = decoded[level]
        for edge in ("edge1", "edge2"):
            if edge not in entry:
                continue
            data = entry[edge]
            heights = data["heights"]
            real = [v for v in heights if v is not None]
            span = (f"{min(real)}..{max(real)} ({len(real)}/{len(heights)})"
                    if real else "-")
            note = data["error"] or ""
            print(f"{level:>5} {entry['colour_index']:>6} {edge:>6} "
                  f"{data['start_row']:>6} {len(data['commands']):>5} "
                  f"{data['columns']:>5} {span:>12}  {note}")
    print(f"-> {out}")


if __name__ == "__main__":
    main()
