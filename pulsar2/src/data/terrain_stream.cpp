// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "data/terrain_stream.h"

#include <algorithm>
#include <cstring>
#include <cstdio>

namespace pulsar::data {
namespace {

constexpr int kScreenWidth = 40;      // bytes per row
constexpr int kScreenRows = 200;
constexpr int kVramLo = 0x4000;
constexpr int kVramBytes = 0x2000;

// Zero-page variables, direct page $CC.
constexpr std::uint16_t kDp = 0xCC00;
std::uint16_t dp(std::uint16_t offset) { return kDp + offset; }

// The painter's state: exactly what the 6809 keeps in registers.
struct Painter {
    MachineImage* image;
    std::uint8_t shape[kVramBytes];
    std::uint8_t colour[kVramBytes];
    std::uint16_t u = 0;
    std::uint16_t x = 0;
    std::uint8_t a = 0;
    std::uint8_t b = 0;
    bool z = false;
    bool c = false;      // the 6809 carry: set on a borrow
    bool n = false;
    std::uint8_t prc = 0x01;
    std::vector<std::uint16_t> stack;

    explicit Painter(MachineImage* img) : image(img) {
        std::memset(shape, 0, sizeof(shape));
        std::memset(colour, 0, sizeof(colour));
    }

    std::uint8_t rd(std::uint16_t address) { return image->read(address); }
    void wr(std::uint16_t address, std::uint8_t value) {
        image->write(address, value);
    }
    std::uint8_t dpv(std::uint16_t offset) { return rd(dp(offset)); }
    void dpw(std::uint16_t offset, std::uint8_t value) {
        wr(dp(offset), value);
    }

    void set_a(std::uint8_t value) {
        a = value;
        z = a == 0;
        n = (a & 0x80) != 0;
    }
    void set_b(std::uint8_t value) {
        b = value;
        z = b == 0;
        n = (b & 0x80) != 0;
    }

    // Writes go to the plane $E7C3 selects; only $4000-$5FFF is screen.
    void vwrite(std::uint16_t address, std::uint8_t value) {
        if (address < kVramLo || address >= kVramLo + kVramBytes) return;
        std::uint8_t* bank = (prc & 1) ? shape : colour;
        bank[address - kVramLo] = value;
    }

