// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "data/game_data.h"

#include <SDL3/SDL_iostream.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

#include "data/terrain_stream.h"

namespace pulsar::data {
namespace {

constexpr char kMagic[8] = {'P', 'U', 'L', 'S', 'A', 'R', '2', 'D'};
constexpr std::uint32_t kVersion = 5;
constexpr std::uint32_t kMaxColumns = 1'000'000;
constexpr std::uint32_t kMaxObjects = 100'000;
constexpr std::uint8_t kCloseEnd = 0x01;   // draw the closing wall on the last column

// Rasterise the level's edges into the strip the renderer blits.  This is the
// same rule tools/export_game_data.py used to bake into the pack, moved here
// so the pack can store the profiles instead of 200 rows per column.
void plot(std::vector<std::uint8_t>& pixels, int width, int height, int x,
          int y, std::uint8_t colour) {
    if (x >= 0 && x < width && y >= 0 && y < height) {
        pixels[static_cast<std::size_t>(y) * width + x] = colour;
    }
}

void connect(std::vector<std::uint8_t>& pixels, int width, int height, int x,
             int from, int to, bool is_ceiling, std::uint8_t colour) {
    // An open edge (-1) must not be joined: filling towards it would draw a
    // long vertical line where the level simply stops having a ceiling.
    if (from < 0 || to < 0) {
        if (to >= 0) plot(pixels, width, height, x, to, colour);
        return;
    }
    if (is_ceiling) {
        if (to > from + 1 && x > 0) {
            for (int y = from; y <= to; ++y) plot(pixels, width, height, x - 1, y, colour);
        } else if (to < from - 1) {
            for (int y = to; y <= from; ++y) plot(pixels, width, height, x, y, colour);
        }
    } else {
        if (to > from + 1) {
            for (int y = from; y <= to; ++y) plot(pixels, width, height, x, y, colour);
        } else if (to < from - 1 && x > 0) {
            for (int y = to; y <= from; ++y) plot(pixels, width, height, x - 1, y, colour);
        }
    }
    plot(pixels, width, height, x, to, colour);
}

// Version 5 stores each edge as a first absolute row followed by runs of a
// constant slope; a cliff too big for a signed byte is written as an absolute
// column.  Decoding is a running sum, so a whole level costs microseconds.
bool decode_profile(const std::vector<std::uint8_t>& data, std::uint32_t width,
                    std::vector<std::int16_t>& out) {
    if (data.size() < 2 || width == 0) return false;
    out.clear();
    out.reserve(width);
    const auto read16 = [&data](std::size_t at) {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(data[at]) |
                                         (static_cast<std::uint16_t>(data[at + 1]) << 8));
    };
    out.push_back(read16(0));
    std::size_t index = 2;
    while (index < data.size() && out.size() < width) {
        const std::uint8_t count = data[index++];
        if (count == 0) {
            if (index + 1 >= data.size()) return false;
            out.push_back(read16(index));
            index += 2;
        } else {
            if (index >= data.size()) return false;
            const auto delta = static_cast<std::int8_t>(data[index++]);
            for (std::uint8_t i = 0; i < count && out.size() < width; ++i) {
                out.push_back(static_cast<std::int16_t>(out.back() + delta));
            }
        }
    }
    return out.size() == width;
}

void rasterise(pulsar::data::LevelData& level) {
    const int width = level.width;
    const int height = level.height;
    level.terrain.assign(static_cast<std::size_t>(width) * height, 0);
    const auto colour = static_cast<std::uint8_t>(level.colour);
    int previous = level.ground.front();
    for (int x = 0; x < width; ++x) {
        connect(level.terrain, width, height, x, previous, level.ground[x],
                false, colour);
        previous = level.ground[x];
    }
    if (!level.ceiling.empty()) {
        previous = level.ceiling.front();
        for (int x = 0; x < width; ++x) {
            const int value = level.ceiling[x];
            if (value < 0 || previous < 0) {
                previous = value;
                continue;
            }
            connect(level.terrain, width, height, x, previous, value, true,
                    colour);
            previous = value;
        }
    }
    if (level.close_end) {
        // The level ends inside a chamber: close its back wall on the last
        // column that was actually drawn.  The profile may carry a blank tail
        // (the scroll stops with the flower on screen), so the last entry of
        // the array is not the chamber's back.
        int last = width - 1;
        while (last > 0 && (level.ground[last] < 0 || level.ceiling[last] < 0)) {
            --last;
        }
        if (level.ground[last] >= 0 && last < static_cast<int>(level.ceiling.size()) &&
            level.ceiling[last] >= 0) {
            for (int y = level.ceiling[last]; y <= level.ground[last]; ++y) {
                plot(level.terrain, width, height, last, y, colour);
            }
        }
    }
}

class Reader {
  public:
    explicit Reader(const std::vector<std::uint8_t>& data) : data_(data) {}

