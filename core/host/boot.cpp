// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// `rb::host::Boot` — the in-process boot, platform-free. See rb/host/boot.h. The code is the Android
// runtime's (`android/jni/runtime_boot.cpp`) with the Java implementation, host import answers, platform
// services and reporting moved behind `BootConfig` callbacks.

#include "rb/host/boot.h"

#include <dirent.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <tuple>
#include <utility>

#include "rb/abi/jni_forward.h"
#include "rb/exec/jit.h"
#include "rb/exec/trace.h"
#include "rb/loader/zip.h"
#include "rb/runtime/ggl.h"
#include "rb/runtime/guest_thread.h"
#include "rb/runtime/inbound.h"

namespace rb::host {

namespace {

using rb::runtime::GuestProcess;

constexpr std::uint32_t kDlModuleBase = 0xC0D00000u;  ///< | index: a library a guest dlopen loaded
constexpr std::uint32_t kDlGlobal = 0xC0D8FFFFu;      ///< dlopen(NULL) / a system library: search everything
constexpr std::uint32_t kRtldDefault = 0xFFFFFFFFu;   ///< bionic LP32 RTLD_DEFAULT
constexpr std::uint32_t kRtldNext = 0xFFFFFFFEu;      ///< bionic LP32 RTLD_NEXT

// Android 4.x LP32 soinfo fields read by the old Mono linker, including its SysV hash table.
struct LegacyLinkerRecord {
  char name[128];
  std::uint32_t phdr, phnum, entry, base, size, unused, dynamic, unused2, unused3, next, flags;
  std::uint32_t strtab, symtab, nbucket, nchain, bucket, chain;
  std::uint32_t remaining[40];
};
static_assert(offsetof(LegacyLinkerRecord, strtab) == 0xac);
static_assert(offsetof(LegacyLinkerRecord, chain) == 0xc0);

struct LegacyDynamicSymbol {
  std::uint32_t name, value, size;
  std::uint8_t info, other;
  std::uint16_t section;
};
static_assert(sizeof(LegacyDynamicSymbol) == 16);

std::uint32_t ElfHash(const std::string& name) {
  std::uint32_t hash = 0;
  for (unsigned char ch : name) {
    hash = (hash << 4) + ch;
    hash ^= (hash & 0xf0000000u) >> 24;
    hash &= 0x0fffffffu;
  }
  return hash;
}

std::string Hex(std::uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "0x%x", v);
  return buf;
}

}  // namespace

Boot::Boot(BootConfig config) : cfg_(std::move(config)) {}

Boot::~Boot() {
  StopMonitor();
  if (proc_) proc_->Quiesce();
  // The trace is a diagnostic; flushing it here covers the normal return path. The recorder also
  // registers an atexit hook, so a process that leaves through exit() still gets its last buffer.
  rb::exec::trace::Stop();
  inbound_.reset();
  jni_.reset();
  java_.reset();
  proc_.reset();
}

void Boot::Live(const std::string& line) {
  if (cfg_.log) cfg_.log(line);
  std::lock_guard<std::mutex> lk(report_mu_);
  if (report_ != nullptr) {
    *report_ += line;
    *report_ += '\n';
  }
}

void Boot::Say(const std::string& line) { Live(line); }

void* Boot::BindNative(rb::exec::GuestAddr fn, const std::string& name, const std::string& sig, std::string* err) {
  const std::string shorty = rb::runtime::ShortyOf(sig);
  if (shorty.empty()) {
    if (err != nullptr) *err = "'" + sig + "' is not a JNI method signature";
    return nullptr;
  }
  if (!inbound_) {
    if (err != nullptr) *err = "the JNI bridge is not up";
    return nullptr;
  }
  rb::runtime::InboundTarget target{fn, shorty, name + sig};
  {
    std::lock_guard<std::mutex> lk(native_mu_);
    native_targets_[name + sig] = target;
  }
  return inbound_->BindPool(target, err);
}

std::uint64_t Boot::CallNative(const std::string& name_sig, std::uintptr_t cls,
                               const std::vector<std::uint64_t>& args, std::string* err) {
  rb::runtime::InboundTarget target;
  {
    std::lock_guard<std::mutex> lk(native_mu_);
    const auto it = native_targets_.find(name_sig);
    if (it == native_targets_.end()) {
      if (err != nullptr) *err = "no native of that name and signature was registered by the guest";
      return 0;
    }
    target = it->second;
  }
  if (!inbound_) {
    if (err != nullptr) *err = "the JNI bridge is not up";
    return 0;
  }
  // AAPCS64: env, this/class and six integer/FP arguments fit the registers; a callback with more
  // declared arguments than that would need a stack image this entry point does not build.
  if (args.size() > 6) {
    if (err != nullptr) *err = "the call has more than six arguments";
    return 0;
  }
  rb::runtime::CapturedArgs captured{};
  captured.x[1] = static_cast<std::uint64_t>(cls);
  for (std::size_t i = 0; i < args.size(); ++i) captured.x[2 + i] = args[i];
  captured.stack = nullptr;
  if (err != nullptr) err->clear();
  return inbound_->Dispatch(target, captured, err);
}