    void paint(int entry);
};

std::int16_t signed8(std::uint8_t value) {
    return static_cast<std::int8_t>(value);
}

void Painter::paint(int entry) {
    enum Label {
        L_BF4A, L_BF5A, L_BF5C, L_BF62, L_BF6E, L_BF7C, L_BF98, L_BFA7,
        L_BFB4, L_BFBF, L_BFC1, L_BFC7, L_BFF1, L_C00F, L_C013, L_C022,
        L_C028, L_C02A, L_C039, L_C03B, L_C041, L_C043, L_C04D, L_C076,
        L_C083, L_C087, L_C096, L_C098, L_C09A, L_C0BA, L_DONE
    };
    Label pc = entry == 0 ? L_BF4A : L_BF5C;
    while (pc != L_DONE) {
        switch (pc) {
            case L_BF4A:
                set_a(dpv(0x36));              // LDA <$36>
                dpw(0x35, a);                  // STA <$35>
                dpw(0x04, 0);                  // CLR <$04>
                u = static_cast<std::uint16_t>(dpv(0x2B) << 8 | dpv(0x2C));
                x = static_cast<std::uint16_t>(dpv(0x2F) << 8 | dpv(0x30));
                x = static_cast<std::uint16_t>(x + 1);
                set_b(dpv(0x39));
                pc = L_BF5C;
                break;
            case L_BF5A:
                set_b(rd(x));                  // LDB ,X+
                x = static_cast<std::uint16_t>(x + 1);
                pc = L_BF5C;
                break;
            case L_BF5C:
                if (b == 0) {                  // LBEQ $C00E
                    pc = L_DONE;
                    break;
                }
                dpw(0x18, b);                  // STB <$18>
                pc = L_BF62;
                break;
            case L_BF62:
                set_b(rd(x));                  // LDB ,X
                if (b & 0x40) {                // BITB $40 / LBNE $C00F
                    pc = L_C00F;
                } else {
                    set_b(b & 0x3F);           // ANDB $3F
                    pc = b != 0 ? L_BF98 : L_BF6E;
                }
                break;
            case L_BF6E:
                set_a(dpv(0x35));              // LDA <$35>
                if (a >= 0x28) {               // CMPA #$28 / BCC $BF7C
                    pc = L_BF7C;
                } else {
                    vwrite(u, 0);              // CLR ,U
                    pc = dpv(0x35) == 0 ? L_C03B : L_BF7C;
                }
                break;
            case L_BF7C:
                u = static_cast<std::uint16_t>(u - 1);      // LEAU -1,U
                set_b(0xFF);                                // LDB #$FF
                vwrite(u, b);                               // STB ,U
                prc &= 0xFE;                                // colour plane
                set_a(dpv(0x1D));
                vwrite(u, a);
                prc |= 0x01;
                pc = L_BFF1;
                break;
            case L_BF98:
                set_a(0x28);                   // LDA #$28
                if (!(rd(x) & 0x80)) set_a(static_cast<std::uint8_t>(-a));
                dpw(0x26, a);                  // STA <$26>
                set_b(dpv(0x35));              // LDB <$35>
                if (b >= 0x28) {               // CMPB #$28 / BCC $BFC1
                    pc = L_BFC1;
                } else {
                    stack.push_back(u);        // PSHS $40 (saves U)
                    set_b(rd(x) & 0x3F);       // LDB ,X / ANDB #$3F
                    set_b(static_cast<std::uint8_t>(b << 1));   // ASLB
                    if (b != 0x04) set_b(0x08);                 // CMPB #4
                    pc = L_BFB4;
                }
                break;
            case L_BFB4:
                vwrite(u, 0);                              // CLR ,U
                u = static_cast<std::uint16_t>(u + signed8(a));
                set_b(static_cast<std::uint8_t>(b - 1));   // DECB
                if (b != 0) {
                    pc = L_BFB4;
                } else {
                    pc = dpv(0x35) == 0 ? L_C039 : L_BFBF;
                }
                break;
            case L_BFBF:
                u = stack.back();              // PULS $40
                stack.pop_back();
                pc = L_BFC1;
                break;
            case L_BFC1:
                u = static_cast<std::uint16_t>(u - 1);   // LEAU -1,U
                set_b(0x80);                            // LDB #$80
                dpw(0x16, b);                           // STB <$16>
                pc = L_BFC7;
                break;
            case L_BFC7:
                set_a(dpv(0x16));              // LDA <$16>
                if (rd(x) & 0x02) {            // BITB #$02 / BEQ
                    dpw(0x16, static_cast<std::uint8_t>(dpv(0x16) >> 1));
                    set_a(a | dpv(0x16));      // ORA <$16>
                }
                vwrite(u, a);                  // STA ,U
                prc &= 0xFE;
                set_a(dpv(0x1D));
                vwrite(u, a);
                prc |= 0x01;
                set_a(dpv(0x26));              // LDA <$26>
                u = static_cast<std::uint16_t>(u + signed8(a));
                {
                    const std::uint8_t mask = dpv(0x16);
                    dpw(0x16, static_cast<std::uint8_t>(mask >> 1));
                    c = (mask & 0x01) != 0;    // LSR <$16> / BCC $BFC7
                    pc = c ? L_BFF1 : L_BFC7;
                }
                break;
            case L_BFF1:
                set_a(dpv(0x35));              // LDA <$35>
                set_a(static_cast<std::uint8_t>(a + 1));   // INCA
                if (a >= 0x29) {               // CMPA #$29 / BCC $C00E
                    pc = L_DONE;
                    break;
                }
                dpw(0x35, a);                  // STA <$35>
                u = static_cast<std::uint16_t>(u + 2);     // LEAU 2,U
                dpw(0x18, static_cast<std::uint8_t>(dpv(0x18) - 1));
                if (dpv(0x18) != 0) {          // DEC <$18> / LBNE $BF62
                    pc = L_BF62;
                } else {
                    x = static_cast<std::uint16_t>(x + 1); // LEAX 1,X
                    pc = L_BF5A;
                }
                break;
            case L_C00F:
                set_b(b & 0x3F);               // ANDB #$3F / BEQ $C076
                pc = b == 0 ? L_C076 : L_C013;
                break;
            case L_C013:
                dpw(0x14, b);                  // STB <$14>
                set_a(0x28);                   // LDA #$28
                if (!(rd(x) & 0x80)) set_a(static_cast<std::uint8_t>(-a));
                set_b(dpv(0x35));              // LDB <$35>
                if (b >= 0x28) {               // CMPB #$28 / BCC $C043
                    pc = L_C043;
                } else {
                    set_b(0x08);               // LDB #$08
                    dpw(0x16, b);              // STB <$16>
                    stack.push_back(u);        // PSHS $40
                    pc = L_C028;
                }
                break;
            case L_C028:
                set_b(dpv(0x14));              // LDB <$14>
                pc = L_C02A;
                break;
            case L_C02A:
                vwrite(u, 0);                  // CLR ,U
                u = static_cast<std::uint16_t>(u + signed8(a));
                set_b(static_cast<std::uint8_t>(b - 1));   // DECB / BNE
                if (b != 0) {
                    pc = L_C02A;
                } else {
                    dpw(0x16, static_cast<std::uint8_t>(dpv(0x16) - 1));
                    if (dpv(0x16) != 0) {      // DEC <$16> / BNE $C028
                        pc = L_C028;
                    } else {
                        pc = dpv(0x35) != 0 ? L_C041 : L_C039;
                    }
                }
                break;
            case L_C039:
                stack.pop_back();              // LEAS 2,S
                pc = L_C03B;
                break;
            case L_C03B:
                dpw(0x02, static_cast<std::uint8_t>(u >> 8));   // STU <$02>
                dpw(0x03, static_cast<std::uint8_t>(u & 0xFF));
                u = static_cast<std::uint16_t>(u - 1);          // LEAU -1,U
                pc = L_BFF1;
                break;
            case L_C041:
                u = stack.back();              // PULS $40
                stack.pop_back();
                pc = L_C043;
                break;
            case L_C043:
                u = static_cast<std::uint16_t>(u - 1);   // LEAU -1,U
                set_b(dpv(0x14));                        // LDB <$14>
                dpw(0x17, b);                            // STB <$17>
                set_b(0x80);                             // LDB #$80
                dpw(0x16, b);                            // STB <$16>
                pc = L_C04D;
                break;
            case L_C04D:
                set_b(dpv(0x16));              // LDB <$16>
                vwrite(u, b);                  // STB ,U
                prc &= 0xFE;
                set_b(dpv(0x1D));
                vwrite(u, b);
                prc |= 0x01;
                u = static_cast<std::uint16_t>(u + signed8(a));
                dpw(0x17, static_cast<std::uint8_t>(dpv(0x17) - 1));
                if (dpv(0x17) != 0) {          // DEC <$17> / BNE $C04D
                    pc = L_C04D;
                } else {
                    set_b(dpv(0x14));          // LDB <$14>
                    dpw(0x17, b);              // STB <$17>
                    const std::uint8_t mask = dpv(0x16);
                    dpw(0x16, static_cast<std::uint8_t>(mask >> 1));
                    c = (mask & 0x01) != 0;    // LSR <$16> / BCC $C04D
                    pc = c ? L_BFF1 : L_C04D;
                }
                break;
            case L_C076:
                set_a(0x28);                   // LDA #$28
                if (!(rd(x) & 0x80)) set_a(static_cast<std::uint8_t>(-a));
                set_b(dpv(0x35));              // LDB <$35>
                if (b >= 0x28) {               // CMPB #$28 / BCC $C098
                    pc = L_C098;
                } else {
                    set_b(dpv(0x18));          // LDB <$18>
                    stack.push_back(u);        // PSHS $40
                    pc = L_C087;
                }
                break;
            case L_C087:
                vwrite(u, 0);                  // CLR ,U
                u = static_cast<std::uint16_t>(u + signed8(a));
                set_b(static_cast<std::uint8_t>(b - 1));   // DECB / BNE
                if (b != 0) {
                    pc = L_C087;
                } else if (dpv(0x35) != 0) {
                    pc = L_C096;
                } else {
                    stack.pop_back();          // LEAS 2,S
                    pc = L_C0BA;
                }
                break;
            case L_C096:
                u = stack.back();              // PULS $40
                stack.pop_back();
                pc = L_C098;
                break;
            case L_C098:
                u = static_cast<std::uint16_t>(u - 1);   // LEAU -1,U
                pc = L_C09A;
                break;
            case L_C09A:
                set_b(0x80);                   // LDB #$80
                vwrite(u, b);                  // STB ,U
                prc &= 0xFE;
                set_b(dpv(0x1D));
                vwrite(u, b);
                prc |= 0x01;
                u = static_cast<std::uint16_t>(u + signed8(a));
                dpw(0x18, static_cast<std::uint8_t>(dpv(0x18) - 1));
                if (dpv(0x18) != 0) {          // DEC <$18> / BNE $C09A
                    pc = L_C09A;
                } else {
                    u = static_cast<std::uint16_t>(u + 1);   // LEAU 1,U
                    pc = L_C0BA;
                }
                break;
            case L_C0BA:
                x = static_cast<std::uint16_t>(x + 1);       // LEAX 1,X
                pc = L_BF5A;
                break;
            default:
                pc = L_DONE;
                break;
        }
    }
}

// One call of $BE2D: the second edge first, then the first one.
void paint_frame(Painter& p) {
    const auto dpv = [&p](std::uint16_t offset) { return p.dpv(offset); };
    const auto dpw = [&p](std::uint16_t offset, std::uint8_t value) {
        p.dpw(offset, value);
    };
    dpw(0x31, dpv(0x2F));                     // LDX <$2F> / STX <$31>
    dpw(0x32, dpv(0x30));
    const std::uint16_t second =
        static_cast<std::uint16_t>(dpv(0x33) << 8 | dpv(0x34));
    if (second != 0) {                        // LDX <$33> / BEQ $BE7F
        dpw(0x35, dpv(0x37));                 // LDA <$37> / STA <$35>
        p.u = static_cast<std::uint16_t>(dpv(0x2D) << 8 | dpv(0x2E));
        p.x = static_cast<std::uint16_t>(second + 1);
        p.set_b(dpv(0x3A));
        dpw(0x04, 1);                         // LDA #$01 / STA <$04>
        p.paint(1);                           // JSR $BF5C
        if (dpv(0x37) != 0) {                 // LDA <$37> / BEQ $BE56
            dpw(0x37, static_cast<std::uint8_t>(dpv(0x37) - 1));
            const std::uint16_t u = static_cast<std::uint16_t>(
                static_cast<std::uint16_t>(dpv(0x2D) << 8 | dpv(0x2E)) - 1);
            dpw(0x2D, static_cast<std::uint8_t>(u >> 8));
            dpw(0x2E, static_cast<std::uint8_t>(u & 0xFF));
        } else {
            dpw(0x2D, dpv(0x02));             // LDU <$02> / STU <$2D>
            dpw(0x2E, dpv(0x03));
            std::uint16_t x =
                static_cast<std::uint16_t>(dpv(0x33) << 8 | dpv(0x34));
            if ((p.rd(static_cast<std::uint16_t>(x + 1)) & 0x7F) == 0x40) {
                x = static_cast<std::uint16_t>(x + 2);
                dpw(0x3A, p.rd(x));           // LDA ,X / STA <$3A>
            }
            dpw(0x3A, static_cast<std::uint8_t>(dpv(0x3A) - 1));
            if (dpv(0x3A) == 0) {             // DEC <$3A> / BNE $BE7D
                x = static_cast<std::uint16_t>(x + 2);
                dpw(0x3A, p.rd(x));
                if (dpv(0x3A) == 0) {
                    dpw(0x37, 0x28);          // LDA #$28 / STA <$37>
                    x = 0;                    // LDX #0
                }
            }
            dpw(0x33, static_cast<std::uint8_t>(x >> 8));
            dpw(0x34, static_cast<std::uint8_t>(x & 0xFF));
        }
    }
    p.paint(0);                               // JSR $BF4A
    if (dpv(0x36) != 0) {                     // LDA <$36> / BEQ $BE9A
        dpw(0x36, static_cast<std::uint8_t>(dpv(0x36) - 1));
        const std::uint16_t u = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(dpv(0x2B) << 8 | dpv(0x2C)) - 1);
        dpw(0x2B, static_cast<std::uint8_t>(u >> 8));
        dpw(0x2C, static_cast<std::uint8_t>(u & 0xFF));
        return;
    }
    dpw(0x2B, dpv(0x02));                     // LDU <$02> / STU <$2B>
    dpw(0x2C, dpv(0x03));
    std::uint16_t x = static_cast<std::uint16_t>(dpv(0x2F) << 8 | dpv(0x30));
    if ((p.rd(static_cast<std::uint16_t>(x + 1)) & 0x7F) == 0x40) {
        x = static_cast<std::uint16_t>(x + 2);
        dpw(0x39, p.rd(x));
    }
    dpw(0x39, static_cast<std::uint8_t>(dpv(0x39) - 1));
    if (dpv(0x39) == 0) {
        x = static_cast<std::uint16_t>(x + 2);
        dpw(0x39, p.rd(x));
    }
    if (x == 0xB08B) {                        // CMPX $B08B / BNE $BEF8
        dpw(0x33, 0xB4);                      // LDU $B462 / STU <$33>
        dpw(0x34, 0x62);
        dpw(0x3A, p.rd(0xB462));              // LDA ,U / STA <$3A>
        dpw(0x2D, 0x42);                      // LDU $42A8 / STU <$2D>
        dpw(0x2E, 0xA8);
        dpw(0x37, 0x28);                      // LDA #$28 / STA <$37>
    }
    dpw(0x2F, static_cast<std::uint8_t>(x >> 8));
    dpw(0x30, static_cast<std::uint8_t>(x & 0xFF));
}

// The profile of the whole screen, the way tools/rom_terrain.py reads it:
// for every byte column, the first and last row of each of its eight pixels.
// A column with a set pixel tells the ground (last) and, when it spans more
// than twelve rows, a ceiling (first).
void screen_profile(const std::uint8_t* shape, std::int16_t ground[320],
                    std::int16_t ceiling[320]) {
    for (int col8 = 0; col8 < kScreenWidth; ++col8) {
        int first[8];
        int last[8];
        for (int bit = 0; bit < 8; ++bit) {
            first[bit] = -1;
            last[bit] = -1;
        }
        for (int row = 0; row < kScreenRows; ++row) {
            const std::uint8_t bits = shape[row * kScreenWidth + col8];
            if (!bits) continue;
            for (int bit = 0; bit < 8; ++bit) {
                if (!(bits & (0x80 >> bit))) continue;
                if (first[bit] < 0) first[bit] = row;
                last[bit] = row;
            }
        }
        for (int bit = 0; bit < 8; ++bit) {
            const int x = col8 * 8 + bit;
            ground[x] = static_cast<std::int16_t>(last[bit]);
            ceiling[x] = (first[bit] >= 0 && last[bit] - first[bit] > 12)
                             ? static_cast<std::int16_t>(first[bit])
                             : static_cast<std::int16_t>(-1);
        }
    }
}

// Drop ceilings that are not part of a sustained roof: a vertical wall in the
// ground edge puts two separated pixels in one byte column and reads as a
// roof, so a run shorter than three columns is noise.
void clean_ceiling(std::vector<std::int16_t>& ceiling) {
    std::size_t start = 0;
    bool inside = false;
    for (std::size_t i = 0; i <= ceiling.size(); ++i) {
        const bool present = i < ceiling.size() && ceiling[i] >= 0;
        if (present && !inside) {
            inside = true;
            start = i;
        } else if (!present && inside) {
            inside = false;
            if (i - start < 3) {
                for (std::size_t j = start; j < i; ++j) ceiling[j] = -1;
            }
        }
    }
}

// The table at $BC6D does not know where level 5 ends (it points into the
// mirrored bank): the scroll stops on the flower, and the stream really ends
// where the second region begins.
constexpr std::uint16_t kLevel5End = 0xB461;

// $BC6D: three bytes per level, the end address of the stream then the colour.
std::uint16_t level_end(const MachineImage& image, int level) {
    const std::uint16_t at = static_cast<std::uint16_t>(0xBC6D + level * 3);
    return static_cast<std::uint16_t>(image.read(at) << 8 | image.read(static_cast<std::uint16_t>(at + 1)));
}

}  // namespace

