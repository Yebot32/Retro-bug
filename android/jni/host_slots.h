// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The host slots a guest process needs whatever app it runs: the dynamic-linker interface (`dlopen` and
// friends, which on a device live in the linker) and liblog. Shared by the launcher's `Inspect` and the
// in-app runtime (`runtime_boot.cpp`), so both answer libc's own constructors (netd's `dlopen`) and a
// game's log calls the same way. The thunk set (M4: EGL, GLES 1/2, libandroid, OpenSL ES, jnigraphics; slots
// 1024..4095) is opt-in: the in-app runtime turns it on (`enable_thunks`); the launcher keeps its own GL slots.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "rb/abi/thunk.h"
#include "rb/runtime/guest_process.h"

namespace rb::launcher {

/// A guest NUL-terminated string for diagnostic reports, bounded (256 bytes) and refusal-free: an
/// unreadable or absurd address yields the empty string.
std::string GuestStringOrEmpty(const mem::GuestMemory& mem, std::uint32_t at);

class HostSlots {
 public:
  /// Above bionic's JNI table and the launcher's GL window (256..319), below `AbiContext::kMaxSlots`.
  static constexpr std::uint32_t kDlSlotBase = 320u;
  static constexpr std::size_t kDlSlots = 16;
  static constexpr std::uint32_t kLogSlotBase = 336u;
  static constexpr std::size_t kLogMax = 300;
  /// The thunk window (opt-in, `enable_thunks`): one slot per imported name, given on first sight.
  static constexpr std::uint32_t kThunkSlotBase = 1024u;
  static constexpr std::size_t kThunkSlots = abi::AbiContext::kMaxSlots - kThunkSlotBase;
  /// What dlopen("libnetd_client.so") answers with the thunks on (a stand-in only dlsym understands).
  static constexpr std::uint32_t kNetdHandle = 0xC0DE0001u;

  struct ThunkCall {
    explicit ThunkCall(const std::string& symbol) : name(symbol) {}
    std::string name;
    std::atomic<std::uint64_t> calls{0};
    std::atomic<std::uint64_t> ns{0};  ///< wall time inside the handler (v0.1.4 perf diagnostics)
    std::string refused;  ///< why the first refused call was refused; empty while every call was forwarded
    unsigned refusals = 0;
  };
  /// A hand-written thunk: reads its arguments from the guest state, does the call, writes r0 (r1). False with
  /// `why` when it could not be done (the guest then gets 0 and the name is reported once).
  using Special = std::function<bool(exec::MachineState& s, std::string* why)>;

  struct DlCall {
    std::string name;
    unsigned calls = 0;
    std::string last_path;
    unsigned answered = 0;  ///< dl_unwind_find_exidx: calls whose pc a loaded module's index covered
  };
  struct LogLine {
    int prio = 0;
    std::string tag, text;
  };

  /// Binds every slot on `p`'s bridge now. `target_sdk` is what
  /// `android_get_application_target_sdk_version` answers. `live_log`, when set, also receives each guest
  /// log line as it is written ("<P>/<tag>: <text>").
  HostSlots(runtime::GuestProcess& p, int target_sdk, std::function<void(const std::string&)> live_log = {});
  HostSlots(const HostSlots&) = delete;
  HostSlots& operator=(const HostSlots&) = delete;

  /// The slot address for `name` when it is one of this set, nullopt otherwise. With thunks on, a name with a
  /// table entry (thunks.h) or a registered special gets the next thunk slot on first sight; others stay
  /// unanswered (trapped, faulting by name). Also what `eglGetProcAddress` answers from.
  std::optional<std::uint32_t> Resolve(const std::string& name);
  std::vector<loader::Symbol> LegacyExports(const std::string& library);

  /// The runtime's answer to a guest dlopen/android_dlopen_ext of `path`: a handle (non-zero) for a library it can
  /// provide — the game's own, in assets/rb32/, loaded with its DT_NEEDED and constructed — or 0 with `why` set.
  using DlopenHook = std::function<std::uint32_t(const std::string& path, std::string* why)>;
  /// The runtime's answer to a guest dlsym on a handle the hook gave out (or RTLD_DEFAULT): a code address, or nullopt.
  using DlsymHook = std::function<std::optional<std::uint32_t>(std::uint32_t handle, const std::string& name)>;
  /// Installed once the runtime can load libraries (after the scope booted). Called with the GGL held.
  void SetDlHooks(DlopenHook open, DlsymHook sym) {
    dlopen_hook_ = std::move(open);
    dlsym_hook_ = std::move(sym);
  }