    bool u8(std::uint8_t& value) {
        if (offset_ + 1 > data_.size()) return false;
        value = data_[offset_++];
        return true;
    }

    bool u16(std::uint16_t& value) {
        if (offset_ + 2 > data_.size()) return false;
        value = static_cast<std::uint16_t>(data_[offset_]) |
                static_cast<std::uint16_t>(data_[offset_ + 1] << 8);
        offset_ += 2;
        return true;
    }

    bool u32(std::uint32_t& value) {
        if (offset_ + 4 > data_.size()) return false;
        value = static_cast<std::uint32_t>(data_[offset_]) |
                (static_cast<std::uint32_t>(data_[offset_ + 1]) << 8) |
                (static_cast<std::uint32_t>(data_[offset_ + 2]) << 16) |
                (static_cast<std::uint32_t>(data_[offset_ + 3]) << 24);
        offset_ += 4;
        return true;
    }

    bool i16(std::int16_t& value) {
        std::uint16_t raw = 0;
        if (!u16(raw)) return false;
        value = static_cast<std::int16_t>(raw);
        return true;
    }

    bool bytes(std::size_t count) { return offset_ + count <= data_.size(); }

    bool blob(std::vector<std::uint8_t>& out, std::size_t count) {
        if (!bytes(count)) return false;
        out.assign(data_.begin() + static_cast<std::ptrdiff_t>(offset_),
                   data_.begin() + static_cast<std::ptrdiff_t>(offset_ + count));
        offset_ += count;
        return true;
    }