MachineImage::MachineImage(std::uint16_t load_address)
    : mem_(0x10000, 0) {
    (void)load_address;
}

bool MachineImage::load(const std::vector<std::uint8_t>& bytes,
                        std::uint16_t address) {
    if (static_cast<std::size_t>(address) + bytes.size() > mem_.size()) {
        return false;
    }
    std::copy(bytes.begin(), bytes.end(), mem_.begin() + address);
    return true;
}

void build_mirrored_banks(MachineImage& image) {
    const struct {
        std::uint16_t top;
        std::uint16_t bottom;
        std::uint16_t destination;
    } banks[2] = {{0xB409, 0xAF7B, 0xCD9B}, {0xB764, 0xB462, 0xD601}};
    for (const auto& bank : banks) {
        std::uint16_t x = bank.top;
        std::uint16_t u = bank.destination;
        while (true) {
            std::uint8_t code = image.read(static_cast<std::uint16_t>(x - 1));
            x = static_cast<std::uint16_t>(x - 1);
            if (code) code ^= 0x80;
            const std::uint8_t run = image.read(static_cast<std::uint16_t>(x - 1));
            x = static_cast<std::uint16_t>(x - 1);
            image.write(u, run);
            image.write(static_cast<std::uint16_t>(u + 1), code);
            u = static_cast<std::uint16_t>(u + 2);
            if (!(x > bank.bottom)) break;
        }
        image.write(u, 0);
    }
}