  /// Turns the thunk set on. Each bound call goes to this device's library on the calling thread (GL/EGL: the
  /// game's own GLSurfaceView made its context current there). A call that cannot be forwarded returns 0 and is
  /// named (live log, once per name, and in `ReportThunks`).
  void enable_thunks();
  /// Registers a hand-written thunk for `name` (before the guest's libraries are loaded). Wins over a table entry.
  void AddSpecial(const std::string& name, Special fn) { specials_[name] = std::move(fn); }
  /// Another source of answers, asked (in the order added) for a name with no special and no table entry while the
  /// thunks are on: a module whose names are not a flat list (OpenSL ES: `slCreateEngine` and the `SL_IID_*` data
  /// imports, which answer a guest data address, not a slot). It may bind slots itself (`AddSpecial` + `Resolve`).
  using Resolver = std::function<std::optional<std::uint32_t>(const std::string& name)>;
  void AddResolver(Resolver r) { resolvers_.push_back(std::move(r)); }
  /// Host pointers the guest holds (EGL objects, AAsset*, OpenSL objects, ...), shared by every thunk.
  abi::HandleTable& handles() { return handles_; }
  runtime::GuestProcess& process() { return p_; }
  void Live(const std::string& line) const { if (live_log_) live_log_(line); }
  /// Interns the host string in guest memory and returns its guest
  /// address, 0 when no guest memory is left. Called with the GGL held.
  std::uint32_t GuestString(std::string_view text);

  const std::vector<DlCall>& dl_calls() const { return dl_calls_; }
  /// How often the thunk for `name` has been called, 0 if it has none: safe from any thread (the overlay's readout).
  std::uint64_t CallsOf(const std::string& name);
  /// Every bound thunk's cumulative call count (name, calls), for the runtime's 10 s diagnostics line.
  std::vector<std::pair<std::string, std::uint64_t>> CallCounts();
  /// Every bound thunk's cumulative (name, calls, handler nanoseconds), for ranking thunks by time.
  std::vector<std::tuple<std::string, std::uint64_t, std::uint64_t>> CallTimes();
  std::uint64_t SuccessfulSwaps() const { return successful_swaps_.load(std::memory_order_relaxed); }
  /// Formats and resets the swap-gap histogram (monitor thread only, via frame_stats).
  std::string SwapGapReport();
  /// glMapBufferRange split (v0.1.4 diagnostics): handler nanoseconds spent in the driver call vs in
  /// staging the guest shadow (MapFree/Map/Write). Deltas over the monitor window separate driver cost
  /// from guest-memory cost.
  std::pair<std::uint64_t, std::uint64_t> MapBufferSplitNs() const {
    return {map_driver_ns_.load(std::memory_order_relaxed), map_stage_ns_.load(std::memory_order_relaxed)};
  }
  void ReportThunks(const std::function<void(const std::string&)>& say) const;
  const std::vector<LogLine>& log() const { return log_; }
  unsigned log_dropped() const { return log_dropped_; }

  /// The `dl:` block (what each name answers and which were called) and the `guest log:` block, one
  /// report line per call of `say`. `trap` is the unresolved-import address the report names.
  void ReportDl(const std::function<void(const std::string&)>& say, std::uint32_t trap) const;
  void ReportLog(const std::function<void(const std::string&)>& say) const;

 private:
  DlopenHook dlopen_hook_;
  DlsymHook dlsym_hook_;
  runtime::GuestProcess& p_;
  int target_sdk_;
  std::function<void(const std::string&)> live_log_;
  std::vector<DlCall> dl_calls_;
  std::vector<LogLine> log_;
  unsigned log_dropped_ = 0;
  bool thunks_on_ = false;
  abi::HandleTable handles_;
  std::map<std::string, Special> specials_;
  std::vector<Resolver> resolvers_;
  std::deque<ThunkCall> thunk_calls_;  ///< a deque: a running thunk holds a reference while eglGetProcAddress or
                                      ///< dlsym may add another
  std::map<std::string, std::size_t> thunk_indices_;
  std::map<std::string, std::uint32_t, std::less<>> guest_strings_;
  std::uint32_t string_page_next_ = 0;
  std::size_t string_page_left_ = 0;
  std::atomic<std::uint64_t> successful_swaps_{0};
  std::atomic<std::uint64_t> map_driver_ns_{0};
  std::atomic<std::uint64_t> map_stage_ns_{0};
  /// Swap pacing (v0.1.4 diagnostics): inter-successful-swap gaps bucketed by milliseconds
  /// (<12, <20, <33, <50, <100, >=100) plus the worst gap, since the last `SwapGapReport()` reset.
  std::array<std::atomic<std::uint64_t>, 6> swap_gap_buckets_{};
  std::atomic<std::uint64_t> swap_gap_max_ns_{0};
  std::atomic<std::uint64_t> last_swap_ns_{0};  ///< steady_clock epoch ns of the last successful swap
  mutable std::mutex counters_mu_;  ///< leaf: registry insertions and refusal details
};

}  // namespace rb::launcher
