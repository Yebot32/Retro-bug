// glCompressedTex(Sub)Image2D for guests: ETC1 is decoded to RGBA when the current GPU lacks it. Everything else reaches the driver as the guest sent it.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "rb/exec/interp.h"
#include "rb/gfx/texture_decode.h"
#include "rb/mem/guest_memory.h"

namespace rb::gfx {

/// `resolve(name)` returns the host GL entry point. `sub_image` selects glCompressedTexSubImage2D.
template <class Resolve>
bool CompressedUpload(bool sub_image, exec::MachineState& s, const mem::GuestMemory& memory, Resolve resolve,
                      std::string* why) {
  constexpr unsigned kEtc1 = 0x8D64;
  constexpr unsigned kVersion = 0x1F02, kExtensions = 0x1F03, kRgba = 0x1908, kUnsignedByte = 0x1401;
  constexpr unsigned kAlignment = 0x0CF5, kRowLength = 0x0CF2, kSkipRows = 0x0CF3, kSkipPixels = 0x0CF4;
  constexpr unsigned kUnpackBinding = 0x88EF;
  constexpr std::uint32_t kMaxBytes = 64u << 20;
  constexpr int kMaxSide = 8192;

  using GetString = const unsigned char* (*)(unsigned);
  using GetInteger = void (*)(unsigned, int*);
  using PixelStore = void (*)(unsigned, int);
  using Image = void (*)(unsigned, int, unsigned, int, int, int, int, const void*);
  using SubImage = void (*)(unsigned, int, int, int, int, int, unsigned, int, const void*);
  using Plain = void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);

  const auto get_string = reinterpret_cast<GetString>(resolve("glGetString"));
  const auto get_integer = reinterpret_cast<GetInteger>(resolve("glGetIntegerv"));
  const auto pixel_store = reinterpret_cast<PixelStore>(resolve("glPixelStorei"));
  void* const compressed = resolve(sub_image ? "glCompressedTexSubImage2D" : "glCompressedTexImage2D");
  void* const plain = resolve(sub_image ? "glTexSubImage2D" : "glTexImage2D");
  if (!get_string || !get_integer || !pixel_store || !compressed || !plain) {
    *why = "compressed texture upload: a GL entry point is missing";
    return false;
  }

  // AAPCS32: r0–r3, then the guest stack. image: (target, level, format, width | height, border, size, data);
  // sub image: (target, level, x, y | width, height, format, size, data).
  std::uint32_t tail[5] = {};
  if (!memory.Read(s.r[13], tail, (sub_image ? 5 : 4) * sizeof tail[0])) {
    *why = "compressed texture upload arguments are not readable guest memory";
    return false;
  }
  const unsigned target = s.r[0];
  const int level = static_cast<int>(s.r[1]);
  const unsigned format = sub_image ? tail[2] : s.r[2];
  const int width = static_cast<int>(sub_image ? tail[0] : s.r[3]);
  const int height = static_cast<int>(sub_image ? tail[1] : tail[0]);
  const std::uint32_t size = tail[sub_image ? 3 : 2], address = tail[sub_image ? 4 : 3];

  const char* version = reinterpret_cast<const char*>(get_string(kVersion));
  const bool es3 = version != nullptr && std::strncmp(version, "OpenGL ES 3", 11) == 0;
  int unpack_buffer = 0;
  if (es3) get_integer(kUnpackBinding, &unpack_buffer);

  thread_local std::vector<std::uint8_t> staging;
  const void* data = nullptr;
  if (unpack_buffer != 0) {
    data = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address));
  } else if (address != 0 && size != 0) {
    if (size > kMaxBytes) {
      *why = "compressed texture upload: " + std::to_string(size) + " bytes is absurd";
      return false;
    }
    staging.resize(size);
    if (!memory.Read(address, staging.data(), size)) {
      *why = "compressed texture upload: data is not readable guest memory";
      return false;
    }
    data = staging.data();
  }

  const bool etc1 = format == kEtc1;
  if (etc1 && unpack_buffer == 0 && width > 0 && height > 0 && width <= kMaxSide && height <= kMaxSide) {
    const char* extensions = reinterpret_cast<const char*>(get_string(kExtensions));
    if (extensions == nullptr || std::strstr(extensions, "GL_OES_compressed_ETC1_RGB8_texture") == nullptr) {
      std::vector<std::uint8_t> rgba;
      const bool decoded = data != nullptr && DecodeEtc1(data, size, width, height, rgba);
      // A null pointer allocates storage a later sub image fills; bad data falls through to the driver's error.
      if (decoded || (address == 0 && !sub_image)) {
        const unsigned names[4] = {kAlignment, kRowLength, kSkipRows, kSkipPixels};
        const int wanted[4] = {4, 0, 0, 0};
        int saved[4] = {4, 0, 0, 0};
        for (int i = 0; i < (es3 ? 4 : 1); ++i) {
          get_integer(names[i], &saved[i]);
          pixel_store(names[i], wanted[i]);
        }
        const void* pixels = decoded ? rgba.data() : nullptr;
        if (sub_image) {
          reinterpret_cast<Plain>(plain)(target, level, static_cast<int>(s.r[2]), static_cast<int>(s.r[3]), width,
                                         height, kRgba, kUnsignedByte, pixels);
        } else {
          reinterpret_cast<Plain>(plain)(target, level, static_cast<int>(kRgba), width, height,
                                         static_cast<int>(tail[1]), kRgba, kUnsignedByte, pixels);
        }
        for (int i = 0; i < (es3 ? 4 : 1); ++i) pixel_store(names[i], saved[i]);
        return true;
      }
    }
  }

  if (sub_image) {
    reinterpret_cast<SubImage>(compressed)(target, level, static_cast<int>(s.r[2]), static_cast<int>(s.r[3]), width,
                                           height, format, static_cast<int>(size), data);
  } else {
    reinterpret_cast<Image>(compressed)(target, level, format, width, height, static_cast<int>(tail[1]),
                                        static_cast<int>(size), data);
  }
  return true;
}

}  // namespace rb::gfx
