// Software ETC1 decoding for GPUs that lack it (Apple).
//
// The block decoder is taken from Armbat, Copyright 2026 dima-xd, Apache License 2.0, at the last commit
// before its relicensing (d0266f4^), runtime/src/hle/guest_gles.cpp. Changed for RetroBug: header-only,
// namespace rb::gfx, image loop rewritten.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rb::gfx {
namespace texture_detail {

constexpr int kEtc1Modifiers[8][4] = {
    {2, 8, -2, -8},       {5, 17, -5, -17},     {9, 29, -9, -29},
    {13, 42, -13, -42},   {18, 60, -18, -60},   {24, 80, -24, -80},
    {33, 106, -33, -106}, {47, 183, -47, -183},
};

inline int ClampByte(int value) {
    return value < 0 ? 0 : (value > 255 ? 255 : value);
}

// Differential channels are 5 bits wide; the top three are replicated into the
// low ones so that the full scale reaches 255, the same way a 4-bit channel is
// scaled by 17.
inline int ExpandEtc1FiveBit(int value) {
    return (value << 3) | (value >> 2);
}

// One 64-bit ETC1 block into a 4x4 RGBA8888 tile of 64 bytes. From the most
// significant byte the layout is: the three color pairs, then the two table
// codewords with the differential and flip flags, then the 32-bit index map.
// The index of a pixel is bit x*4+y of the low 16-bit plane (index bit 0) and of
// the plane at +16 (index bit 1) -- column-major, not row-major.
inline void DecodeEtc1Block(std::uint64_t block, unsigned char* out) {
    const bool differential = ((block >> 33) & 1u) != 0;
    const bool flip = ((block >> 32) & 1u) != 0;
    const int table1 = static_cast<int>((block >> 37) & 7u);
    const int table2 = static_cast<int>((block >> 34) & 7u);
    int palette1[3];
    int palette2[3];
    if (differential) {
        // Five-bit base plus a signed three-bit delta for the second palette.
        for (int c = 0; c < 3; ++c) {
            const int shift = 59 - c * 8;
            const int base = static_cast<int>((block >> shift) & 0x1fu);
            const int raw = static_cast<int>((block >> (shift - 3)) & 7u);
            const int delta = (raw & 4) != 0 ? raw - 8 : raw;  // sign-extend 3 bits
            const int other = base + delta;
            palette1[c] = ExpandEtc1FiveBit(base);
            palette2[c] = ExpandEtc1FiveBit(other < 0 ? 0 : (other > 31 ? 31 : other));
        }
    } else {
        for (int c = 0; c < 3; ++c) {
            const int shift = 60 - c * 8;
            palette1[c] = static_cast<int>((block >> shift) & 0xfu) * 17;
            palette2[c] = static_cast<int>((block >> (shift - 4)) & 0xfu) * 17;
        }
    }
    const auto* mods1 = kEtc1Modifiers[table1];
    const auto* mods2 = kEtc1Modifiers[table2];
    const std::uint32_t indices = static_cast<std::uint32_t>(block & 0xffffffffu);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const int bit = x * 4 + y;
            const unsigned index = ((indices >> (16 + bit)) & 1u) * 2u | ((indices >> bit) & 1u);
            const bool second = flip ? (y >= 2) : (x >= 2);
            const int* base = second ? palette2 : palette1;
            const int modifier = (second ? mods2 : mods1)[index];
            unsigned char* pixel = out + static_cast<std::size_t>(y * 4 + x) * 4;
            pixel[0] = static_cast<unsigned char>(ClampByte(base[0] + modifier));
            pixel[1] = static_cast<unsigned char>(ClampByte(base[1] + modifier));
            pixel[2] = static_cast<unsigned char>(ClampByte(base[2] + modifier));
            pixel[3] = 255;
        }
    }
}
}  // namespace texture_detail

// Whole ETC1 image to tightly packed RGBA8888. Blocks are stored big-endian, rows first.
inline bool DecodeEtc1(const void* data, std::size_t size, int width, int height,
                       std::vector<std::uint8_t>& out) {
    out.clear();
    if (data == nullptr || width <= 0 || height <= 0) return false;
    const std::size_t xs = (static_cast<std::size_t>(width) + 3) / 4;
    const std::size_t ys = (static_cast<std::size_t>(height) + 3) / 4;
    if (size < xs * ys * 8) return false;
    out.assign(static_cast<std::size_t>(width) * height * 4, 0);
    const auto* in = static_cast<const std::uint8_t*>(data);
    unsigned char tile[64];
    for (std::size_t by = 0; by < ys; ++by) {
        for (std::size_t bx = 0; bx < xs; ++bx, in += 8) {
            std::uint64_t bits = 0;
            for (int k = 0; k < 8; ++k) bits = (bits << 8) | in[k];
            texture_detail::DecodeEtc1Block(bits, tile);
            const std::size_t w = std::min<std::size_t>(4, width - bx * 4);
            const std::size_t h = std::min<std::size_t>(4, height - by * 4);
            for (std::size_t y = 0; y < h; ++y) {
                std::memcpy(out.data() + ((by * 4 + y) * width + bx * 4) * 4, tile + y * 16, w * 4);
            }
        }
    }
    return true;
}

}  // namespace rb::gfx