bool Boot::BootBridge(std::string* out) {
  if (!cfg_.make_java) {
    Say("FATAL: rb_runtime_boot: no Java implementation was provided, so the JNI bridge cannot reach Java");
    return false;
  }
  GuestProcess& p = *proc_;
  std::string err;
  rb::exec::GuestAddr page = 0;
  {
    rb::runtime::Ggl::Held hold(p.ggl());
    page = p.MapFree(rb::mem::kGuestPage, rb::mem::kRead | rb::mem::kWrite, &err);
  }
  if (page == 0) {
    Say("FATAL: rb_runtime_boot: no guest page for the JNI bridge: " + err);
    return false;
  }
  java_ = cfg_.make_java(&err);
  if (!java_) {
    Say("FATAL: rb_runtime_boot: " + (err.empty() ? std::string{"no Java implementation"} : err));
    return false;
  }
  jni_ = std::make_unique<rb::abi::ForwardingJni>(p.memory(), p.abi(), page, *java_, &err);
  if (!jni_->ok()) {
    Say("FATAL: rb_runtime_boot: " + err);
    return false;
  }
  jni_->set_renamed_from({cfg_.renamed_from.begin(), cfg_.renamed_from.end()},
                         {cfg_.package_name.begin(), cfg_.package_name.end()});
  jni_->set_allocator([&p](std::uint32_t bytes, std::string* e) {
    rb::runtime::Ggl::Held hold(p.ggl());
    return p.MapFree(bytes, rb::mem::kRead | rb::mem::kWrite, e);
  });
  // Java's thread APIs take a Linux tid; the guest's tids are the engine's, so `Process.setThreadPriority` on
  // a guest thread throws "Given thread N does not exist". Resolve through the thread-bound tid map instead.
  rb::abi::ForwardingJni::SetGuestTidResolver(
      [](std::int32_t guest_tid) { return rb::runtime::HostTidOfGuest(guest_tid); });
  inbound_ = std::make_unique<rb::runtime::Inbound>(p, *jni_, *java_, cfg_.ctor_tier);
  inbound_->set_log([this](const std::string& line) { Say(line); });
  // A fault report carries the platform's own state too: no other layer knows the host-call ring.
  if (cfg_.fault_state) p.set_fault_suffix(cfg_.fault_state);
  jni_->set_native_binder([this](rb::exec::GuestAddr fn, const std::string& name, const std::string& sig,
                                 std::string* e) -> void* { return BindNative(fn, name, sig, e); });
  // The Java side of the bridge is C++ here, so a title's asynchronous callback ("the download
  // completed") has no Java frame to run in. This is that entry: the shim invokes the native the guest
  // registered, as a nested guest call.
  java_->set_native_invoker(
      [this](const std::string& name_sig, rb::abi::HostRef cls,
             const std::vector<std::uint64_t>& args, std::string* e) -> std::uint64_t {
        return CallNative(name_sig, cls, args, e);
      });
  inbound_->set_on_exit([this](int status) {
    Say("jni: a guest native called exit(" + std::to_string(status) + ")");
    if (cfg_.on_guest_exit) cfg_.on_guest_exit(status);
    else ::_exit(status);
  });
  Say("jni: forwarding JNI bridge up — JNIEnv at " + Hex(jni_->env()) + ", JavaVM at " + Hex(jni_->vm()) +
      ", natives on Tier " + (cfg_.ctor_tier == 2 ? "J" : "I"));
  (void)out;
  return true;
}

std::optional<std::vector<std::uint8_t>> Boot::ReadSystemLib(rb::loader::ZipReader& zip,
                                                             const std::string& name, std::string* from,
                                                             std::string* err) {
  const std::string entry = std::string{"assets/rb32sys/"} + name;
  if (auto bytes = zip.Read(entry, err)) {
    *from = entry;
    return bytes;
  }
  if (cfg_.read_system_lib) {
    if (auto bytes = cfg_.read_system_lib(name)) {
      *from = "the app bundle";
      return bytes;
    }
  }
  return std::nullopt;
}

bool Boot::BootScope(const std::string& apk, rb::loader::ZipReader& zip, std::string* out) {
  (void)apk;
  (void)out;
  rb::runtime::GuestProcessOptions o;
  o.window_bytes = cfg_.window_bytes;
  o.biased = true;
  o.unresolved_trap = cfg_.unresolved_trap;
  o.ctor_tier = cfg_.ctor_tier;
  o.enable_jit = cfg_.enable_jit;
  o.block_history = cfg_.block_history;
  o.aot = cfg_.aot;
  o.log = [this](const std::string& s) { Live(s); };
  o.host_resolver = [this](const std::string& name) -> std::optional<rb::exec::GuestAddr> {
    return cfg_.resolve_host ? cfg_.resolve_host(name) : std::nullopt;
  };
  std::string err;
  auto proc = GuestProcess::Create(o, &err);
  if (!proc) {
    Say("FATAL: " + err);
    return false;
  }
  proc_ = std::move(proc);
  if (!BootBridge(out)) {
    DropScope();
    return false;
  }
  if (cfg_.on_bridge) cfg_.on_bridge(*this, *proc_);
  if (cfg_.monitor) StartMonitor();
  std::vector<std::uint8_t> sys[3];
  const char* const names[3] = {"libc.so", "libm.so", "libz.so"};
  for (int i = 0; i < 3; ++i) {
    std::string from;
    auto bytes = ReadSystemLib(zip, names[i], &from, &err);
    if (!bytes) {
      Say("FATAL: rb_runtime_boot: assets/rb32sys/" + std::string{names[i]} + ": " + err);
      DropScope();
      return false;
    }
    sys[i] = std::move(*bytes);
    const std::string shown =
        from == "the app bundle" ? std::string{names[i]} + " from " + from : from;
    Say("rb_runtime_boot: " + shown + " = " + std::to_string(sys[i].size()) + " bytes");
  }
  if (!proc_->LoadScope(sys[0], sys[1], sys[2], {}, &err)) {
    Say("FATAL: " + err);
    DropScope();
    return false;
  }
  Say("scope: booted once — libc.so, libm.so, libz.so in a " +
      std::to_string(proc_->memory().window_bytes() >> 20) +
      " MiB biased window, unresolved imports bound to " + Hex(cfg_.unresolved_trap) +
      "; process-lifetime, reused by every later rb_runtime_boot");
  return true;
}

namespace {

/// Where a game's 32-bit libraries live. The repack layout keeps them in `assets/rb32/`; a stock store
/// APK keeps them where the platform looks — `lib/armeabi-v7a/`, and `lib/armeabi/` only when the APK
/// carries no v7a build (the same choice the Android launcher makes). Nothing else about the boot
/// changes: DT_NEEDED siblings, guest dlopen and the dlgl load order all read from this one answer.
std::string LibDirOf(const rb::loader::ZipReader& zip) {
  const auto has = [&zip](const std::string& dir) {
    for (const std::string& n : zip.Names()) {
      if (n.rfind(dir, 0) == 0 && n.size() > dir.size() + 3 &&
          n.compare(n.size() - 3, 3, ".so") == 0) {
        return true;
      }
    }
    return false;
  };
  if (has("assets/rb32/")) return "assets/rb32/";
  if (has("lib/armeabi-v7a/")) return "lib/armeabi-v7a/";
  if (has("lib/armeabi/")) return "lib/armeabi/";
  return "assets/rb32/";
}

}  // namespace

