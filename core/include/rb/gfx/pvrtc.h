// Adapted from Armbat 778ad69, Copyright 2026 dima-xd (Apache-2.0).
// RetroBug changes: namespace, include path and input bounds.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rb::gfx {

// Decodes PVRTC 2bpp or 4bpp into tightly packed top-down RGBA8888. RGB formats
// pass has_alpha = false so the alpha channel is forced opaque. Dimensions are
// validated against the compressed size and the PVRTC power-of-two rules; on
// any invalid input returns false and leaves `out` empty.
bool DecodePvrtc(const void* data, std::size_t size, int width, int height, bool two_bit,
                 bool has_alpha, std::vector<std::uint8_t>& out);

}  // namespace rb::gfx
