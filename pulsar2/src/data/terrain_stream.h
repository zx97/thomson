// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// The machine's own terrain painter ($BF4A..$C0BE) and its driver
// ($BE2D), translated instruction by instruction.
//
// This is not a model of the terrain: it is the routine the TO7/70 runs, with
// the same zero-page variables, the same two video banks and the same flags.
// tools/terrain_port.py is the same translation in Python, and tools/
// rom_terrain.py runs the real code; all three give the same bytes.
#pragma once

#include <cstdint>
#include <vector>

namespace pulsar::data {

// A 64 KB image of the machine's memory, the game loaded at its load address.
class MachineImage {
  public:
    explicit MachineImage(std::uint16_t load_address = 0xA000);

    // Load the game binary at its address (the caller checks the address).
    bool load(const std::vector<std::uint8_t>& bytes, std::uint16_t address);

    std::uint8_t read(std::uint16_t address) const { return mem_[address]; }
    void write(std::uint16_t address, std::uint8_t value) {
        mem_[address] = value;
    }

  private:
    std::vector<std::uint8_t> mem_;
};

// One level's edges, one row per pixel column, -1 where an edge is absent.
struct TerrainEdges {
    std::vector<std::int16_t> ground;
    std::vector<std::int16_t> ceiling;
};

// Run $A4A6: the mirrored banks that levels 6-9 read backwards from.
void build_mirrored_banks(MachineImage& image);

// Run $A4D8: the mirrored object tables that levels 6-9 read, built from the
// block at $B7D5 into $D233.  Each record keeps its type and variant and gets
// `column' = $0590 - column` (+1 for the rocket types 2 and 4).
void build_mirrored_objects(MachineImage& image);

// Decode one level straight from the game image.  `level` is 0-based; the
// descriptor is read where the machine reads it.
bool decode_level(MachineImage& image, int level, TerrainEdges& out);

// Debug: run the painter and write the shape plane after every call
// (8000 bytes per call) to `path`.  Used to compare the translation with the
// machine's own code frame by frame.
void write_vram_frames(MachineImage& image, int level, const char* path);

// Number of frames the level lasts (one byte column per frame).
int decoded_frames(const TerrainEdges& edges);

}  // namespace pulsar::data