const rb::loader::GuestModule* Boot::LoadWithNeeded(rb::loader::ZipReader& zip, const std::string& lib,
                                                    std::set<std::string>& in_progress, std::string* out) {
  (void)out;
  if (const auto hit = loaded_.find(lib); hit != loaded_.end()) return hit->second;
  if (!in_progress.insert(lib).second) {
    Say("FATAL: rb_runtime_boot: a DT_NEEDED cycle reaches " + lib + " again");
    return nullptr;
  }
  std::string err;
  auto image = zip.Read(lib_dir_ + lib, &err);
  if (!image) {
    Say("FATAL: rb_runtime_boot: " + lib_dir_ + lib + ": " + err);
    return nullptr;
  }
  Say("rb_runtime_boot: " + lib_dir_ + lib + " = " + std::to_string(image->size()) + " bytes");
  std::string host_side;
  for (const std::string& n : rb::loader::NeededSonames(*image)) {
    if (n == "libc.so" || n == "libm.so" || n == "libz.so" || loaded_.count(n) != 0) continue;
    // libstdc++ comes in on demand, where the launcher's Inspect passes it to LoadScope: this scope is booted
    // once for every library the process will ever load, so it joins later the way a device's linker loads a
    // DT_NEEDED — after the scope, before its user, its constructors run with the user's.
    if (n == "libstdc++.so") {
      // A stock APK may carry its own (the one its game was linked against) beside its libraries; that
      // copy wins over the platform's. Only the repack layout's rb32sys entry, or an APK that carries
      // none at all, consults the platform.
      std::optional<std::vector<std::uint8_t>> cxx;
      std::string from;
      if (zip.Has("assets/rb32sys/libstdc++.so") || !zip.Has(lib_dir_ + n)) {
        std::string cxx_err;
        cxx = ReadSystemLib(zip, n, &from, &cxx_err);
      }
      if (cxx) {
        touched_ = true;
        const rb::loader::GuestModule* m = proc_->LoadApp(*cxx, n, &err);
        if (m == nullptr) {
          Say("FATAL: rb_runtime_boot: " + lib + " needs libstdc++.so, which did not load: " + err);
          return nullptr;
        }
        loaded_[n] = m;
        Say("needs: " + lib + " -> libstdc++.so, loaded from " + from + " on demand");
      } else if (zip.Has(lib_dir_ + n)) {
        Say("needs: " + lib + " -> " + n + ", a sibling in " + lib_dir_ + ", loaded first");
        if (LoadWithNeeded(zip, n, in_progress, out) == nullptr) return nullptr;
      } else {
        host_side += (host_side.empty() ? "" : ", ") + n;
      }
    } else if (zip.Has(lib_dir_ + n)) {
      Say("needs: " + lib + " -> " + n + ", a sibling in " + lib_dir_ + ", loaded first");
      if (LoadWithNeeded(zip, n, in_progress, out) == nullptr) return nullptr;
    } else {
      host_side += (host_side.empty() ? "" : ", ") + n;
    }
  }
  if (!host_side.empty()) {
    Say("needs: " + lib + " -> " + host_side + " — no image in the APK; its imports are answered by the"
        " host (dl*, liblog) or trapped by name at " + Hex(cfg_.unresolved_trap));
  }
  const std::size_t unanswered_before = proc_->unanswered().size();
  touched_ = true;
  const rb::loader::GuestModule* m = proc_->LoadApp(*image, lib, &err);
  if (m == nullptr) {
    Say("FATAL: " + err);
    return nullptr;
  }
  loaded_[lib] = m;
  const auto& un = proc_->unanswered();
  if (un.size() > unanswered_before) {
    std::string names;
    for (std::size_t i = unanswered_before; i < un.size(); ++i) names += (names.empty() ? "" : ", ") + un[i];
    Say("imports: " + lib + ": " + std::to_string(un.size() - unanswered_before) +
        " nothing answers, each bound to its own trap slot from " + Hex(cfg_.unresolved_trap) +
        " (a call faults naming it; weak ones are 0): " + names);
  }
  return m;
}

bool Boot::BootOne(const std::string& apk, const std::string& lib, std::string* out) {
  if (apk_.empty()) apk_ = apk;  // a guest dlopen reads its libraries from here
  if (apk.empty()) {
    Say("FATAL: rb_runtime_boot: no APK path was given");
    return false;
  }
  if (lib_dir_.empty()) {
    std::string err;
    auto zip = rb::loader::ZipReader::OpenFile(apk, &err);
    if (zip) lib_dir_ = LibDirOf(*zip);
    if (lib_dir_.empty()) lib_dir_ = "assets/rb32/";
    if (lib_dir_ != "assets/rb32/") {
      Say("lib: this is a stock APK — its 32-bit libraries are read from " + lib_dir_ + ", not a repack");
    }
  }
  if (lib.empty() || lib.find('/') != std::string::npos) {
    Say("FATAL: rb_runtime_boot: '" + lib + "' is not a library file name");
    return false;
  }
  std::string err;
  auto zip = rb::loader::ZipReader::OpenFile(apk, &err);
  if (!zip) {
    Say("FATAL: rb_runtime_boot: cannot read the APK: " + err);
    return false;
  }
  if (!proc_) {
    if (!BootScope(apk, *zip, out)) return false;
  } else {
    Say("scope: reused — booted by an earlier rb_runtime_boot in this process (" +
        std::to_string(proc_->constructors_run()) + " constructors run so far); " + lib + " loads against it");
    // A later boot can arrive on a different Java thread (each System.loadLibrary runs on its caller's thread).
    // The main guest thread stays with the host thread that booted the scope: this one is adopted on its first
    // guest call (its own pthread, stack and TLS), as on a device.
  }
  GuestProcess& p = *proc_;
  std::set<std::string> in_progress;
  const rb::loader::GuestModule* app = LoadWithNeeded(*zip, lib, in_progress, out);
  if (app == nullptr) {
    failure_ = lib + " did not load";
    Say("RESULT: stopped during startup — " + lib + " did not load (the FATAL line above says why)");
    return false;
  }
  std::string failed;
  touched_ = true;
  if (!p.RunConstructors(&failed)) {
    failure_ = "constructor " + failed;
    Say("RESULT: stopped during startup — constructor " + failed);
    return false;
  }
  if (app->init.addr == 0 && app->init_array.empty()) {
    Say("constructors: " + lib + " carries no DT_INIT_ARRAY and no DT_INIT");
  }
  std::size_t java_entries = 0;
  for (const std::string& name : app->ExportNames()) {
    if (name.compare(0, 5, "Java_") == 0) ++java_entries;
  }
  const auto onload = app->FindExport("JNI_OnLoad");
  if (!onload) {
    Say("JNI_OnLoad: " + lib + " exports none; its " + std::to_string(java_entries) +
        " Java_* entry points are called by its own Java");
    Say("RESULT: startup finished with no fault — every constructor returned (" + lib +
        " has no JNI_OnLoad). Boot-only: nothing drives the game yet");
    return true;
  }
  // The guest JNI_OnLoad gets the bridge's JavaVM, synchronously on this (the loading) thread, inside a local
  // frame of its own as ART gives one.
  Say("JNI_OnLoad: guest JavaVM at " + Hex(jni_->vm()) + ", JNIEnv at " + Hex(jni_->env()));
  p.abi().set_executor(p.engine(cfg_.ctor_tier));
  rb::exec::RunResult rr{};
  rb::exec::MachineState exit{};
  jni_->PushFrame();
  // Initialisation, not a bounded call: a Unity title does its metadata and scripting setup here, and the
  // 4M-step call budget stopped Nutty Fluffies halfway through it (C27). See GuestProcess::kInitBudget.
  const rb::abi::Ret32 ret = p.abi().CallGuest(
      onload->tagged(), {rb::abi::Value32::Ptr(jni_->vm()), rb::abi::Value32::Ptr(0)}, rb::abi::Shorty::For("II"),
      GuestProcess::kInitBudget, &rr, &exit);
  jni_->PopFrame(0);
  if (rr.reason != rb::exec::StopReason::Returned) {
    Say("JNI_OnLoad: did not return on Tier " + std::string{cfg_.ctor_tier == 2 ? "J" : "I"} + " after " +
        std::to_string(rr.instructions_executed) + " steps: " + rr.detail + "; pc " + Hex(exit.pc) + " lr " +
        Hex(exit.r[14]));
    failure_ = lib + " JNI_OnLoad did not return: " + rr.detail;
    Say("RESULT: the constructors finished, then JNI_OnLoad stopped — the line above says where");
    return false;
  }
  Say("JNI_OnLoad: returned " + Hex(ret.w()) + " on Tier " + std::string{cfg_.ctor_tier == 2 ? "J" : "I"} + ", " +
      std::to_string(rr.instructions_executed) + " steps");
  Say("RESULT: startup finished with no fault — every constructor and JNI_OnLoad returned. Boot-only: " +
      std::to_string(java_entries) + " Java_* entry points wait for the game's own Java");
  return true;
}

