// SPDX-License-Identifier: Apache-2.0
// RetroBug contributors.
//
// Software ETC1 decoding for GPUs that lack it (Apple), written from the format description in the Khronos
// OES_compressed_ETC1_RGB8_texture extension.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rb::gfx {
namespace etc1 {

// Each table codeword gives a small and a large intensity step.
constexpr int kSteps[8][2] = {{2, 8},   {5, 17},  {9, 29},   {13, 42},
                              {18, 60}, {24, 80}, {33, 106}, {47, 183}};

struct Half {
  int colour[3];
  const int* steps;
};

// The first four bytes of a block: two base colours, their tables, and the differential and flip flags.
inline void ReadHalves(const std::uint8_t* block, Half (&half)[2]) {
  const bool differential = (block[3] & 2) != 0;
  for (int c = 0; c < 3; ++c) {
    if (differential) {
      const int first = block[c] >> 3;
      const int delta = (block[c] & 7) - ((block[c] & 4) != 0 ? 8 : 0);
      const int second = std::clamp(first + delta, 0, 31);  // outside 0..31 is not valid ETC1
      half[0].colour[c] = first << 3 | first >> 2;
      half[1].colour[c] = second << 3 | second >> 2;
    } else {
      half[0].colour[c] = (block[c] >> 4) * 0x11;
      half[1].colour[c] = (block[c] & 0x0f) * 0x11;
    }
  }
  half[0].steps = kSteps[block[3] >> 5];
  half[1].steps = kSteps[(block[3] >> 2) & 7];
}

}  // namespace etc1

// Whole ETC1 image to tightly packed RGBA8888. Blocks are 8 bytes, stored row by row.
inline bool DecodeEtc1(const void* data, std::size_t size, int width, int height,
                       std::vector<std::uint8_t>& out) {
  out.clear();
  if (data == nullptr || width <= 0 || height <= 0) return false;
  const auto w = static_cast<std::size_t>(width);
  const auto h = static_cast<std::size_t>(height);
  const std::size_t across = (w + 3) / 4;
  if (size < across * ((h + 3) / 4) * 8) return false;
  out.resize(w * h * 4);

  const auto* bytes = static_cast<const std::uint8_t*>(data);
  for (std::size_t top = 0; top < h; top += 4) {
    for (std::size_t left = 0; left < w; left += 4) {
      const std::uint8_t* block = bytes + (top / 4 * across + left / 4) * 8;
      etc1::Half half[2];
      etc1::ReadHalves(block, half);
      const bool stacked = (block[3] & 1) != 0;  // two 4x2 halves, otherwise two 2x4
      // Two bits per pixel, kept as two 16-bit planes and numbered down the columns.
      const unsigned large_or_small = block[6] << 8 | block[7];
      const unsigned negative = block[4] << 8 | block[5];
      for (std::size_t x = 0; x < 4 && left + x < w; ++x) {
        for (std::size_t y = 0; y < 4 && top + y < h; ++y) {
          const unsigned bit = static_cast<unsigned>(x * 4 + y);
          const etc1::Half& part = half[(stacked ? y : x) >= 2 ? 1 : 0];
          int step = part.steps[(large_or_small >> bit) & 1];
          if ((negative >> bit) & 1) step = -step;
          std::uint8_t* pixel = out.data() + ((top + y) * w + left + x) * 4;
          for (int c = 0; c < 3; ++c) {
            pixel[c] = static_cast<std::uint8_t>(std::clamp(part.colour[c] + step, 0, 255));
          }
          pixel[3] = 255;
        }
      }
    }
  }
  return true;
}

}  // namespace rb::gfx
