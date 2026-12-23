// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "rb/mem/guest_memory.h"

namespace rb::gfx {
// A32 passes pointers packed four bytes apart, even on a 64-bit host.
// Read the full table first, then copy each name without crossing an unreadable page.
template<class Memory>
bool ProgramNames(Memory& mem, unsigned program, std::uint32_t count, std::uint32_t table,
                  std::uint32_t last, bool indices, void* driver, std::string* why) {
  const auto fail = [&](const char* reason) {
    *why = std::string(indices ? "glGetUniformIndices: " : "glTransformFeedbackVaryings: ") + reason;
    return false;
  };
  if (!driver) return fail("driver entry point unavailable");
  if (count > 4096) return fail("invalid name count");
  const auto bytes = count * sizeof(std::uint32_t);
  std::vector<std::uint32_t> addresses(count);
  if (count && (!table || std::uint64_t(table) + bytes > mem.window_bytes() ||
                !mem.Read(table, addresses.data(), bytes))) return fail("unreadable name table");
  std::vector<std::string> names(count);
  std::vector<const char*> strings(count);
  std::array<char, 4096> chunk;
  for (std::size_t i = 0; i < count; ++i) {
    std::uint64_t pos = addresses[i];
    for (;;) {
      if (!pos || pos >= mem.window_bytes()) return fail("invalid name address");
      const auto n = std::min<std::size_t>(mem::kGuestPage - pos % mem::kGuestPage, chunk.size() - names[i].size());
      if (!n || !mem.Read(static_cast<std::uint32_t>(pos), chunk.data(), n))
        return fail("unreadable or unterminated name");
      const auto end = std::find(chunk.begin(), chunk.begin() + n, '\0');
      names[i].append(chunk.begin(), end);
      if (end != chunk.begin() + n) break;
      pos += n;
    }
    strings[i] = names[i].c_str();
  }
  if (!indices) {
    using Fn = void (*)(unsigned, int, const char* const*, unsigned);
    reinterpret_cast<Fn>(driver)(program, static_cast<int>(count), strings.data(), last);
    return true;
  }
  using Fn = void (*)(unsigned, int, const char* const*, unsigned*);
  std::vector<unsigned> out(count);
  if (count) {
    const std::uint64_t end = std::uint64_t(last) + bytes;
    if (!last || end > mem.window_bytes()) return fail("invalid index array");
    for (std::uint64_t p = last; p < end; p += mem::kGuestPage - p % mem::kGuestPage) {
      if (!(mem.ProtAt(static_cast<std::uint32_t>(p)) & mem::kWrite)) return fail("indices not writable");
    }
    // An invalid program can leave the driver's output untouched.
    if (!mem.Read(last, out.data(), bytes)) return fail("unreadable index array");
  }
  reinterpret_cast<Fn>(driver)(program, static_cast<int>(count), strings.data(), out.data());
  if (count && !mem.Write(last, out.data(), bytes)) return fail("indices not writable");
  return true;
}
}  // namespace rb::gfx