BootResult Boot::BootLibrary(const std::string& apk, const std::string& lib) {
  std::lock_guard<std::mutex> lk(boot_mu_);  // held until return: one boot at a time
  boot_owner_.store(std::this_thread::get_id());
  struct OwnerReset {
    std::atomic<std::thread::id>* owner;
    ~OwnerReset() { owner->store(std::thread::id{}); }
  } owner_reset{&boot_owner_};

  BootResult res;
  if (booted_.count(lib) != 0) {
    Live("rb_runtime_boot: " + lib + " already booted in this process");
    res.ok = true;
    res.already = true;
    return res;
  }
  // AOT task 4: RB_CODEMAP (or Android's debug.retrobug.codemap property) asks for a code-map trace.
  // Started before any guest code runs — constructors included — so Tier I's block cache cannot hold
  // a start that was translated before tracing began, which would hide it from the file. One process
  // boots several libraries through this function; the second call reuses the open file, so their
  // records accumulate instead of the later library truncating the earlier one's.
  {
    std::string trace_err;
    if (rb::exec::trace::StartFromEnvironment(&trace_err)) {
      Say("codemap: recording block entries to " + rb::exec::trace::path());
    } else if (!trace_err.empty()) {
      Say("codemap: trace disabled: " + trace_err);
    }
  }
  std::string report;
  {
    std::lock_guard<std::mutex> rl(report_mu_);
    report_ = &report;
  }
  Say("rb_runtime_boot: lib=" + (lib.empty() ? std::string{"(none)"} : lib) +
      " apk=" + (apk.empty() ? std::string{"(none)"} : apk));
  touched_ = false;
  failure_.clear();
  if (!poisoned_.empty()) {
    Say("FATAL: rb_runtime_boot: refused — the guest process faulted in an earlier boot: " + poisoned_ +
        ". It is half-initialized, so no guest work runs in this process again");
    Say("RESULT: stopped during startup — the guest process faulted in an earlier boot (above)");
  } else {
    try {
      res.ok = BootOne(apk, lib, &report);
      if (cfg_.report_suffix && proc_) cfg_.report_suffix(&report, *proc_);
    } catch (const std::exception& e) {
      Say(std::string{"FATAL: unhandled exception while booting: "} + e.what());
      Say("RESULT: stopped during startup — a host exception (above)");
      failure_ = std::string{"a host exception: "} + e.what();
      touched_ = touched_ || proc_ != nullptr;
    } catch (...) {
      Say("FATAL: unhandled exception of a non-standard type while booting");
      Say("RESULT: stopped during startup — a host exception (above)");
      failure_ = "a host exception of a non-standard type";
      touched_ = touched_ || proc_ != nullptr;
    }
    if (res.ok) {
      booted_.insert(lib);
      std::lock_guard<std::mutex> pl(publish_mu_);
      published_proc_ = proc_.get();
      published_libs_[lib] = loaded_[lib];
    } else if (touched_ && proc_) {
      // Guest state changed before the failure: nothing in this process may run guest code again.
      poisoned_ = lib + ": " + (failure_.empty() ? std::string{"see its report"} : failure_);
      Say("rb_runtime_boot: the guest process is now refused for every later boot (" + poisoned_ + ")");
    }
    // A failure before any guest state changed (no APK, a missing entry, a scope that did not boot and was
    // discarded) leaves nothing behind, so a later call may try again.
  }
  {
    std::lock_guard<std::mutex> rl(report_mu_);
    report_ = nullptr;
  }
  res.report = std::move(report);
  return res;
}

std::vector<std::string> Boot::BundledLibraries(const std::string& apk) {
  std::vector<std::string> names;
  std::string err;
  auto zip = rb::loader::ZipReader::OpenFile(apk, &err);
  if (!zip) return names;
  const std::string prefix = LibDirOf(*zip);
  for (const std::string& entry : zip->Names()) {
    if (entry.rfind(prefix, 0) != 0 || entry.size() <= prefix.size() + 3 ||
        entry.compare(entry.size() - 3, 3, ".so") != 0) {
      continue;
    }
    const std::string base = entry.substr(prefix.size());
    if (base.find('/') == std::string::npos) names.push_back(base);
  }
  std::sort(names.begin(), names.end());
  return names;
}