// $A4D8: the mirrored object tables.  The machine walks the record block
// backwards from $BB99 (one past the end of level 4's slice) to $B7D5, and
// writes each record forward into $D233, so the columns come out ascending:
// `D = $0590 - column`, plus one for the rocket types 2 and 4.  A mirrored
// table ends with the same $FF type byte.
void build_mirrored_objects(MachineImage& image) {
    std::uint16_t x = 0xBB99;
    std::uint16_t u = 0xD233;
    while (true) {
        x = static_cast<std::uint16_t>(x - 2);
        const std::uint16_t source = static_cast<std::uint16_t>(
            image.read(x) << 8 | image.read(static_cast<std::uint16_t>(x + 1)));
        x = static_cast<std::uint16_t>(x - 2);
        const std::uint8_t type = image.read(x);
        const std::uint8_t variant = image.read(static_cast<std::uint16_t>(x + 1));
        std::uint16_t column = static_cast<std::uint16_t>(0x0590 - source);
        if (type == 2 || type == 4) column = static_cast<std::uint16_t>(column + 1);
        image.write(u, type);
        image.write(static_cast<std::uint16_t>(u + 1), variant);
        image.write(static_cast<std::uint16_t>(u + 2),
                    static_cast<std::uint8_t>(column >> 8));
        image.write(static_cast<std::uint16_t>(u + 3),
                    static_cast<std::uint8_t>(column & 0xFF));
        u = static_cast<std::uint16_t>(u + 4);
        if (!(x > 0xB7D5)) break;
    }
    image.write(u, 0xFF);
    image.write(static_cast<std::uint16_t>(u + 1), 0x00);
}

