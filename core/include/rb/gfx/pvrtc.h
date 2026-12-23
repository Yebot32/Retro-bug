/*
 * RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
 *
 * PVRTC1 textures in software, for GPUs that cannot sample them.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rb::gfx {

/// Decodes a PVRTC1 image into tightly packed RGBA8888, first stored row first. Without `has_alpha` every
/// pixel is opaque. False, with `out` empty, when the size is not a power of two or `size` does not match it.
bool DecodePvrtc(const void* data, std::size_t size, int width, int height, bool two_bit,
                 bool has_alpha, std::vector<std::uint8_t>& out);

}  // namespace rb::gfx