bool Boot::BundlesDlgl(const std::string& apk) {
  std::string err;
  auto zip = rb::loader::ZipReader::OpenFile(apk, &err);
  return zip != nullptr && zip->Has(LibDirOf(*zip) + "libdlgl.so");
}

BootResult Boot::BootJavaLibraries(const std::string& apk, const std::string& lib) {
  // Java's own order, from AndroidKitKatActivity.<clinit>: System.loadLibrary("dlgl") then
  // System.loadLibrary("androidkitkat"). The second library is the app: its JNI_OnLoad constructs Main and
  // stores it in DLApp::_currentInstance, which libdlgl only reads. A DLGL APK ships both, and a library
  // whose DT_NEEDED reaches one already in the order is part of that same Java load sequence.
  std::vector<std::string> order;
  const auto add = [&order](const std::string& name) {
    if (std::find(order.begin(), order.end(), name) == order.end()) order.push_back(name);
  };
  add(lib);
  if (BundlesDlgl(apk)) {
    if (lib != "libdlgl.so") add("libdlgl.so");
    std::string err;
    auto zip = rb::loader::ZipReader::OpenFile(apk, &err);
    if (zip) {
      const auto bundled = BundledLibraries(apk);
      const std::string dir = LibDirOf(*zip);
      for (bool changed = true; changed;) {
        changed = false;
        for (const std::string& name : bundled) {
          if (std::find(order.begin(), order.end(), name) != order.end()) continue;
          auto image = zip->Read(dir + name, &err);
          if (!image) continue;
          for (const std::string& need : rb::loader::NeededSonames(*image)) {
            if (std::find(order.begin(), order.end(), need) != order.end()) {
              add(name);
              changed = true;
              break;
            }
          }
        }
      }
    }
    // Boot dlgl first, whatever the caller picked: its JNI_OnLoad sets the JavaVM/JNIEnv the engine's Java
    // calls use, and registers the natives the DLGL surface calls.
    std::stable_sort(order.begin(), order.end(), [](const std::string& a, const std::string& b) {
      return a == "libdlgl.so" && b != "libdlgl.so";
    });
  }
  if (order.size() > 1) {
    std::string line = "java: loads";
    for (const std::string& name : order) line += " " + name;
    Live(line + " (the APK's Java loads every library it ships, in this order)");
  }
  BootResult all;
  for (const std::string& name : order) {
    const BootResult one = BootLibrary(apk, name);
    all.ok = one.ok;
    all.already = one.already;
    if (!one.report.empty()) {
      if (!all.report.empty() && all.report.back() != '\n') all.report += '\n';
      all.report += one.report;
    }
    if (!one.ok) return all;
  }
  return all;
}

std::uint32_t Boot::DlHandle(const rb::loader::GuestModule* m) {
  for (std::size_t i = 0; i < dl_handles_.size(); ++i) {
    if (dl_handles_[i] == m) return kDlModuleBase | static_cast<std::uint32_t>(i);
  }
  dl_handles_.push_back(m);
  return kDlModuleBase | static_cast<std::uint32_t>(dl_handles_.size() - 1);
}

std::uint32_t Boot::LegacyDlHandle(const std::string& name, const rb::loader::GuestModule* module,
                                   std::string* why) {
  const auto normal = module ? DlHandle(module) : kDlGlobal;
  if (!cfg_.legacy_linker_records || !proc_ ||
      std::none_of(proc_->modules().begin(), proc_->modules().end(),
                   [](const auto& m) { return m->soname == "libmono_proxy.so"; })) {
    return normal;
  }
  if (const auto existing = legacy_dl_records_.find(name); existing != legacy_dl_records_.end()) {
    return existing->second;
  }

  LegacyLinkerRecord record{};
  const auto label = name.empty() ? "<process>" : name.c_str();
  std::snprintf(record.name, sizeof record.name, "%s", label);
  record.base = module ? module->load_bias : 0;
  record.size = module ? module->extent : 0;
  std::string strings(1, '\0');
  std::vector<LegacyDynamicSymbol> symbols(1);  // ELF symbol index zero is the undefined symbol.
  std::vector<std::uint32_t> hashes(1);
  const auto add = [&](const std::string& symbol, std::uint32_t addr, std::uint32_t size,
                       bool weak, bool function) {
    const auto info = static_cast<std::uint8_t>((weak ? 0x20 : 0x10) | (function ? 2 : 1));
    symbols.push_back({static_cast<std::uint32_t>(strings.size()), addr - record.base, size, info, 0, 1});
    hashes.push_back(ElfHash(symbol));
    strings.append(symbol);
    strings.push_back('\0');
  };
  const auto add_exports = [&](const rb::loader::GuestModule& library) {
    for (const auto& symbol : library.exports) {
      if (!symbol.defined || symbol.name.empty()) continue;
      std::uint32_t value = symbol.value;
      if (symbol.ifunc) {
        const auto address = proc_->ExportOf(library, symbol.name);
        if (!address || *address == value) continue;
        value = *address;
      }
      add(symbol.name, value, symbol.size, symbol.weak, symbol.is_function);
    }
  };
  if (module) {
    add_exports(*module);
  } else if (name.empty()) {
    for (const auto& library : proc_->modules()) add_exports(*library);
  }
  if (cfg_.legacy_host_exports && !module) {
    for (const auto& symbol : cfg_.legacy_host_exports(name)) {
      add(symbol.name, symbol.value, symbol.size, symbol.weak, symbol.is_function);
    }
  }

  std::vector<std::uint32_t> buckets(std::max<std::size_t>(1, symbols.size() / 4));
  std::vector<std::uint32_t> chains(symbols.size());
  for (std::uint32_t index = static_cast<std::uint32_t>(symbols.size() - 1); index > 0; --index) {
    auto& head = buckets[hashes[index] % buckets.size()];
    chains[index] = head;
    head = index;
  }
  record.nbucket = static_cast<std::uint32_t>(buckets.size());
  record.nchain = static_cast<std::uint32_t>(chains.size());
  const auto symbol_bytes = static_cast<std::uint32_t>(symbols.size() * sizeof(symbols[0]));
  const auto hash_bytes = record.nbucket * sizeof(buckets[0]);
  const auto chain_bytes = record.nchain * sizeof(chains[0]);
  const auto bytes = sizeof(record) + symbol_bytes + hash_bytes + chain_bytes + strings.size();
  const auto guest = proc_->MapFree(bytes, rb::mem::kRead | rb::mem::kWrite, why);
  if (!guest) return 0;
  record.symtab = guest + sizeof(record);
  record.bucket = record.symtab + symbol_bytes;
  record.chain = record.bucket + hash_bytes;
  record.strtab = record.chain + chain_bytes;
  auto& memory = proc_->memory();
  if (!memory.Write(guest, &record, sizeof(record)) ||
      !memory.Write(record.symtab, symbols.data(), symbol_bytes) ||
      !memory.Write(record.bucket, buckets.data(), hash_bytes) ||
      !memory.Write(record.chain, chains.data(), chain_bytes) ||
      !memory.Write(record.strtab, strings.data(), strings.size()) ||
      !memory.Protect(guest, bytes, rb::mem::kRead, why)) {
    memory.Unmap(guest, bytes, nullptr);
    *why = "could not publish the legacy Android linker record for " + std::string(label);
    return 0;
  }
  legacy_dl_records_.emplace(name, guest);
  legacy_dl_handles_.emplace(guest, normal);
  Live("dl: legacy Android linker record for " + std::string(label) + " at " + Hex(guest) +
       " (" + std::to_string(record.nchain - 1) + " exports)");
  return guest;
}