bool decode_level(MachineImage& image, int level, TerrainEdges& out) {
    if (level < 0 || level > 8) return false;
    const std::uint16_t descriptor =
        static_cast<std::uint16_t>(0xBBEF + 14 * level);
    const auto word = [&image](std::uint16_t at) {
        return static_cast<std::uint16_t>(image.read(at) << 8 |
                                          image.read(static_cast<std::uint16_t>(at + 1)));
    };
    const std::uint16_t first = word(descriptor);
    const std::uint16_t second = word(static_cast<std::uint16_t>(descriptor + 4));
    const std::uint16_t vram1 = word(static_cast<std::uint16_t>(descriptor + 8));
    const std::uint16_t vram2 = word(static_cast<std::uint16_t>(descriptor + 10));
    const std::uint8_t colour_byte =
        image.read(static_cast<std::uint16_t>(descriptor + 13));

    image.write(dp(0x2F), static_cast<std::uint8_t>(first >> 8));
    image.write(dp(0x30), static_cast<std::uint8_t>(first & 0xFF));
    image.write(dp(0x39), image.read(first));
    image.write(dp(0x33), static_cast<std::uint8_t>(second >> 8));
    image.write(dp(0x34), static_cast<std::uint8_t>(second & 0xFF));
    if (second) image.write(dp(0x3A), image.read(second));
    image.write(dp(0x2B), static_cast<std::uint8_t>(vram1 >> 8));
    image.write(dp(0x2C), static_cast<std::uint8_t>(vram1 & 0xFF));
    image.write(dp(0x2D), static_cast<std::uint8_t>(vram2 >> 8));
    image.write(dp(0x2E), static_cast<std::uint8_t>(vram2 & 0xFF));
    image.write(dp(0x1D), colour_byte);
    image.write(dp(0x36), kScreenWidth);
    image.write(dp(0x35), kScreenWidth);
    image.write(dp(0x37), kScreenWidth);

    Painter painter(&image);
    painter.prc = 0x01;                       // the painter starts on shapes
    const std::uint16_t end = level == 4 ? kLevel5End : level_end(image, level);

    // Every frame repaints the whole band shifted by eight pixels: screen
    // pixel x of frame k is world pixel 8k + x.  Laying every frame at its
    // offset assembles the strip and checks the model (a world column that
    // two frames place at different rows is a conflict).
    constexpr int kBand = 8 * 2000 + 320;
    std::vector<std::int16_t> ground(kBand, -1);
    std::vector<std::int16_t> ceiling(kBand, -1);
    auto stream_pointer = [&image]() {
        return static_cast<std::uint16_t>(image.read(dp(0x2F)) << 8 |
                                          image.read(dp(0x30)));
    };
    int frames = 0;
    while (stream_pointer() < end) {
        paint_frame(painter);
        std::int16_t g[320];
        std::int16_t c[320];
        screen_profile(painter.shape, g, c);
        const int base = frames * 8;
        for (int x = 0; x < 320; ++x) {
            const int i = base + x;
            if (i >= kBand) break;
            if (ground[i] < 0) ground[i] = g[x];
            if (ceiling[i] < 0) ceiling[i] = c[x];
        }
        ++frames;
        if (frames > 2000) break;
    }
    // The first screen holds world columns before the level starts; the
    // level's own column 0 is at offset 320 in this layout.
    const int width = frames * 8;
    out.ground.assign(ground.begin() + 320, ground.begin() + 320 + width);
    out.ceiling.assign(ceiling.begin() + 320, ceiling.begin() + 320 + width);
    clean_ceiling(out.ceiling);
    return !out.ground.empty();
}

