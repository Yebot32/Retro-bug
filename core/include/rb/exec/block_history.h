/*
 * RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
 *
 * Which guest blocks Tier J translated in earlier runs, kept in a file, so this run can translate them
 * before the game first needs them.
 *
 * A record is only an offer: it is used when the bytes at its address are still the ones that were
 * translated. Blocks are grouped by 16 KiB of guest address, and a group is queued when the game
 * translates something in it on demand — which is what says that code is loaded now.
 */
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "rb/mem/guest_memory.h"

namespace rb::exec {

class BlockHistory {
 public:
  BlockHistory(const mem::GuestMemory& memory, const std::string& path);
  ~BlockHistory();
  BlockHistory(const BlockHistory&) = delete;
  BlockHistory& operator=(const BlockHistory&) = delete;

  /// The game translated [start, end) on demand: remember it, and queue its neighbours.
  void Translated(std::uint64_t descriptor, std::uint32_t start, std::uint32_t end);

  /// Something is queued and the rate limit allows spending time on it now.
  [[nodiscard]] bool Due();
  /// Hands queued descriptors whose bytes still match to `emit` for a few milliseconds at most.
  /// Returns how many were handed over.
  std::size_t Drain(const std::function<void(std::uint64_t)>& emit);

 private:
  struct Record {
    std::uint64_t descriptor;
    std::uint32_t start;
    std::uint16_t length;
    std::uint16_t misses;  ///< in memory only; zero in the file
    std::uint64_t hash;
  };
  static_assert(sizeof(Record) == 24);

  [[nodiscard]] bool Hash(std::uint32_t start, std::size_t length, std::uint64_t* out) const;
  [[nodiscard]] static std::uint64_t Key(const Record& r) { return r.descriptor * 0x9e3779b97f4a7c15ull ^ r.hash; }

  const mem::GuestMemory& memory_;
  std::FILE* file_ = nullptr;
  std::size_t unflushed_ = 0;
  std::unordered_set<std::uint64_t> known_;  ///< keys already in the file
  std::unordered_set<std::uint64_t> done_;   ///< descriptors translated in this run
  std::unordered_map<std::uint32_t, std::vector<Record>> groups_;
  std::deque<Record> queue_;
  std::chrono::steady_clock::time_point window_{};
  std::chrono::steady_clock::duration spent_{};
};

}  // namespace rb::exec
