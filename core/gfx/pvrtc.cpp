/*
 * RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
 *
 * Written from the PVRTC1 chapter of the Khronos Data Format Specification.
 *
 * An image is two low-resolution pictures, A and B, one colour of each per block, plus a weight per pixel
 * that blends them. Both pictures are enlarged bilinearly between block centres and wrap at the edges.
 */
#include "rb/gfx/pvrtc.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace rb::gfx {
namespace {

using Colour = std::array<int, 4>;  ///< red, green, blue in 5 bits, alpha in 4

struct Block {
  Colour a, b;
  std::uint32_t weights;
  bool alternate;  ///< the modulation mode bit
};

constexpr int kWeight[4] = {0, 3, 5, 8};

int Bits(std::uint32_t word, int low, int count) { return static_cast<int>(word >> low & ((1u << count) - 1)); }
int From4(int v) { return v << 1 | v >> 3; }
int From3(int v) { return v << 2 | v >> 1; }

Block ReadBlock(const std::uint8_t* at) {
  std::uint32_t weights, c;
  std::memcpy(&weights, at, 4);
  std::memcpy(&c, at + 4, 4);
  Block out{};
  out.weights = weights;
  out.alternate = (c & 1) != 0;
  // A has one blue bit fewer than B: the mode bit takes its place.
  out.a = Bits(c, 15, 1) != 0
              ? Colour{Bits(c, 10, 5), Bits(c, 5, 5), From4(Bits(c, 1, 4)), 15}
              : Colour{From4(Bits(c, 8, 4)), From4(Bits(c, 4, 4)), From3(Bits(c, 1, 3)), Bits(c, 12, 3) << 1};
  out.b = Bits(c, 31, 1) != 0
              ? Colour{Bits(c, 26, 5), Bits(c, 21, 5), Bits(c, 16, 5), 15}
              : Colour{From4(Bits(c, 24, 4)), From4(Bits(c, 20, 4)), From4(Bits(c, 16, 4)), Bits(c, 28, 3) << 1};
  return out;
}

/// Blocks are stored along a Z curve over the largest square, y in the lower bit; the longer side's
/// remaining bits follow on top.
std::size_t BlockIndex(unsigned x, unsigned y, unsigned across, unsigned down) {
  std::size_t index = 0;
  int shift = 0;
  const unsigned square = std::min(across, down);
  for (unsigned bit = 1; bit < square; bit <<= 1, shift += 2) {
    if ((y & bit) != 0) index |= std::size_t{1} << shift;
    if ((x & bit) != 0) index |= std::size_t{2} << shift;
  }
  return index | static_cast<std::size_t>((across > down ? x : y) / square) << shift;
}

class Image {
 public:
  Image(const std::uint8_t* data, unsigned width, unsigned height, bool two_bit)
      : two_bit_(two_bit), block_width_(two_bit ? 8 : 4), across_(width / block_width_), down_(height / 4),
        blocks_(std::size_t{across_} * down_) {
    for (unsigned y = 0; y < down_; ++y) {
      for (unsigned x = 0; x < across_; ++x) {
        blocks_[std::size_t{y} * across_ + x] = ReadBlock(data + BlockIndex(x, y, across_, down_) * 8);
      }
    }
  }

  void Pixel(unsigned x, unsigned y, std::uint8_t* out) const {
    bool clear = false;
    const int weight = Weight(x, y, &clear);
    // The four blocks whose centres surround this pixel, and how far it is between them.
    const unsigned left = x + across_ * block_width_ - block_width_ / 2, top = y + down_ * 4 - 2;
    const int fx = static_cast<int>(left % block_width_), fy = static_cast<int>(top % 4);
    const unsigned bx = left / block_width_, by = top / 4;
    const Block* corner[4] = {&At(bx, by), &At(bx + 1, by), &At(bx, by + 1), &At(bx + 1, by + 1)};
    const int w = static_cast<int>(block_width_);
    const int share[4] = {(w - fx) * (4 - fy), fx * (4 - fy), (w - fx) * fy, fx * fy};
    for (int c = 0; c < 4; ++c) {
      int a = 0, b = 0;
      for (int i = 0; i < 4; ++i) {
        a += corner[i]->a[c] * share[i];
        b += corner[i]->b[c] * share[i];
      }
      out[c] = static_cast<std::uint8_t>((Widen(a, c == 3) * (8 - weight) + Widen(b, c == 3) * weight) / 8);
    }
    if (clear) out[3] = 0;
  }