bool Boot::LoadJavaPlugin(const std::string& lib, std::string* why) {
  if (!jni_ || !proc_ || lib.empty() || lib.find('/') != std::string::npos) return false;
  {
    std::lock_guard lock(plugins_mu_);
    if (java_plugins_.count(lib)) return true;
    if (!starting_plugins_.insert(lib).second) {
      *why = "plugin initialization in progress";
      return false;
    }
  }
  const bool ok = [&]() {
    if (!DlOpen(lib, why)) return false;
    // DlSym also searches unrelated libraries. Only this image's own
    // JNI_OnLoad is valid here, even if another plugin exports the same name.
    const auto it = loaded_.find(lib);
    if (it == loaded_.end() || !it->second || booted_.count(lib)) return true;
    const auto entry = it->second->FindExport("JNI_OnLoad");
    if (!entry) return true;
    rb::exec::RunResult rr{};
    rb::exec::MachineState last{};
    jni_->PushFrame();
    const auto result = proc_->abi().CallGuest(
        entry->tagged(), {rb::abi::Value32::Ptr(jni_->vm()), rb::abi::Value32::Ptr(0)},
        rb::abi::Shorty::For("II"), GuestProcess::kInitBudget, &rr, &last);
    jni_->PopFrame(0);
    if (rr.reason != rb::exec::StopReason::Returned || result.w() < 0x10001 || result.w() > 0x10008) {
      *why = "JNI_OnLoad failed for " + lib + ": " + rr.detail;
      return false;
    }
    Live("Java plugin initialized: " + lib);
    return true;
  }();
  std::lock_guard lock(plugins_mu_);
  starting_plugins_.erase(lib);
  if (ok) java_plugins_.insert(lib);
  return ok;
}

std::uint32_t Boot::DlOpen(const std::string& path, std::string* why) {
  const std::thread::id owner = boot_owner_.load();
  if (owner != std::thread::id{} && owner != std::this_thread::get_id()) {
    *why = "another library is starting on another thread";
    return 0;
  }
  if (path.empty()) return LegacyDlHandle({}, nullptr, why);
  const std::string base = path.substr(path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
  if (proc_) {
    for (const auto& m : proc_->modules()) {
      if (m->soname == base) return LegacyDlHandle(base, m.get(), why);
    }
  }
  if (const auto hit = loaded_.find(base); hit != loaded_.end()) return LegacyDlHandle(base, hit->second, why);
  // Unity may call loadLibrary("il2cpp") then dlopen("il2cpp"). Reuse only an
  // already-loaded guest image, without changing explicit paths or opening new libraries.
  if (path == base && base.find('.') == std::string::npos) {
    const auto soname = "lib" + base + ".so";
    if (const auto hit = loaded_.find(soname); hit != loaded_.end())
      return LegacyDlHandle(soname, hit->second, why);
    if (proc_) {
      for (const auto& m : proc_->modules()) {
        if (m->soname == soname) return LegacyDlHandle(soname, m.get(), why);
      }
    }
  }
  static const char* const kHost[] = {"libGLESv1_CM.so", "libGLESv2.so", "libGLESv3.so", "libEGL.so", "libOpenSLES.so",
                                      "libandroid.so", "liblog.so", "libjnigraphics.so", "libdl.so"};
  for (const char* h : kHost) {
    if (base == h) return LegacyDlHandle(base, nullptr, why);
  }
  std::string err;
  auto zip = rb::loader::ZipReader::OpenFile(apk_, &err);
  if (!zip) {
    *why = "the game's APK cannot be read (" + err + ")";
    return 0;
  }
  std::string source = lib_dir_;
  const rb::loader::GuestModule* m = nullptr;
  if (base == "libstdc++.so" && (zip->Has("assets/rb32sys/libstdc++.so") || !zip->Has(lib_dir_ + base))) {
    auto image = ReadSystemLib(*zip, base, &source, &err);
    if (image) {
      m = proc_->LoadApp(*image, base, &err);
      if (!m) {
        *why = base + " did not load: " + err;
        return 0;
      }
      loaded_[base] = m;
      touched_ = true;
    }
  }
  if (!m && !zip->Has(lib_dir_ + base)) {
    *why = base + " is not one of the game's 32-bit libraries";
    return 0;
  }
  std::set<std::string> in_progress;
  if (!m) m = LoadWithNeeded(*zip, base, in_progress, nullptr);
  if (m == nullptr) {
    *why = base + " did not load (the runtime log says why)";
    return 0;
  }
  std::string failed;
  if (!proc_->RunConstructors(&failed)) {
    *why = base + ": constructor " + failed;
    return 0;
  }
  Live("dl: dlopen(\"" + path + "\") loaded " + base + " from " + source);
  return LegacyDlHandle(base, m, why);
}

std::optional<std::uint32_t> Boot::DlSym(std::uint32_t handle, const std::string& name) {
  if (const auto legacy = legacy_dl_handles_.find(handle); legacy != legacy_dl_handles_.end()) {
    handle = legacy->second;
  }
  if ((handle & 0xFFFF0000u) == kDlModuleBase && (handle & 0xFFFFu) < dl_handles_.size()) {
    if (auto e = dl_handles_[handle & 0xFFFFu]->FindExport(name)) return e->tagged();
  } else if (handle != kDlGlobal && handle != kRtldDefault && handle != kRtldNext) {
    return std::nullopt;  // not a handle this runtime gave out
  }
  if (proc_) {
    for (const auto& m : proc_->modules()) {
      if (auto e = m->FindExport(name)) return e->tagged();
    }
  }
  const auto& resolve = cfg_.resolve_dynamic_host ? cfg_.resolve_dynamic_host : cfg_.resolve_host;
  auto at = resolve ? resolve(name) : std::nullopt;
  if (!at) {  // named once each: a NULL the game may call later (an engine probing for optional entry points)
    static std::set<std::string> said;
    static std::mutex said_mu;
    bool first = false;
    {
      std::lock_guard<std::mutex> lk(said_mu);
      first = said.insert(name).second;
    }
    if (first) Live("dl: dlsym(\"" + name + "\") = NULL (no guest export, no host answer)");
  }
  return at;
}

rb::runtime::GuestProcess* Boot::process() {
  std::lock_guard<std::mutex> lk(publish_mu_);
  return published_proc_;
}

rb::abi::HostJava* Boot::java() { return java_.get(); }

rb::abi::ForwardingJni* Boot::jni() { return jni_.get(); }

rb::runtime::Inbound* Boot::inbound() { return inbound_.get(); }

const rb::loader::GuestModule* Boot::module(const std::string& lib) {
  std::lock_guard<std::mutex> lk(publish_mu_);
  const auto it = published_libs_.find(lib);
  return it == published_libs_.end() ? nullptr : it->second;
}

bool Boot::booted(const std::string& lib) const { return booted_.count(lib) != 0; }

std::string Boot::poisoned() const { return poisoned_; }

namespace {

/// utime + stime (jiffies, 100 Hz on Android) of one host thread of this process; 0 when it is gone.
std::uint64_t ThreadCpuJiffies(std::int32_t host_tid) {
  char path[64];
  std::snprintf(path, sizeof path, "/proc/self/task/%d/stat", host_tid);
  FILE* f = std::fopen(path, "r");
  if (f == nullptr) return 0;
  char buf[1024];
  const std::size_t n = std::fread(buf, 1, sizeof buf - 1, f);
  std::fclose(f);
  buf[n] = '\0';
  const char* p = std::strrchr(buf, ')');
  if (p == nullptr) return 0;
  unsigned long long utime = 0, stime = 0;
  if (std::sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &utime, &stime) != 2) return 0;
  return static_cast<std::uint64_t>(utime + stime);
}

/// Every live thread of this process: tid -> (comm, utime + stime jiffies). CPU time is per host thread, so this
/// covers the render and audio threads that never complete a whole slice and so never appear in the slice profile.
std::map<std::int32_t, std::pair<std::string, std::uint64_t>> ProcessThreadCpu() {
  std::map<std::int32_t, std::pair<std::string, std::uint64_t>> out;
  DIR* d = opendir("/proc/self/task");
  if (d == nullptr) return out;
  while (struct dirent* e = readdir(d)) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    const std::int32_t tid = std::atoi(e->d_name);
    char path[64];
    std::snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
    FILE* f = std::fopen(path, "r");
    if (f == nullptr) continue;
    char comm[32] = {0};
    const bool got = std::fgets(comm, sizeof comm, f) != nullptr;
    std::fclose(f);
    if (!got) continue;
    std::string name(comm);
    while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
    out[tid] = {name, ThreadCpuJiffies(tid)};
  }
  closedir(d);
  return out;
}

}  // namespace

