/* RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0 */
#include "rb/exec/block_history.h"

#include <unistd.h>

#include <algorithm>
#include <cstring>

namespace rb::exec {
namespace {

constexpr char kMagic[8] = {'R', 'B', 'B', 'L', 'K', 'S', '0', '1'};
constexpr std::size_t kMaxRecords = 300'000;  // 7 MB; past this the file starts over
constexpr std::size_t kMaxBlockBytes = 4096;
constexpr unsigned kGroupShift = 14;
constexpr unsigned kMaxMisses = 4;
constexpr auto kSlice = std::chrono::milliseconds(2);
constexpr auto kWindow = std::chrono::milliseconds(16);
constexpr auto kPerWindow = std::chrono::milliseconds(4);

}  // namespace

BlockHistory::BlockHistory(const mem::GuestMemory& memory, const std::string& path) : memory_{memory} {
  std::size_t records = 0;
  if (std::FILE* in = std::fopen(path.c_str(), "rb")) {
    char magic[sizeof kMagic];
    if (std::fread(magic, 1, sizeof magic, in) == sizeof magic && std::memcmp(magic, kMagic, sizeof magic) == 0) {
      Record r{};
      while (records < kMaxRecords && std::fread(&r, sizeof r, 1, in) == 1) {
        ++records;
        r.misses = 0;
        if (r.length == 0 || r.length > kMaxBlockBytes || !known_.insert(Key(r)).second) continue;
        groups_[r.start >> kGroupShift].push_back(r);
      }
    }
    std::fclose(in);
  }
  if (records != 0 && records < kMaxRecords) {
    // Cut off a record the last process was killed while writing, so the next ones stay aligned.
    if (::truncate(path.c_str(), static_cast<off_t>(sizeof kMagic + records * sizeof(Record))) == 0) {
      file_ = std::fopen(path.c_str(), "ab");
    }
  } else if ((file_ = std::fopen(path.c_str(), "wb")) != nullptr) {
    std::fwrite(kMagic, 1, sizeof kMagic, file_);
    std::fflush(file_);
  }
}

BlockHistory::~BlockHistory() {
  if (file_ != nullptr) std::fclose(file_);
}

bool BlockHistory::Hash(std::uint32_t start, std::size_t length, std::uint64_t* out) const {
  std::uint8_t bytes[kMaxBlockBytes];
  if (!memory_.Read(start, bytes, length)) return false;
  std::uint64_t h = 0xcbf29ce484222325ull;
  for (std::size_t i = 0; i < length; ++i) h = (h ^ bytes[i]) * 0x100000001b3ull;
  *out = h;
  return true;
}

void BlockHistory::Translated(std::uint64_t descriptor, std::uint32_t start, std::uint32_t end) {
  done_.insert(descriptor);
  if (end <= start || end - start > kMaxBlockBytes) return;

  const auto group = groups_.find(start >> kGroupShift);
  if (group != groups_.end()) {
    for (const Record& r : group->second) queue_.push_back(r);
    groups_.erase(group);
  }

  Record r{descriptor, start, static_cast<std::uint16_t>(end - start), 0, 0};
  if (file_ == nullptr || !Hash(start, r.length, &r.hash) || !known_.insert(Key(r)).second) return;
  std::fwrite(&r, sizeof r, 1, file_);
  // A game is killed, not closed, so keep little in the buffer.
  if (++unflushed_ >= 64) {
    std::fflush(file_);
    unflushed_ = 0;
  }
}

bool BlockHistory::Due() {
  if (queue_.empty()) {
    if (unflushed_ != 0 && file_ != nullptr) {
      std::fflush(file_);
      unflushed_ = 0;
    }
    return false;
  }
  const auto now = std::chrono::steady_clock::now();
  if (now - window_ >= kWindow) {
    window_ = now;
    spent_ = {};
  }
  return spent_ < kPerWindow;
}

std::size_t BlockHistory::Drain(const std::function<void(std::uint64_t)>& emit) {
  const auto begin = std::chrono::steady_clock::now();
  std::size_t emitted = 0;
  while (!queue_.empty() && std::chrono::steady_clock::now() - begin < kSlice) {
    Record r = queue_.front();
    queue_.pop_front();
    if (done_.count(r.descriptor) != 0) continue;
    std::uint64_t hash = 0;
    if (!Hash(r.start, r.length, &hash) || hash != r.hash) {
      // Not loaded yet, or different code. Offer it again when the group is next entered, a few times.
      if (++r.misses < kMaxMisses) groups_[r.start >> kGroupShift].push_back(r);
      continue;
    }
    done_.insert(r.descriptor);
    emit(r.descriptor);
    ++emitted;
  }
  spent_ += std::chrono::steady_clock::now() - begin;
  return emitted;
}

}  // namespace rb::exec