  private:
    const std::vector<std::uint8_t>& data_;
    std::size_t offset_ = 0;
};

// SDL's I/O layer opens a normal file on desktop and falls back to the APK
// assets on Android, so the same path works for the pack and for the user's
// binary.
bool read_file(const std::string& path, std::vector<std::uint8_t>& out,
               std::string& error) {
    SDL_IOStream* stream = SDL_IOFromFile(path.c_str(), "rb");
    if (!stream) {
        error = "cannot open " + path;
        return false;
    }
    const Sint64 size = SDL_GetIOSize(stream);
    if (size <= 0) {
        SDL_CloseIO(stream);
        error = path + ": empty";
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    const std::size_t got = SDL_ReadIO(stream, out.data(), out.size());
    SDL_CloseIO(stream);
    out.resize(got);
    return true;
}

}  // namespace

void rasterise_level(LevelData& level) { rasterise(level); }

namespace {

// ---- the user's own game binary (docs/11) --------------------------------

// A profile entry of -1 means "no pixel for this column"; the pack builder
// bridged those holes with a straight segment and the runtime loader must
// take the same route, or level 5's chamber gets a different back wall.
constexpr std::int16_t kNoEdge = -1;
constexpr std::uint16_t kDefaultLoadAddress = 0xA000;
constexpr std::uint16_t kDescriptorTable = 0xBBEF;
constexpr int kDescriptorBytes = 14;
constexpr std::uint16_t kEndTable = 0xBC6D;
constexpr int kEndBytes = 3;
constexpr std::size_t kScreenPixels = 320;   // one screen, the level overlap
constexpr int kLevels = 9;
constexpr int kLevel5 = 4;                   // 0-based: the flower ends it
constexpr int kFreshLevel = 5;               // 0-based: level 6 starts fresh
constexpr std::uint16_t kScreenHeight = 200;

// Python's round() halves to even, and tools/pack_from_rom.py used it to
// bridge a hole.  The same rule keeps the decoded levels equal to the v5 pack
// byte for byte, on the exact half cases included.
std::int64_t round_half_even(std::int64_t numerator, std::int64_t denominator) {
    std::int64_t quotient = numerator / denominator;
    std::int64_t remainder = numerator % denominator;
    if (remainder < 0) {
        remainder += denominator;
        --quotient;
    }
    const std::int64_t twice = 2 * remainder;
    if (twice > denominator) return quotient + 1;
    if (twice < denominator) return quotient;
    return (quotient % 2 == 0) ? quotient : quotient + 1;
}

// Draw a straight segment across an interior hole of a profile, exactly like
// tools/pack_from_rom.py's bridge(): a hole that starts or ends the profile
// stays open.
void bridge_profile(std::vector<std::int16_t>& values) {
    const std::size_t count = values.size();
    std::size_t i = 0;
    while (i < count) {
        if (values[i] != kNoEdge) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < count && values[j] == kNoEdge) ++j;
        if (i > 0 && j < count) {
            const std::int64_t from = values[i - 1];
            const std::int64_t to = values[j];
            const std::int64_t span = static_cast<std::int64_t>(j - i + 1);
            for (std::size_t k = i; k < j; ++k) {
                const std::int64_t step = static_cast<std::int64_t>(k - i + 1);
                values[k] = static_cast<std::int16_t>(
                    from + round_half_even((to - from) * step, span));
            }
        }
        i = j;
    }
}

// The last frame of a decode leaves its newest column blank, which would show
// as an eight-pixel hole just before the next level.  Level 5 keeps its tail
// on purpose: it is the stopped scroll on the flower, not a hole.
void trim_to_last_drawn(std::vector<std::int16_t>& ground,
                        std::vector<std::int16_t>& ceiling) {
    std::size_t last = 0;
    bool found = false;
    for (const std::vector<std::int16_t>* profile : {&ground, &ceiling}) {
        for (std::size_t x = profile->size(); x-- > 0;) {
            if ((*profile)[x] < 0) continue;
            last = found ? std::max(last, x) : x;
            found = true;
            break;
        }
    }
    if (!found) return;
    ground.resize(last + 1);
    ceiling.resize(last + 1);
}

// `tools/k7.py` writes the payload after a 5-byte block header: kind 0, the
// payload length and its load address, both big-endian.  A raw `.bin` has no
// header; the game is linked for $A000, which is the only address to use.
void split_container(const std::vector<std::uint8_t>& file,
                     std::vector<std::uint8_t>& payload, std::uint16_t& address,
                     bool& had_container) {
    const auto be16 = [&file](std::size_t at) {
        return static_cast<std::uint16_t>(file[at] << 8 | file[at + 1]);
    };
    had_container = false;
    address = kDefaultLoadAddress;
    if (file.size() >= 5 && file[0] == 0x00) {
        const std::size_t length = be16(1);
        const std::uint16_t load = be16(3);
        if (length > 0 && load >= 0x1000 && file.size() >= 5 + length &&
            static_cast<std::size_t>(load) + length <= 0x10000) {
            payload.assign(file.begin() + 5,
                           file.begin() + static_cast<std::ptrdiff_t>(5 + length));
            address = load;
            had_container = true;
            return;
        }
    }
    payload = file;
}

// A `.k7` is the demodulated tape stream: a 0x3C sync byte, then a block type
// a byte or two later.  Recognising it lets the error name the extraction
// tool instead of "not a Pulsar II image".
bool looks_like_cassette(const std::vector<std::uint8_t>& bytes) {
    const std::size_t limit = std::min<std::size_t>(bytes.size(), 512);
    for (std::size_t i = 0; i + 1 < limit; ++i) {
        if (bytes[i] != 0x3C) continue;
        const auto is_kind = [](std::uint8_t value) {
            return value == 0x00 || value == 0x01 || value == 0xFF;
        };
        if (is_kind(bytes[i + 1])) return true;
        if (bytes[i + 1] == 0x5A && i + 2 < limit && is_kind(bytes[i + 2])) {
            return true;
        }
    }
    return false;
}

// ---- cassette import -----------------------------------------------------
// The `.k7` container is the demodulated tape byte stream:
//
//     sync 0x3C [0x5A] | type | length | data | checksum
//
// A program is a namefile block (type 0x00), one or more data blocks (0x01),
// then an end-of-file block (0xFF).  The checksum is type + length + sum(data)
// modulo 256.  Walking the tape lets the player point the port at the cassette
// image directly; the program content is handed to split_container, which
// strips the 5-byte header when the dumper wrote one.

struct CassetteFile {
    std::string name;
    std::string ext;
    std::vector<std::uint8_t> content;
};

std::string tape_name(const std::uint8_t* data, std::size_t length) {
    std::string out;
    for (std::size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(data[i] & 0x7F);
        if (c == ' ' || c == '\0') break;
        out.push_back(c);
    }
    return out;
}

// Two dumper dialects share the 0x3C sync.  The TO7 blocks store the number of
// data bytes and a checksum of type + length + data.  MO5 recordings found in
// the wild count the type and checksum in the length (0 means 256) and store
// the two's complement of the data sum; a TO7 machine cannot load them.
enum class CassetteDialect { To7, Mo5 };

void walk_cassette(const std::vector<std::uint8_t>& file,
                   std::vector<CassetteFile>& out,
                   CassetteDialect dialect) {
    bool open = false;
    std::size_t pos = 0;
    while (pos + 1 < file.size()) {
        std::size_t sync = pos;
        while (sync < file.size() && file[sync] != 0x3C) ++sync;
        if (sync + 2 >= file.size()) break;
        std::size_t at = sync + 1;
        if (file[at] == 0x5A) ++at;
        if (at + 2 > file.size()) break;
        const std::uint8_t kind = file[at];
        const std::uint8_t raw_length = file[at + 1];
        const std::size_t start = at + 2;
        std::size_t length = raw_length;
        std::size_t checksum_at = start + length;
        if (dialect == CassetteDialect::Mo5) {
            const std::size_t total = raw_length == 0 ? 256 : raw_length;
            if (total < 2) {
                pos = sync + 1;
                continue;
            }
            length = total - 2;
            checksum_at = at + total;
        }
        if (checksum_at >= file.size()) {
            pos = sync + 1;
            continue;
        }
        const std::size_t end = start + length;
        if (end > checksum_at) {
            pos = sync + 1;
            continue;
        }
        std::uint8_t sum =
            dialect == CassetteDialect::To7
                ? static_cast<std::uint8_t>(kind + raw_length)
                : 0;
        for (std::size_t i = start; i < end; ++i) sum += file[i];
        const bool good =
            dialect == CassetteDialect::To7
                ? sum == file[checksum_at]
                : static_cast<std::uint8_t>(sum + file[checksum_at]) == 0;
        if (!good || (kind != 0x00 && kind != 0x01 && kind != 0xFF)) {
            pos = sync + 1;
            continue;
        }
        if (kind == 0x00) {
            CassetteFile entry;
            if (length >= 11) {
                entry.name = tape_name(&file[start], 8);
                entry.ext = tape_name(&file[start + 8], 3);
            }
            out.push_back(std::move(entry));
            open = true;
        } else if (kind == 0x01 && open && !out.empty()) {
            out.back().content.insert(
                out.back().content.end(),
                file.begin() + static_cast<std::ptrdiff_t>(start),
                file.begin() + static_cast<std::ptrdiff_t>(end));
        } else if (kind == 0xFF) {
            open = false;
        }
        pos = checksum_at + 1;
    }
}

std::string lower_ascii(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(
            std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

// Pick the Pulsar II program from the tape and return its content.  A tape can
// hold several games; prefer PULSAR.BIN, then any PULSAR name, then any file
// whose content really starts like the machine image.
bool extract_cassette(const std::vector<std::uint8_t>& file,
                      std::vector<std::uint8_t>& content, std::string& error) {
    std::vector<CassetteFile> files;
    walk_cassette(file, files, CassetteDialect::To7);

    const auto decodes = [](const std::vector<std::uint8_t>& data) {
        std::vector<std::uint8_t> payload;
        std::uint16_t address = kDefaultLoadAddress;
        bool container = false;
        split_container(data, payload, address, container);
        return payload.size() >= 2 && payload[0] == 0x86 &&
               (payload[1] == 0xCC || payload[1] == 0x8C);
    };

    for (int pass = 0; pass < 3; ++pass) {
        for (const CassetteFile& candidate : files) {
            const std::string name = lower_ascii(candidate.name);
            const std::string ext = lower_ascii(candidate.ext);
            const bool pulsar = name.find("pulsar") != std::string::npos;
            if (pass == 0 && !(pulsar && ext == "bin")) continue;
            if (pass == 1 && !pulsar) continue;
            if (candidate.content.empty() || !decodes(candidate.content)) {
                continue;
            }
            content = candidate.content;
            return true;
        }
    }

    // A Pulsar II recording of another Thomson machine (MO5) can be read with
    // the MO5 block dialect.  Name it instead of claiming a generic failure:
    // the program is not for the TO7/TO7-70 and the image cannot be reused.
    std::vector<CassetteFile> mo5;
    walk_cassette(file, mo5, CassetteDialect::Mo5);
    for (const CassetteFile& candidate : mo5) {
        if (lower_ascii(candidate.name).find("pulsar") == std::string::npos) {
            continue;
        }
        std::vector<std::uint8_t> payload;
        std::uint16_t address = kDefaultLoadAddress;
        bool container = false;
        split_container(candidate.content, payload, address, container);
        if (container && address != kDefaultLoadAddress &&
            payload.size() >= 2 && payload[0] == 0x86) {
            char line[192];
            std::snprintf(line, sizeof(line),
                          "MO5 cassette (PULSAR loaded at $%04X): MO5 "
                          "cassettes are incompatible with the TO7/TO7-70",
                          static_cast<unsigned>(address));
            error = line;
            return false;
        }
    }

    if (files.empty()) {
        // The Loriciels original is copy-protected: the first namefile is
        // readable, but the data that follows uses a 0x80 leader with no 0x3C
        // sync at all.  Name that instead of a generic "nothing found".
        for (std::size_t i = 0; i + 16 < file.size() && i < 512; ++i) {
            if (file[i] != 0x3C || file[i + 1] != 0x5A) continue;
            if (std::memcmp(&file[i + 4], "PULSAR", 6) == 0) {
                error = "cassette image: PULSAR found, but its data blocks "
                        "carry no 0x3C sync (Loriciels copy protection); use "
                        "pulsar.bin or a deprotected tape";
                return false;
            }
        }
        error = "cassette image: no tape file found";
        return false;
    }

    std::string names;
    for (const CassetteFile& candidate : files) {
        if (!names.empty()) names += ", ";
        names += candidate.name;
        if (!candidate.ext.empty()) names += "." + candidate.ext;
    }
    error = "cassette image: no Pulsar II program found";
    if (!names.empty()) error += " (files: " + names + ")";
    return false;
}

// The machine's level 6 is the mirror of level 4, 7 of 3, 8 of 2 and 9 of 1:
// `$A4A6` builds those banks by walking the streams backwards.  The pack keeps
// the mirrored profiles, and they are what the game scrolls, so the loader
// takes the same route rather than decoding the mirrored banks again.
int mirror_source(int level) { return 8 - level; }

// One level's object records, exactly as the spawner at $BEFA consumes them:
// it reads forward from the descriptor's pointer, stops at a type byte with
// bit 7 set, and only ever reaches the columns the level paints.  `<$20>`
// starts at the descriptor's ptr4 and is incremented once per painted column,
// so an object spawns when `column <= ptr4 + frames`; the records are stored
// with their global columns and the level's start column is ptr4.
void read_level_objects(const MachineImage& image, std::uint16_t pointer,
                        std::uint16_t last_column,
                        std::vector<ObjectRecord>& out) {
    out.clear();
    std::uint16_t at = pointer;
    while (true) {
        const std::uint8_t type = image.read(at);
        if (type & 0x80) break;               // $BEFA: BMI ends the table
        const std::uint16_t column = static_cast<std::uint16_t>(
            image.read(static_cast<std::uint16_t>(at + 2)) << 8 |
            image.read(static_cast<std::uint16_t>(at + 3)));
        if (column > last_column) break;      // never reached by this level
        ObjectRecord record;
        record.type = type;
        record.variant = image.read(static_cast<std::uint16_t>(at + 1));
        record.column = column;
        out.push_back(record);
        at = static_cast<std::uint16_t>(at + 4);
    }
}

// Level 1 is drawn after its long flat opening: the port starts it 320 pixels
// later, so the objects move with the terrain.

// A NUL-terminated (or $0D-terminated) string in the image, as $A1D3 reads it.
std::string read_string(const MachineImage& image, std::uint16_t address) {
    std::string out;
    for (int index = 0; index < 128; ++index) {
        const std::uint8_t value =
            image.read(static_cast<std::uint16_t>(address + index));
        if (value == 0 || value == 0x0D) break;
        out.push_back(static_cast<char>(value));
    }
    return out;
}

// The screens' words, at the addresses $A5B8/$A77C pass to $A1D3.
void read_screen_text(const MachineImage& image, ScreenText& out) {
    out.author = read_string(image, 0xACA4);
    out.copyright = read_string(image, 0xACBB);
    out.score_label = read_string(image, 0xAD6A);
    out.level_label = read_string(image, 0xAD44);
    out.easy = read_string(image, 0xAD4C);
    out.hard = read_string(image, 0xAD53);
    out.line1 = read_string(image, 0xAD00);
    out.line2 = read_string(image, 0xACE0);
    out.line3 = read_string(image, 0xAD28);
    out.mark1 = read_string(image, 0xACD8);
    out.mark2 = read_string(image, 0xACDC);
    out.mark_training = read_string(image, 0xAD40);
}

}  // namespace

bool load_from_machine(const std::string& path, GameData& out,
                       MachineImageInfo* info, std::string& error) {
    std::vector<std::uint8_t> file;
    if (!read_file(path, file, error)) return false;

    std::vector<std::uint8_t> payload;
    std::uint16_t address = kDefaultLoadAddress;
    bool container = false;
    split_container(file, payload, address, container);

    // The first two bytes of the payload are the video initialisation: 86 CC
    // for the TO7/70, 86 8C for the TO7.  Only the TO7/70 image is validated;
    // the terrain tables are at the same addresses in both.
    const auto is_machine_image = [](const std::vector<std::uint8_t>& data) {
        return data.size() >= 2 && data[0] == 0x86 &&
               (data[1] == 0xCC || data[1] == 0x8C);
    };
    if (!is_machine_image(payload) && looks_like_cassette(file)) {
        // A cassette image: pull the Pulsar II program out of the tape and
        // decode it as if the player had extracted PULSAR.bin first.
        std::vector<std::uint8_t> extracted;
        if (!extract_cassette(file, extracted, error)) return false;
        split_container(extracted, payload, address, container);
    }
    if (!is_machine_image(payload)) {
        error = path +
                ": not a Pulsar II image (a payload starts with 86 CC or "
                "86 8C)";
        return false;
    }
    const bool to7 = payload[1] == 0x8C;

    MachineImage image;
    if (!image.load(payload, address)) {
        error = path + ": the payload does not fit in the 64 KB image";
        return false;
    }

    // Refuse an image whose descriptor table does not point into the payload:
    // decoding it would run the painter over garbage for two thousand frames.
    const auto word = [&image](std::uint16_t at) {
        return static_cast<std::uint16_t>(image.read(at) << 8 |
                                          image.read(static_cast<std::uint16_t>(at + 1)));
    };
    const auto inside = [address, &payload](std::uint16_t at) {
        return at >= address &&
               static_cast<std::size_t>(at - address) < payload.size();
    };
    for (int level = 0; level < kLevels; ++level) {
        const std::uint16_t record =
            static_cast<std::uint16_t>(kDescriptorTable + kDescriptorBytes * level);
        const std::uint16_t end_record =
            static_cast<std::uint16_t>(kEndTable + kEndBytes * level);
        if (!inside(record) || !inside(static_cast<std::uint16_t>(record + 13)) ||
            !inside(end_record)) {
            error = path + ": the level tables are outside the payload";
            return false;
        }
        const std::uint16_t first = word(record);
        const std::uint16_t second = word(static_cast<std::uint16_t>(record + 4));
        // Levels 6-9 read the banks $A4A6 builds at $CD9B and $D601, outside
        // the loaded payload: only their lower bound can be checked.
        constexpr std::uint16_t kMirrorBase = 0xCD9B;
        const auto usable = [&](std::uint16_t at) {
            return inside(at) || (level >= kFreshLevel && at >= kMirrorBase);
        };
        if (!usable(first) || (second != 0 && !usable(second))) {
            error = path + ": level " + std::to_string(level + 1) +
                    "'s terrain stream is outside the payload";
            return false;
        }
        // Level 5's end entry points into the mirrored bank on purpose; the
        // decoder stops it at $B461 instead.
        if (level != kLevel5 && !usable(word(end_record))) {
            error = path + ": level " + std::to_string(level + 1) +
                    "'s end address is outside the payload";
            return false;
        }
    }

    out.levels.assign(kLevels, LevelData{});
    build_mirrored_banks(image);              // $A4A6
    build_mirrored_objects(image);            // $A4D8
    if (!load_sprites(image, out.sprites, error)) return false;
    read_screen_text(image, out.text);
    out.fixture = false;
    out.generated = false;

    std::array<std::vector<std::int16_t>, kLevels> ground;
    std::array<std::vector<std::int16_t>, kLevels> ceiling;
    std::array<std::uint8_t, kLevels> colours{};
    // Columns a level paints: the spawner's column counter ends there, so it
    // is what decides which object records a level can ever reach.
    std::array<std::uint16_t, kLevels> frames{};

    for (int level = 0; level < kLevels; ++level) {
        colours[level] = static_cast<std::uint8_t>(
            (image.read(static_cast<std::uint16_t>(
                 kDescriptorTable + kDescriptorBytes * level + 13)) >> 3) & 0x07);
    }

    // Levels 1-5 exist in the binary; 6-9 are their mirror (see above).
    for (int level = 0; level <= kLevel5; ++level) {
        TerrainEdges edges;
        if (!decode_level(image, level, edges)) {
            error = path + ": cannot decode level " + std::to_string(level + 1);
            return false;
        }
        frames[level] = static_cast<std::uint16_t>(edges.ground.size() / 8);
        bridge_profile(edges.ground);
        bridge_profile(edges.ceiling);
        if (level != kLevel5) trim_to_last_drawn(edges.ground, edges.ceiling);
        ground[level] = std::move(edges.ground);
        ceiling[level] = std::move(edges.ceiling);
    }
    for (int level = kLevel5 + 1; level < kLevels; ++level) {
        const int source = mirror_source(level);
        ground[level].assign(ground[source].rbegin(), ground[source].rend());
        ceiling[level].assign(ceiling[source].rbegin(), ceiling[source].rend());
        // The mirrored level scrolls its own mirrored stream, which is not the
        // same length as its source's: decode it for the frame count only.
        TerrainEdges mirrored;
        if (!decode_level(image, level, mirrored)) {
            error = path + ": cannot decode level " + std::to_string(level + 1);
            return false;
        }
        frames[level] = static_cast<std::uint16_t>(mirrored.ground.size() / 8);
    }

    // Every level but the sixth opens with the last screen of the one before:
    // the machine keeps drawing across the seam, and the game swaps levels
    // while the camera sits on that duplicated screen.  Forcing the pixels
    // identical is what makes the swap invisible.
    for (int level = 1; level < kLevels; ++level) {
        if (level == kFreshLevel) continue;
        if (ground[level].size() < kScreenPixels ||
            ground[level - 1].size() < kScreenPixels) {
            continue;
        }
        const auto overlap = [](std::vector<std::int16_t>& current,
                                const std::vector<std::int16_t>& previous) {
            std::vector<std::int16_t> merged(previous.end() -
                                                 static_cast<std::ptrdiff_t>(kScreenPixels),
                                             previous.end());
            merged.insert(merged.end(),
                          current.begin() +
                              static_cast<std::ptrdiff_t>(kScreenPixels),
                          current.end());
            current.swap(merged);
        };
        overlap(ground[level], ground[level - 1]);
        overlap(ceiling[level], ceiling[level - 1]);
    }

    for (int level = 0; level < kLevels; ++level) {
        LevelData& data = out.levels[level];
        data.colour = colours[level];
        data.height = kScreenHeight;
        data.width = static_cast<std::uint16_t>(ground[level].size());
        data.close_end = level == kLevel5;
        data.ground = std::move(ground[level]);
        data.ceiling = std::move(ceiling[level]);
        // The descriptor's ptr4 is the global column the level starts at: the
        // spawner's counter begins there, so subtracting it puts every record
        // at its local position.  The level 1 flat opening is kept: this is
        // the player's own image, not a trimmed port fixture.
        const std::uint16_t record =
            static_cast<std::uint16_t>(kDescriptorTable + kDescriptorBytes * level);
        const std::uint16_t ptr4 = word(static_cast<std::uint16_t>(record + 6));
        const std::uint16_t objects = word(static_cast<std::uint16_t>(record + 2));
        data.start_column = ptr4;
        // Levels 2-5 and 7-9 start with the last screen of the one before;
        // level 6 is the fresh start and level 1 keeps its own opening.
        data.copied_opening =
            (level != 0 && level != kFreshLevel)
                ? static_cast<std::uint16_t>(kScreenPixels)
                : 0;
        read_level_objects(
            image, objects,
            static_cast<std::uint16_t>(ptr4 + frames[level]), data.objects);
        rasterise_level(data);
    }

    if (info) {
        info->load_address = address;
        info->container = container;
        info->to7 = to7;
    }
    return true;
}

bool load_game_data(const std::string& path, GameData& out, std::string& error) {
    // The pack carries no artwork: the fallback shapes are the port's own,
    // and a binary run replaces them with the decoded ones.
    make_placeholder_sprites(out.sprites);
    out.fixture = true;
    out.generated = false;
    std::vector<std::uint8_t> data;
    if (!read_file(path, data, error)) return false;
    if (data.size() < 16 || std::memcmp(data.data(), kMagic, sizeof(kMagic)) != 0) {
        error = path + ": bad magic";
        return false;
    }

    Reader reader(data);
    std::uint8_t magic[8];
    for (auto& byte : magic) {
        if (!reader.u8(byte)) {
            error = path + ": truncated header";
            return false;
        }
    }
    std::uint32_t version = 0;
    std::uint32_t count = 0;
    if (!reader.u32(version) || !reader.u32(count)) {
        error = path + ": truncated header";
        return false;
    }
    // Version 3 baked the strip into the pack; version 4 stores the profiles
    // and rasterises here.  Both are read so an older pack still runs.
    if (version != kVersion && version != 4 && version != 3) {
        error = path + ": unsupported version";
        return false;
    }
    const bool has_flags = version >= 4;
    if (count != kLevels) {
        error = path + ": expected 9 levels";
        return false;
    }
    out.levels.assign(kLevels, LevelData{});

    for (std::size_t level_index = 0; level_index < out.levels.size();
         ++level_index) {
        auto& level = out.levels[level_index];
        level.copied_opening =
            (level_index != 0 && level_index != kFreshLevel)
                ? static_cast<std::uint16_t>(kScreenPixels)
                : 0;
        std::uint8_t colour = 0;
        std::uint16_t width = 0;
        std::uint16_t height = 0;
        std::uint16_t start_column = 0;
        std::uint8_t flags = 0;
        std::uint32_t object_count = 0;
        if (!reader.u8(colour) || !reader.u16(width) || !reader.u16(height) ||
            !reader.u16(start_column) || (has_flags && !reader.u8(flags))) {
            error = path + ": truncated level header";
            return false;
        }
        if (width == 0 || height == 0 || height > 1024) {
            error = path + ": bad terrain size";
            return false;
        }
        level.colour = colour;
        level.width = width;
        level.height = height;
        level.start_column = start_column;
        level.close_end = (flags & kCloseEnd) != 0;

        if (version >= 5) {
            std::uint32_t ground_size = 0;
            std::uint32_t ceiling_size = 0;
            std::vector<std::uint8_t> ground_blob;
            std::vector<std::uint8_t> ceiling_blob;
            if (!reader.u32(ground_size) || ground_size > kMaxColumns * 2 ||
                !reader.blob(ground_blob, ground_size) ||
                !reader.u32(ceiling_size) || ceiling_size > kMaxColumns * 2 ||
                !reader.blob(ceiling_blob, ceiling_size)) {
                error = path + ": truncated profiles";
                return false;
            }
            if (!decode_profile(ground_blob, width, level.ground) ||
                !decode_profile(ceiling_blob, width, level.ceiling)) {
                error = path + ": bad profile";
                return false;
            }
        } else {
            std::uint16_t ground_count = 0;
            if (!reader.u16(ground_count) || ground_count == 0 ||
                ground_count > width) {
                error = path + ": bad ground count";
                return false;
            }
            level.ground.resize(ground_count);
            for (auto& value : level.ground) {
                if (!reader.i16(value)) {
                    error = path + ": truncated ground";
                    return false;
                }
            }
            std::uint16_t ceiling_count = 0;
            if (!reader.u16(ceiling_count) || ceiling_count > kMaxColumns) {
                error = path + ": bad ceiling count";
                return false;
            }
            level.ceiling.resize(ceiling_count);
            for (auto& value : level.ceiling) {
                if (!reader.i16(value)) {
                    error = path + ": truncated ceiling";
                    return false;
                }
            }
        }
        if (version >= 4) {
            // The strip is built from the profiles, so the pack no longer
            // carries 200 bytes per column.
            rasterise(level);
        } else {
            level.terrain.resize(static_cast<std::size_t>(width) * height);
            for (auto& pixel : level.terrain) {
                if (!reader.u8(pixel)) {
                    error = path + ": truncated terrain";
                    return false;
                }
            }
        }
        if (!reader.u32(object_count) || object_count > kMaxObjects) {
            error = path + ": bad object count";
            return false;
        }
        level.objects.resize(object_count);
        for (auto& object : level.objects) {
            std::uint8_t type = 0;
            std::uint8_t variant = 0;
            std::uint16_t column = 0;
            if (!reader.u8(type) || !reader.u8(variant) || !reader.u16(column)) {
                error = path + ": truncated objects";
                return false;
            }
            object.type = type;
            object.variant = variant;
            object.column = column;
        }
    }
    return true;
}

}  // namespace pulsar::data