 private:
  const Block& At(unsigned bx, unsigned by) const {
    return blocks_[std::size_t{by % down_} * across_ + bx % across_];
  }

  /// A sum of 16 (or 32, for the wide blocks) 5-bit colours or 4-bit alphas, as 8 bits.
  int Widen(int sum, bool alpha) const {
    if (two_bit_) sum >>= 1;
    return alpha ? sum + (sum >> 4) : (sum >> 1) + (sum >> 6);
  }

  int Weight(unsigned x, unsigned y, bool* clear) const {
    const Block& block = At(x / block_width_, y / 4);
    const int px = static_cast<int>(x % block_width_), py = static_cast<int>(y % 4);
    if (!two_bit_) {
      const int v = Bits(block.weights, (py * 4 + px) * 2, 2);
      if (!block.alternate) return kWeight[v];
      *clear = v == 2;  // punch-through: half way between the colours, and transparent
      return v == 0 ? 0 : v == 3 ? 8 : 4;
    }
    if (!block.alternate || ((px ^ py) & 1) == 0) return Stored(x, y);
    // The other half of the chequerboard is averaged from its neighbours. Bit 0 says one direction only,
    // and then bit 20 says which.
    const unsigned width = across_ * 8, height = down_ * 4;
    const auto sides = [&] { return Stored((x + width - 1) % width, y) + Stored((x + 1) % width, y); };
    const auto ends = [&] { return Stored(x, (y + height - 1) % height) + Stored(x, (y + 1) % height); };
    if ((block.weights & 1) == 0) return (sides() + ends() + 2) / 4;
    return ((Bits(block.weights, 20, 1) != 0 ? ends() : sides()) + 1) / 2;
  }

  /// A weight written in a wide block itself.
  int Stored(unsigned x, unsigned y) const {
    const Block& block = At(x / 8, y / 4);
    const int px = static_cast<int>(x % 8), py = static_cast<int>(y % 4);
    if (!block.alternate) return Bits(block.weights, py * 8 + px, 1) * 8;
    const int at = (py * 4 + px / 2) * 2;
    // Two weights lend their low bit to the direction flags and repeat their high bit instead.
    if (at == 0 || (at == 20 && (block.weights & 1) != 0)) return Bits(block.weights, at + 1, 1) * 8;
    return kWeight[Bits(block.weights, at, 2)];
  }

  bool two_bit_;
  unsigned block_width_, across_, down_;
  std::vector<Block> blocks_;
};

}  // namespace

bool DecodePvrtc(const void* data, std::size_t size, int width, int height, bool two_bit,
                 bool has_alpha, std::vector<std::uint8_t>& out) {
  out.clear();
  const auto usable = [](int v) { return v > 0 && v <= 16384 && (v & (v - 1)) == 0; };
  if (data == nullptr || !usable(width) || !usable(height)) return false;
  // The smallest stored image is two blocks by two; smaller mip levels are its corner.
  const auto stored_width = static_cast<unsigned>(std::max(width, two_bit ? 16 : 8));
  const auto stored_height = static_cast<unsigned>(std::max(height, 8));
  if (size != std::size_t{stored_width} * stored_height / (two_bit ? 4 : 2)) return false;

  const Image image(static_cast<const std::uint8_t*>(data), stored_width, stored_height, two_bit);
  out.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
  std::uint8_t* to = out.data();
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x, to += 4) {
      image.Pixel(static_cast<unsigned>(x), static_cast<unsigned>(y), to);
      if (!has_alpha) to[3] = 255;
    }
  }
  return true;
}

}  // namespace rb::gfx