void Boot::StartMonitor() {
  // A statistical guest profile: the pc at every slice boundary (each kSliceSteps guest steps), bucketed by
  // 64 bytes; every 10 s the top buckets and the instruction rate go to the log.
  struct ThreadProfile {
    std::int32_t host_tid = 0;
    std::map<std::uint32_t, std::uint32_t> hits;
    std::uint64_t slices = 0;
  };
  struct Profile {
    std::mutex mu;
    std::map<std::uint32_t, std::uint32_t> hits;
    std::map<std::int32_t, ThreadProfile> threads;
    std::uint64_t slices = 0;
  };
  auto prof = std::make_shared<Profile>();
  proc_->abi().set_slice_probe([prof](const runtime::GuestThread& thread, std::uint32_t pc) {
    const std::uint32_t bucket = pc & ~0x3fu;
    std::lock_guard<std::mutex> lk(prof->mu);
    ++prof->hits[bucket];
    ++prof->slices;
    auto& sample = prof->threads[thread.tid];
    sample.host_tid = thread.host_tid.load(std::memory_order_relaxed);
    ++sample.hits[bucket];
    ++sample.slices;
  });
  auto* jit = dynamic_cast<rb::exec::JitExecutor*>(&proc_->engine(2));
  // Short guest callbacks can make progress without completing a profiled slice. Track their host calls and
  // compare graphics counters so a black screen can be distinguished from a rendering game.
  monitor_ = std::thread([this, prof, jit] {
    std::uint64_t last_t = 0, last_i = 0, last_activity = 0, last_contended = 0;
    std::uint64_t last_locks = 0;
    std::uint64_t last_guest_ns = 0, last_slot_ns = 0, last_slot_calls = 0, last_sys_ns = 0, last_sys_calls = 0;
    std::map<std::int32_t, std::uint64_t> last_cpu_jiffies;
    int quiet_windows = 0;
    for (int round = 0; round < 600; ++round) {
      {
        std::unique_lock<std::mutex> lk(monitor_mu_);
        if (monitor_cv_.wait_for(lk, std::chrono::seconds(10), [this] { return monitor_stop_; })) return;
      }
      std::vector<std::pair<std::uint32_t, std::uint32_t>> top;
      std::vector<std::pair<std::int32_t, ThreadProfile>> threads;
      std::uint64_t slices = 0;
      {
        std::lock_guard<std::mutex> lk(prof->mu);
        top.assign(prof->hits.begin(), prof->hits.end());
        slices = prof->slices;
        prof->hits.clear();
        for (auto& [tid, sample] : prof->threads) threads.emplace_back(tid, std::move(sample));
        prof->threads.clear();
        prof->slices = 0;
      }
      std::sort(top.begin(), top.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
      std::sort(threads.begin(), threads.end(),
                [](const auto& x, const auto& y) { return x.second.slices > y.second.slices; });
      std::string line = "prof: " + std::to_string(slices) + " slices (" +
                         std::to_string(slices * rb::abi::AbiContext::kSliceSteps / 10'000'000) +
                         " M guest instr/s) top:";
      if (!top.empty()) {
        runtime::Ggl::Held hold(proc_->ggl());
        const auto& modules = proc_->modules();
        const auto address = [&modules](std::uint32_t pc) {
          const auto owner = std::find_if(modules.begin(), modules.end(), [pc](const auto& module) {
            return pc >= module->base && pc - module->base < module->extent;
          });
          return owner == modules.end() ? Hex(pc) : (*owner)->soname + "+" + Hex(pc - (*owner)->load_bias);
        };
        for (std::size_t i = 0; i < top.size() && i < 15; ++i) {
          const auto [pc, count] = top[i];
          line += " " + address(pc) + "x" + std::to_string(count);
        }
        line += " | busiest guest threads:";
        for (std::size_t i = 0; i < threads.size() && i < 4; ++i) {
          const auto& [tid, sample] = threads[i];
          const auto hottest = std::max_element(sample.hits.begin(), sample.hits.end(),
                                                [](const auto& x, const auto& y) { return x.second < y.second; });
          line += " " + std::to_string(tid) + "/host " + std::to_string(sample.host_tid) + " " +
                  std::to_string(sample.slices) + " slices@" + address(hottest->first);
        }
      }
      const auto contended = proc_->abi().contended_slices();
      line += " | guest lock had waiters at " + std::to_string(contended - last_contended) + " slice boundaries";
      last_contended = contended;
      const auto locks = proc_->ggl().acquisitions();
      line += " | acquisitions " + std::to_string(locks - last_locks) +
              " host calls " + std::to_string(proc_->abi().host_activity() - last_activity);
      last_locks = locks;
      if (jit != nullptr) {
        const std::uint64_t t = jit->translated(), inv = jit->invalidations();
        line += " | translated " + std::to_string(t - last_t) + " instr, " + std::to_string(inv - last_i) +
                " invalidations, " + std::to_string(jit->precompiled()) + " blocks ahead in all";
        last_t = t;
        last_i = inv;
      }
      const std::uint64_t activity = proc_ != nullptr ? proc_->abi().host_activity() : 0;
      const std::uint64_t host_calls = activity - last_activity;
      last_activity = activity;
      if (proc_ != nullptr) {
        auto& abi = proc_->abi();
        const std::uint64_t g = abi.guest_run_ns(), sn = abi.host_slot_ns(), sc = abi.host_slot_calls();
        const std::uint64_t yn = abi.syscall_ns(), yc = abi.syscall_calls();
        const std::uint64_t d_slots = sc - last_slot_calls;
        char tb[192];
        std::snprintf(tb, sizeof tb, " | time: guest %.2fs slots %.2fs/%llu (avg %.1fus) sys %.2fs/%llu",
                      static_cast<double>(g - last_guest_ns) / 1e9, static_cast<double>(sn - last_slot_ns) / 1e9,
                      static_cast<unsigned long long>(d_slots),
                      d_slots != 0 ? static_cast<double>(sn - last_slot_ns) / 1e3 / static_cast<double>(d_slots) : 0.0,
                      static_cast<double>(yn - last_sys_ns) / 1e9,
                      static_cast<unsigned long long>(yc - last_sys_calls));
        line += tb;
        last_guest_ns = g;
        last_slot_ns = sn;
        last_slot_calls = sc;
        last_sys_ns = yn;
        last_sys_calls = yc;
      }
      const std::string frames = cfg_.frame_stats ? cfg_.frame_stats() : std::string{};
      if (!frames.empty()) line += " | " + frames;
      const std::string thunks = cfg_.thunk_stats ? cfg_.thunk_stats() : std::string{};
      if (!thunks.empty()) line += " | " + thunks;
      {
        const auto cpu_now = ProcessThreadCpu();
        std::vector<std::tuple<std::uint64_t, std::string, std::int32_t>> hot;
        for (const auto& [tid, info] : cpu_now) {
          const auto it = last_cpu_jiffies.find(tid);
          const std::uint64_t prior = it == last_cpu_jiffies.end() ? info.second : it->second;
          last_cpu_jiffies[tid] = info.second;
          const std::uint64_t delta = info.second >= prior ? info.second - prior : info.second;
          if (delta != 0) hot.emplace_back(delta, info.first, tid);
        }
        std::sort(hot.begin(), hot.end(),
                  [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
        if (!hot.empty()) {
          line += " | cpu:";
          for (std::size_t i = 0; i < hot.size() && i < 4; ++i) {
            char b[64];
            std::snprintf(b, sizeof b, " %s/%d %.1fs", std::get<1>(hot[i]).c_str(), std::get<2>(hot[i]),
                          static_cast<double>(std::get<0>(hot[i])) / 100.0);
            line += b;
          }
        }
      }
      if (slices != 0) {
        quiet_windows = 0;
        Live(line);
      } else if (host_calls != 0) {
        quiet_windows = 0;
        std::string progress = "activity: no full guest slice in 10 s, " + std::to_string(host_calls) + " host calls";
        if (!frames.empty()) progress += " | " + frames;
        Live(progress);
      } else if (proc_ != nullptr && !proc_->monitor().group_exited()) {
        // No guest instruction retired for 10 s: dump every guest thread's pc and what it waits on. Three windows
        // up front, then every sixth, so a long stall does not flood the log.
        ++quiet_windows;
        if (quiet_windows == 1) {
          rb::abi::ForwardingJni::SetCallTrace([this](const std::string& l) { Live(l); }, 300);
        }
        if (quiet_windows == 2 && cfg_.java_thread_dump) {
          static std::atomic<bool> dumped{false};
          if (!dumped.exchange(true)) {
            for (const std::string& l : cfg_.java_thread_dump()) Live("stall:   " + l);
          }
        }
        if (quiet_windows <= 3 || quiet_windows % 6 == 0) {
          if (!frames.empty()) Live("stall: " + frames);
          Live("stall: no guest instruction retired in the last 10 s (window " + std::to_string(quiet_windows) + "):");
          for (const std::string& l : proc_->StallReport()) Live("stall:   " + l);
        }
      }
    }
  });
}

void Boot::StopMonitor() {
  {
    std::lock_guard<std::mutex> lk(monitor_mu_);
    monitor_stop_ = true;
  }
  monitor_cv_.notify_all();
  if (monitor_.joinable()) monitor_.join();
  monitor_stop_ = false;
}

void Boot::DropScope() {
  StopMonitor();
  inbound_.reset();
  jni_.reset();
  java_.reset();
  proc_.reset();
  dl_handles_.clear();
  legacy_dl_records_.clear();
  legacy_dl_handles_.clear();
}

}  // namespace rb::host
