// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// An APK's entries as a byte stream: what the iOS `AAsset*` thunks read through. `ApkArchive` is the
// archive (one per APK); `ApkFile` is one open entry with its own cursor (many may be open at once, as a
// game's asset layer expects).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "rb/loader/zip.h"

namespace rb::loader {

class ApkFile {
 public:
  // The archive bytes are immutable for the lifetime of this handle, independent of its cursor.
  [[nodiscard]] std::span<const std::uint8_t> Bytes() const { return bytes_; }
  [[nodiscard]] std::int64_t Length() const { return static_cast<std::int64_t>(bytes_.size()); }
  /// Where the entry lies in the APK when it is stored there uncompressed: what a descriptor to it needs.
  [[nodiscard]] std::optional<std::uint64_t> StoredOffset() const { return stored_offset_; }
  [[nodiscard]] std::int64_t Position() const {
    std::lock_guard<std::mutex> lk(mu_);
    return pos_;
  }
  /// Up to `n` bytes from the cursor; 0 at the end. The cursor advances by what was copied.
  std::int64_t Read(void* dst, std::int64_t n);
  /// Copies at most `n` bytes through a checked destination. On refusal returns -1 and preserves the cursor.
  std::int64_t ReadTo(std::int64_t n, const std::function<bool(std::span<const std::uint8_t>)>& copy);
  /// SEEK_SET (0), SEEK_CUR (1), SEEK_END (2); returns the new position, or -1 for a bad `whence` or a
  /// negative resulting offset. Seeking past the end is legal; the next read is 0.
  std::int64_t Seek(std::int64_t off, int whence);

 private:
  friend class ApkArchive;
  ApkFile(std::vector<std::uint8_t> bytes, std::optional<std::uint64_t> stored_offset)
      : bytes_(std::move(bytes)), stored_offset_(stored_offset) {}
  std::vector<std::uint8_t> bytes_;
  std::optional<std::uint64_t> stored_offset_;
  /// The cursor is per handle in bionic, and a title that shares one handle across loader threads still
  /// expects each Read/Seek to be a whole operation: Blocky reads its 31 MB archive from several guest
  /// threads, and an unsynchronised cursor let one thread read at another s position.
  mutable std::mutex mu_;
  std::int64_t pos_ = 0;
};

class ApkArchive {
 public:
  /// The APK at `path`. nullopt with `why` when it is not a zip this reader reads.
  static std::unique_ptr<ApkArchive> Open(const std::string& path, std::string* why);
  /// An archive already in memory (a test fixture, or an APK the shell imported).
  static std::unique_ptr<ApkArchive> OpenMemory(std::vector<std::uint8_t> bytes, std::string* why);

  bool Has(const std::string& name) const { return zip_->Has(name); }
  const std::vector<std::string>& Names() const { return zip_->Names(); }
  /// An entry's uncompressed size, nullopt when absent (choosing the largest library, for one).
  std::optional<std::uint32_t> EntrySize(const std::string& name) const { return zip_->UncompressedSize(name); }
  /// A read-only view that does not keep a cursor of its own.
  std::optional<std::vector<std::uint8_t>> Read(const std::string& name, std::string* why) {
    return zip_->Read(name, why);
  }
  /// One entry's bytes and a cursor of its own. nullptr with `why` when the entry is absent or damaged.
  std::unique_ptr<ApkFile> OpenFile(const std::string& name, std::string* why);

 private:
  ApkArchive() = default;
  std::unique_ptr<ZipReader> zip_;
};

}  // namespace rb::loader