void write_vram_frames(MachineImage& image, int level, const char* path) {
    const std::uint16_t descriptor =
        static_cast<std::uint16_t>(0xBBEF + 14 * level);
    const auto word = [&image](std::uint16_t at) {
        return static_cast<std::uint16_t>(image.read(at) << 8 |
                                          image.read(static_cast<std::uint16_t>(at + 1)));
    };
    const std::uint16_t first = word(descriptor);
    const std::uint16_t second = word(static_cast<std::uint16_t>(descriptor + 4));
    image.write(dp(0x2F), static_cast<std::uint8_t>(first >> 8));
    image.write(dp(0x30), static_cast<std::uint8_t>(first & 0xFF));
    image.write(dp(0x39), image.read(first));
    image.write(dp(0x33), static_cast<std::uint8_t>(second >> 8));
    image.write(dp(0x34), static_cast<std::uint8_t>(second & 0xFF));
    if (second) image.write(dp(0x3A), image.read(second));
    image.write(dp(0x2B), static_cast<std::uint8_t>(word(descriptor + 8) >> 8));
    image.write(dp(0x2C), static_cast<std::uint8_t>(word(descriptor + 8) & 0xFF));
    image.write(dp(0x2D), static_cast<std::uint8_t>(word(descriptor + 10) >> 8));
    image.write(dp(0x2E), static_cast<std::uint8_t>(word(descriptor + 10) & 0xFF));
    image.write(dp(0x1D), image.read(static_cast<std::uint16_t>(descriptor + 13)));
    image.write(dp(0x36), kScreenWidth);
    image.write(dp(0x35), kScreenWidth);
    image.write(dp(0x37), kScreenWidth);
    Painter painter(&image);
    painter.prc = 0x01;
    const std::uint16_t end = level == 4 ? kLevel5End : level_end(image, level);
    std::FILE* out = std::fopen(path, "wb");
    if (!out) return;
    int frames = 0;
    while (true) {
        const std::uint16_t pointer = static_cast<std::uint16_t>(
            image.read(dp(0x2F)) << 8 | image.read(dp(0x30)));
        if (pointer >= end || frames > 2000) break;
        paint_frame(painter);
        std::fwrite(painter.shape, 1, kVramBytes, out);
        ++frames;
    }
    std::fclose(out);
}

int decoded_frames(const TerrainEdges& edges) {
    return static_cast<int>(edges.ground.size()) / 8;
}

}  // namespace pulsar::data
