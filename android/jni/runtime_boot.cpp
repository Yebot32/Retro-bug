// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// `rb_runtime_boot`: the Android half of the in-process boot. A repackaged game's `System.loadLibrary("X")`
// loads a 64-bit stub named libX.so (`stub.cpp`), whose `JNI_OnLoad` lands here with the game's own APK path.
// The 32-bit libraries and the guest system libraries travel inside that APK as assets (the repackager's
// layout: `assets/rb32/<libX.so>`, `assets/rb32sys/{libc,libm,libz,libstdc++}.so`).
//
// The boot itself is `rb::host::Boot` (core/host/boot.cpp), shared with iOS. This file is the Android
// platform behind it: ART as the Java, HostSlots/OpenSL ES as the host services, logcat as the log sink, and
// the app's files directory as the report destination. The stub dispatch and the overlay stay here because
// both are Android-only (ARM64 inbound trampolines and the shim's Java, respectively).

#include "runtime_boot.h"

#include <android/log.h>
#include <android/native_activity.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "art_java.h"
#include "host_slots.h"
#include "native_activity.h"
#include "thunks_android.h"
#include "thunks_sles.h"
#include "rb/abi/jni_forward.h"
#include "rb/host/boot.h"
#include "rb/runtime/ggl.h"
#include "rb/runtime/inbound.h"
#include "rb/runtime/guest_process.h"

namespace {

using rb::runtime::GuestProcess;

constexpr const char* kTag = "RBRUNTIME";

std::string PackageName();

/// The player's per-game settings (the launcher's GameSettings), as the repack's shim saved them at start:
/// getFilesDir()/rb-settings.properties. Absent or unreadable -> "".
std::string SettingsText() {
  static const std::string text = [] {
    const std::string pkg = PackageName();
    if (pkg.empty()) return std::string{};
    const std::string path = "/data/user/" + std::to_string(::getuid() / 100000) + "/" + pkg + "/files/rb-settings.properties";
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
      // The whole file (patch and mod lists make it longer than a few keys), bounded to keep a corrupt file harmless.
      char buf[4096];
      for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0 && s.size() < (std::size_t{64} << 10);) s.append(buf, n);
      std::fclose(f);
    }
    return s;
  }();
  return text;
}

/// Where the engine remembers what it translated, so a later launch can do it early. In code_cache: the
/// platform empties that on an update, and it stays out of save exports and backups.
std::string BlockHistoryPath() {
  const std::string pkg = PackageName();
  if (pkg.empty()) return {};
  const std::string dir = "/data/user/" + std::to_string(::getuid() / 100000) + "/" + pkg + "/code_cache";
  ::mkdir(dir.c_str(), 0771);
  return dir + "/rb-blocks.bin";
}

/// The value of `key` in the settings ("key=value" lines, as GameSettings.format writes them), "" when absent.
/// Exact key match: "overlay=10" is not "overlay=1", and "xcpu=safe" is not "cpu".
std::string Setting(const std::string& key) {
  const std::string& t = SettingsText();
  std::size_t at = 0;
  while (at < t.size()) {
    std::size_t end = t.find('\n', at);
    if (end == std::string::npos) end = t.size();
    std::string line = t.substr(at, end - at);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::size_t eq = line.find('=');
    if (eq != std::string::npos && line.compare(0, eq, key) == 0 && eq == key.size()) return line.substr(eq + 1);
    at = end + 1;
  }
  return {};
}

/// The tier guest code runs on: Tier J (the JIT) unless the player chose "Safe" (Tier I, the interpreter).
int Tier() {
  static const int tier = Setting("cpu") == "safe" ? 1 : 2;
  return tier;
}

/// What a device's linker would answer for this app: the host's own answer, since the stub runs in it.
int TargetSdk() {
  using Fn = int (*)();
  if (auto fn = reinterpret_cast<Fn>(dlsym(RTLD_DEFAULT, "android_get_application_target_sdk_version"))) return fn();
  return 24;  // the repackager's floor (HANDOFF M1 deviation 3)
}

/// This process's package, from `/proc/self/cmdline` (the first NUL-terminated string; a `:service`
/// process suffix is dropped). Empty when it cannot be read.
std::string PackageName() {
  FILE* f = std::fopen("/proc/self/cmdline", "rb");
  if (f == nullptr) return {};
  char buf[256] = {};
  const std::size_t n = std::fread(buf, 1, sizeof buf - 1, f);
  std::fclose(f);
  std::string name(buf, strnlen(buf, n));
  const auto colon = name.find(':');
  if (colon != std::string::npos) name.resize(colon);
  return name;
}

std::string Hex(std::uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "0x%x", v);
  return buf;
}

void LogLine(const std::string& s) { __android_log_print(ANDROID_LOG_INFO, kTag, "%s", s.c_str()); }

/// This process's Android platform: the VM the first stub handed in, the boot, and the host services the
/// boot installs. Process-lifetime and never destroyed (the guest process lives as long as the app does).
struct Platform {
  JavaVM* vm = nullptr;
  jobject application_loader = nullptr;
  std::unique_ptr<rb::host::Boot> boot;
  std::unique_ptr<rb::launcher::HostSlots> slots;
  std::unique_ptr<rb::launcher::Sles> sles;  ///< OpenSL ES; uses slots' handles and the process's memory
  rb::launcher::ArtJava* art = nullptr;     ///< the Java behind the bridge (owned by the boot)
  std::mutex mu;                            ///< guards the first construction of `boot`
};

Platform& P() {
  static Platform* p = new Platform;
  return *p;
}

jobject PinClassLoader(JNIEnv* env, jclass owner) {
  if (!owner || env->ExceptionCheck()) return nullptr;
  jclass cls = env->FindClass("java/lang/Class");
  jmethodID get = cls ? env->GetMethodID(cls, "getClassLoader", "()Ljava/lang/ClassLoader;") : nullptr;
  jobject loader = get ? env->CallObjectMethod(owner, get) : nullptr;
  return loader && !env->ExceptionCheck() ? env->NewGlobalRef(loader) : nullptr;
}

void CaptureActivityLoader(ANativeActivity& activity) {
  Platform& plat = P();
  std::lock_guard<std::mutex> hold(plat.mu);
  if (plat.boot || plat.application_loader) return;
  JNIEnv* env = activity.env;
  if (env->ExceptionCheck() || env->PushLocalFrame(4) != JNI_OK) return;
  plat.application_loader = PinClassLoader(env, env->GetObjectClass(activity.clazz));
  env->PopLocalFrame(nullptr);
}

// ART associates FindClass in JNI_OnLoad with the APK that loaded the stub. Native Mono workers
// later attach without that Java stack, so save the same loader while the APK context is available.
void CaptureOnLoadLoader(JavaVM* vm) {
  Platform& plat = P();
  std::lock_guard<std::mutex> hold(plat.mu);
  if (!vm || plat.boot || plat.application_loader) return;
  void* current = nullptr;
  if (vm->GetEnv(&current, JNI_VERSION_1_6) != JNI_OK || !current) return;
  auto* env = static_cast<JNIEnv*>(current);
  if (env->ExceptionCheck() || env->PushLocalFrame(4) != JNI_OK) return;
  plat.application_loader = PinClassLoader(env, env->FindClass("com/retrobug/shim/RbShimProvider"));
  if (env->ExceptionCheck()) env->ExceptionClear();
  env->PopLocalFrame(nullptr);
  if (plat.application_loader) {
    LogLine("jni: retained APK class loader from JNI_OnLoad for attached guest threads");
  }
}

// Some Android 16 builds deliver ServiceConnection.onServiceConnected with a third framework-only
// argument. Older Unity JNIBridge proxies look up a managed method for the exact reflected signature.
void AdaptUnityServiceConnection(const rb::runtime::InboundTarget& target, rb::runtime::CapturedArgs& args) {
  if (target.name != "invoke(JLjava/lang/Class;Ljava/lang/reflect/Method;[Ljava/lang/Object;)Ljava/lang/Object;" ||
      !args.x[0] || !args.x[4] || !args.x[5]) return;
  auto* env = reinterpret_cast<JNIEnv*>(args.x[0]);
  auto method = reinterpret_cast<jobject>(args.x[4]);
  auto arguments = reinterpret_cast<jobjectArray>(args.x[5]);
  if (env->ExceptionCheck() || env->GetArrayLength(arguments) != 3 || env->PushLocalFrame(12) != JNI_OK) return;
  const auto adapt = [&]() -> jobjectArray {
    jclass service = env->FindClass("android/content/ServiceConnection");
    if (!service) return nullptr;
    jclass reflected = env->GetObjectClass(method);
    if (!reflected) return nullptr;
    jmethodID declaring = env->GetMethodID(reflected, "getDeclaringClass", "()Ljava/lang/Class;");
    if (!declaring) return nullptr;
    auto owner = env->CallObjectMethod(method, declaring);
    if (!owner || env->ExceptionCheck() || !env->IsSameObject(owner, service)) return nullptr;
    jmethodID get_name = env->GetMethodID(reflected, "getName", "()Ljava/lang/String;");
    if (!get_name) return nullptr;
    auto name = static_cast<jstring>(env->CallObjectMethod(method, get_name));
    const char* chars = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
    if (!chars) return nullptr;
    const bool matching = std::strcmp(chars, "onServiceConnected") == 0;
    env->ReleaseStringUTFChars(name, chars);
    if (!matching) return nullptr;
    jmethodID previous = env->GetMethodID(service, "onServiceConnected",
                                          "(Landroid/content/ComponentName;Landroid/os/IBinder;)V");
    if (!previous) return nullptr;
    jclass object = env->FindClass("java/lang/Object");
    if (!object) return nullptr;
    auto pair = env->NewObjectArray(2, object, nullptr);
    if (!pair) return nullptr;
    for (jsize i = 0; i < 2; ++i) {
      env->SetObjectArrayElement(pair, i, env->GetObjectArrayElement(arguments, i));
      if (env->ExceptionCheck()) return nullptr;
    }
    // ToReflectedMethod returns a local in the current frame. Keep both references in the caller's frame.
    auto legacy = env->ToReflectedMethod(service, previous, JNI_FALSE);
    if (!legacy) return nullptr;
    auto result = env->NewObjectArray(2, object, nullptr);
    if (!result) return nullptr;
    env->SetObjectArrayElement(result, 0, legacy);
    env->SetObjectArrayElement(result, 1, pair);
    return env->ExceptionCheck() ? nullptr : result;
  };
  jobjectArray result = adapt();
  if (env->ExceptionCheck()) env->ExceptionClear();
  result = static_cast<jobjectArray>(env->PopLocalFrame(result));
  if (result) {
    args.x[4] = reinterpret_cast<std::uint64_t>(env->GetObjectArrayElement(result, 0));
    args.x[5] = reinterpret_cast<std::uint64_t>(env->GetObjectArrayElement(result, 1));
    __android_log_print(ANDROID_LOG_INFO, kTag, "jni: adapted ServiceConnection callback for legacy Unity");
  }
}

void AdaptUnityArguments(const rb::runtime::InboundTarget& target, rb::runtime::CapturedArgs& args) {
  if (target.name == "UnitySendMessage(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V" &&
      args.x[0] && args.x[2] && args.x[3] && !args.x[4]) {
    // Old Unity forwards the optional payload to GetStringUTFChars unconditionally.
    auto* env = reinterpret_cast<JNIEnv*>(args.x[0]);
    args.x[4] = reinterpret_cast<std::uint64_t>(env->NewStringUTF(""));
    return;
  }
  AdaptUnityServiceConnection(target, args);
}

/// The host services that need the bridge: the import answers (GLES/EGL/dl/log, then OpenSL ES), the
/// Android natives, the guest dlopen/dlsym hooks, file I/O and the diagnostic traces.
void InstallPlatform(rb::host::Boot& b, GuestProcess& p) {
  Platform& plat = P();
  const std::string package = PackageName();
  if (package == "com.sega.ssasr.rb" || package == "com.sega.ssasr.compat.rb") {
    b.jni()->allow_legacy_pause_call();
  }
  if (package == "com.sega.sonic.transformed.rb" || package == "com.sega.sonic.transformed.compat.rb") {
    b.jni()->allow_legacy_sega_agent_calls();
  }
  if (package == "com.rovio.angrybirdsgo.rb" || package == "com.rovio.angrybirdsgo.compat.rb") {
    b.jni()->tolerate_legacy_push_lookup();
  }
  plat.slots = std::make_unique<rb::launcher::HostSlots>(p, TargetSdk(), [](const std::string& s) { P().boot->Live(s); });
  // The game's own GLSurfaceView makes its GLES1 context current on its GL thread, where its natives call gl*.
  plat.slots->enable_thunks();
  // libandroid and jnigraphics calls that take a Java object need the bridge (M4 Task 3).
  rb::launcher::RegisterAndroidThunks(*plat.slots, *b.jni(), plat.vm);
  rb::launcher::RegisterNativeActivityThunks(*plat.slots);
  b.inbound()->set_argument_adapter(AdaptUnityArguments);
  // Guest dlopen/dlsym of the game's own libraries (Unity) and of system ones (dlsym'd GLES/EGL entry points).
  plat.slots->SetDlHooks([&b](const std::string& path, std::string* why) { return b.DlOpen(path, why); },
                         [&b](std::uint32_t h, const std::string& name) { return b.DlSym(h, name); });
  // OpenSL ES (M4 Task 4): engines, output mixes, players and their buffer queues, as guest objects whose
  // vtables are host slots. Callbacks come back on the host's audio threads, adopted to call the guest there.
  {
    rb::launcher::HostSlots* slots = plat.slots.get();
    rb::launcher::SlesHost h;
    h.mem = &p.memory();
    h.handles = &slots->handles();
    h.alloc = [&p](std::size_t bytes) -> std::uint32_t {
      std::string e;
      return p.MapFree(bytes, rb::mem::kRead | rb::mem::kWrite, &e);
    };
    h.bind = [slots](const std::string& name, rb::launcher::SlesHost::Method fn) -> std::uint32_t {
      slots->AddSpecial(name, std::move(fn));
      const auto at = slots->Resolve(name);
      return at ? *at : 0u;
    };
    h.call_guest = [&p](std::uint32_t fn, const std::vector<std::uint32_t>& args) {
      rb::runtime::Ggl::AudioCallback audio(p.abi().ggl());
      std::vector<rb::abi::Value32> v;
      for (std::uint32_t a : args) v.push_back(rb::abi::Value32::U32(a));
      rb::exec::RunResult rr{};
      p.abi().CallGuestToCompletion(fn, rb::abi::Args32{v}, rb::abi::Shorty::For("V"), GuestProcess::kThreadTurnBudget,
                                    &rr);
      if (rr.reason != rb::exec::StopReason::Returned) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "0x%x", static_cast<unsigned>(fn));
        P().boot->Live(std::string{"sles: guest callback "} + buf + " did not return: " + rr.detail);
      }
    };
    h.unlocked = [&p](const std::function<void()>& f) {
      rb::runtime::Ggl::Released off(p.abi().ggl());
      f();
    };
    h.say = [](const std::string& s) { P().boot->Live(s); };
    plat.sles = std::make_unique<rb::launcher::Sles>(std::move(h));
    rb::launcher::Sles* sles = plat.sles.get();
    slots->AddResolver([sles](const std::string& n) { return sles->Resolve(n); });
  }
  // A32 CPU feature probes must see the guest vocabulary (for example neon instead of the host's asimd).
  // Unity sizes its job pool from these files. Only one guest CPU executes at a time under the GGL.
  // Restrict this profile to tested games. Host threads and Android scheduling remain unrestricted.
  const bool serial_default = package == "com.BlueArk.SBGS.rb" || package == "com.BlueArk.SBGS.compat.rb" ||
                           package == "com.lego.superheroes.dccomicsmightymicros.rb" ||
                           package == "com.lego.superheroes.dccomicsmightymicros.compat.rb";
  const auto topology = Setting("cores");
  const bool serial_jobs = topology == "one" || (topology != "device" && serial_default);
  const long processors = serial_jobs ? 1 : ::sysconf(_SC_NPROCESSORS_ONLN);
  const unsigned cores = processors > 0 ? static_cast<unsigned>(processors) : 1u;
  const auto cpu_info = GuestProcess::CpuInfo(cores);
  // Android restricts /proc/stat. Old Boehm GC counts its consecutive cpuN rows to size its workers.
  std::string cpu_stat = "cpu  0 0 0 0 0 0 0 0 0 0\n";
  for (unsigned cpu = 0; cpu < cores; ++cpu) {
    cpu_stat += "cpu" + std::to_string(cpu) + " 0 0 0 0 0 0 0 0 0 0\n";
  }
  p.monitor().set_file_provider([cpu_info, cpu_stat, serial_jobs, &p](const std::string& path)
                                   -> std::optional<std::vector<std::uint8_t>> {
    if (serial_jobs && (path == "/sys/devices/system/cpu/online" ||
                        path == "/sys/devices/system/cpu/possible" || path == "/sys/devices/system/cpu/present")) {
      return std::vector<std::uint8_t>{'0', '\n'};
    }
    if (path == "/proc/cpuinfo") return std::vector<std::uint8_t>(cpu_info.begin(), cpu_info.end());
    if (path == "/proc/stat") return std::vector<std::uint8_t>(cpu_stat.begin(), cpu_stat.end());
    if (path == "/proc/self/maps") {
      const auto maps = p.ProcMaps();
      return std::vector<std::uint8_t>(maps.begin(), maps.end());
    }
    if (path == "/proc/uptime") {
      timespec boot_time{};
      if (::clock_gettime(CLOCK_BOOTTIME, &boot_time) != 0) return std::nullopt;
      char line[64];
      const int size = std::snprintf(line, sizeof line, "%lld.%02ld 0.00\n",
                                     static_cast<long long>(boot_time.tv_sec), boot_time.tv_nsec / 10000000);
      if (size > 0 && static_cast<std::size_t>(size) < sizeof line) {
        return std::vector<std::uint8_t>(line, line + size);
      }
    }
    return std::nullopt;
  });
  p.monitor().set_host_io(true);
  {
    // The first host-I/O answers go to logcat as they happen: what a game's file and network code did is
    // otherwise invisible after boot. Capped so a long run does not flood the log.
    auto left = std::make_shared<std::atomic<int>>(6000);
    // The monitor invokes the trace under the guest lock. Keep one successful open per path since
    // Unity can reopen base.apk thousands of times while loading.
    auto opened = std::make_shared<std::set<std::string, std::less<>>>();
    p.monitor().set_host_io_trace([left, opened, archive_stat_probes = 0u](const std::string& line) mutable {
      // The monitor already bounds and deduplicates these. Keep late compatibility misses after the I/O cap.
      if (line.rfind("ARM syscall #", 0) == 0) {
        P().boot->Live("syscall: " + line);
        return;
      }
      if (left->load(std::memory_order_relaxed) <= 0) return;
      // Keep failures and skip successful file walks and game-loop timer polls.
      const bool error = line.find(" = -") != std::string::npos;
      constexpr std::string_view open_prefix = "host openat('";
      if (!error && line.compare(0, open_prefix.size(), open_prefix) == 0) {
        const auto end = line.rfind("') = ");
        if (end != std::string::npos && end >= open_prefix.size()) {
          const auto path = std::string_view{line}.substr(open_prefix.size(), end - open_prefix.size());
          if (opened->find(path) != opened->end() || opened->size() >= 256) return;
          opened->emplace(path);
        }
      }
      const bool routine = line.find("fstatat64") != std::string::npos || line.find("nr:0x18d") != std::string::npos ||
                           line.find("getdents64") != std::string::npos ||
                           line.rfind("host close(", 0) == 0 || line.rfind("host fstat64(", 0) == 0 ||
                           line.find("host nr:0x148") != std::string::npos ||
                           line.find("host read(") != std::string::npos || line.find("host nr:0x8c(") != std::string::npos ||
                           line.rfind("host gettimeofday", 0) == 0 || line.rfind("host clock_gettime", 0) == 0;
      // A search-path probe that misses (a game looking for a file in each of its directories) is routine too: one
      // asset can cost a dozen of them, and they spent the whole budget in a minute of Fruit Ninja's loading.
      const bool probe_miss = line.size() >= 5 && line.compare(line.size() - 5, 5, " = -2") == 0 &&
                              (line.find("fstatat64(") != std::string::npos || line.find("openat(") != std::string::npos ||
                               line.find("faccessat(") != std::string::npos);
      const bool archive_stat = line.rfind("host fstatat64('", 0) == 0 &&
          (line.find(".apk/assets/") != std::string::npos || line.find(".obb/assets/") != std::string::npos) &&
          line.size() >= 6 && line.compare(line.size() - 6, 6, " = -20") == 0;
      if (archive_stat && ++archive_stat_probes > 1) {
        if (archive_stat_probes == 2) {
          P().boot->Live("io: suppressing repeated ENOTDIR stats of paths inside an APK or OBB");
        }
        return;
      }
      if (!probe_miss && (error || !routine) && left->fetch_sub(1, std::memory_order_relaxed) > 0) {
        P().boot->Live("io: " + line);
      }
    });
    // Signal dispositions on their own channel, uncapped relative to the I/O trace and never deduplicated:
    // the set of handlers a guest installs is the fact C26's delivery is built from, and a report that could
    // show only the first three was the reason a wrong conclusion about signals survived a session.
    p.monitor().set_signal_trace([](const std::string& line) { P().boot->Live("sig: " + line); });
  }
}

rb::host::BootConfig MakeConfig(Platform& p) {
  rb::host::BootConfig c;
  c.ctor_tier = Tier();
  c.legacy_linker_records = true;
  c.target_sdk = TargetSdk();
  c.block_history = BlockHistoryPath();
  // The repackager's "install beside" names (RbShimProvider.originalPackage reads them the same way).
  const std::string own = PackageName();
  for (const std::string suffix : {".compat.rb", ".rb"}) {
    if (own.size() > suffix.size() && own.ends_with(suffix)) {
      c.package_name = own;
      c.renamed_from = own.substr(0, own.size() - suffix.size());
      break;
    }
  }
  c.log = LogLine;
  c.make_java = [&p](std::string* err) -> std::unique_ptr<rb::abi::HostJava> {
    if (p.vm == nullptr) {
      if (err != nullptr) *err = "no JavaVM was handed in";
      return nullptr;
    }
    auto java = std::make_unique<rb::launcher::ArtJava>(p.vm, p.application_loader);
    p.art = java.get();
    return java;
  };
  c.resolve_host = [&p](const std::string& name) -> std::optional<rb::exec::GuestAddr> {
    return p.slots ? p.slots->Resolve(name) : std::nullopt;
  };
  c.legacy_host_exports = [&p](const std::string& library) {
    return p.slots->LegacyExports(library);
  };
  c.on_bridge = [](rb::host::Boot& b, GuestProcess& proc) { InstallPlatform(b, proc); };
  c.report_suffix = [](std::string*, GuestProcess& proc) {
    // Guest threads the boot started may be making syscalls and dl calls right now: the monitor's tallies and
    // notes and the slots' dl records are GGL-protected, so they are read holding it.
    rb::runtime::Ggl::Held hold(proc.ggl());
    const auto say = [](const std::string& s) { P().boot->Live(s); };
    P().slots->ReportDl(say, 0xfffe'0000u);
    const std::string tally = proc.monitor().TallyText();
    say("syscalls (this process so far): " + (tally.empty() ? std::string{"none"} : tally));
    for (const std::string& note : proc.monitor().notes()) say("syscall note: " + note);
  };
  c.java_thread_dump = [&p]() -> std::vector<std::string> {
    return p.art != nullptr ? p.art->DumpThreads() : std::vector<std::string>{};
  };
  c.frame_stats = [&p, last_calls = std::uint64_t{0}, last_swaps = std::uint64_t{0},
                   last_clears = std::uint64_t{0}, last_draws = std::uint64_t{0}]() mutable -> std::string {
    if (!p.slots) return {};
    const std::uint64_t swaps = p.slots->SuccessfulSwaps();
    const std::uint64_t calls = p.slots->CallsOf("eglSwapBuffers");
    const std::uint64_t clears = p.slots->CallsOf("glClear");
    std::uint64_t draws = 0;
    for (const char* name : {"glDrawArrays", "glDrawElements", "glDrawRangeElements",
                             "glDrawArraysInstanced", "glDrawElementsInstanced",
                             "glDrawArraysInstancedEXT", "glDrawElementsInstancedEXT",
                             "glDrawArraysIndirect", "glDrawElementsIndirect"}) {
      draws += p.slots->CallsOf(name);
    }
    std::string report = "graphics: " + std::to_string(swaps - last_swaps) + " successful swaps, " +
        std::to_string(calls - last_calls) + " eglSwapBuffers calls, " + std::to_string(clears - last_clears) +
        " glClear calls, " + std::to_string(draws - last_draws) + " draw calls (" +
        std::to_string(swaps) + " successful swaps total)" +
        p.slots->SwapGapReport();
    last_swaps = swaps;
    last_calls = calls;
    last_clears = clears;
    last_draws = draws;
    return report;
  };
  // v0.1.4 perf diagnostics: host thunks ranked by handler time in this 10 s window (ms / calls).
  c.thunk_stats = [&p, last = std::map<std::string, std::pair<std::uint64_t, std::uint64_t>>{},
                    last_map = std::pair<std::uint64_t, std::uint64_t>{0, 0}]() mutable -> std::string {
    if (!p.slots) return {};
    const auto map_now = p.slots->MapBufferSplitNs();
    std::string split;
    if (map_now.first > last_map.first || map_now.second > last_map.second) {
      char sb[80];
      std::snprintf(sb, sizeof sb, " | mapsplit: driver %.1fms stage %.1fms",
                    static_cast<double>(map_now.first - last_map.first) / 1e6,
                    static_cast<double>(map_now.second - last_map.second) / 1e6);
      split = sb;
    }
    last_map = map_now;
    std::vector<std::tuple<std::uint64_t, std::uint64_t, std::string>> delta;
    for (const auto& [name, calls, ns] : p.slots->CallTimes()) {
      const auto prior = last[name];
      last[name] = {calls, ns};
      if (ns > prior.second) delta.emplace_back(ns - prior.second, calls - prior.first, name);
    }
    if (delta.empty()) return split;
    std::sort(delta.begin(), delta.end(),
              [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
    // `split` first: logcat truncates these lines near 1 KB, and the driver/stage split is the
    // measurement this segment exists for, so it must survive the truncation.
    std::string out = split.empty() ? "thunks:" : split + " | thunks:";
    for (std::size_t i = 0; i < delta.size() && i < 4; ++i) {
      char buf[96];
      std::snprintf(buf, sizeof buf, " %s %.1fms/%llu", std::get<2>(delta[i]).c_str(),
                    static_cast<double>(std::get<0>(delta[i])) / 1e6,
                    static_cast<unsigned long long>(std::get<1>(delta[i])));
      out += buf;
    }
    return out;
  };
  return c;
}

/// A generated stub's descriptor table (written by StubElfWriter at repackage time), in the stub's own memory.
struct RbStubEntry {
  std::uint32_t name_off;    ///< from the table's start: the exported symbol (Java_..., JNI_OnLoad)
  std::uint32_t shorty_off;  ///< from the table's start: the JNI shorty after (env, this/class)
  std::uint32_t flags;
};
struct RbStubTable {
  std::uint32_t magic;  ///< kStubMagic
  std::uint32_t version;
  std::uint32_t lib_off;  ///< from the table's start: the 32-bit library's file name
  std::uint32_t count;
  RbStubEntry entries[1];
};
constexpr std::uint32_t kStubMagic = 0x54534252u;  // "RBST"
constexpr std::uint32_t kStubOnLoad = 1u;
constexpr std::uint32_t kStubNativeActivity = 4u;

/// The APK a stub was installed from: `<sourceDir>/lib/arm64/libX.so` -> `<sourceDir>/base.apk`.
std::string ApkOfStub(const void* addr_in_stub, std::string* lib) {
  Dl_info info{};
  if (dladdr(addr_in_stub, &info) == 0 || info.dli_fname == nullptr) return {};
  std::string path = info.dli_fname;
  // Loaded straight from the APK (extractNativeLibs=false): "<sourceDir>/base.apk!/lib/arm64-v8a/libX.so".
  if (const auto bang = path.find("!/"); bang != std::string::npos) {
    if (lib != nullptr) *lib = path.substr(path.rfind('/') + 1);
    return path.substr(0, bang);
  }
  const auto slash = path.rfind('/');
  if (lib != nullptr) *lib = slash == std::string::npos ? path : path.substr(slash + 1);
  for (int i = 0; i < 3 && !path.empty(); ++i) path.erase(path.rfind('/') == std::string::npos ? 0 : path.rfind('/'));
  return path.empty() ? std::string{} : path + "/base.apk";
}

}  // namespace

/// Where every export of a generated stub lands (through rb_stub_capture). JNI_OnLoad boots the library; a
/// Java_* entry runs its guest function through the inbound dispatcher.
extern "C" __attribute__((visibility("default"))) std::uint64_t rb_stub_dispatch(const void* tag, std::uint32_t index,
                                                                                 rb::runtime::CapturedArgs* args) {
  const auto* t = static_cast<const RbStubTable*>(tag);
  const char* base = static_cast<const char*>(tag);
  if (t == nullptr || t->magic != kStubMagic || t->version != 1 || index >= t->count) {
    __android_log_print(ANDROID_LOG_ERROR, kTag, "stub: export %u reached rb_stub_dispatch with a bad table", index);
    return 0;
  }
  const RbStubEntry& e = t->entries[index];
  const std::string lib = base + t->lib_off;
  const std::string name = base + e.name_off;
  if ((e.flags & kStubOnLoad) != 0) {  // JNI_OnLoad(JavaVM*, void*)
    auto* vm = reinterpret_cast<JavaVM*>(args->x[0]);
    CaptureOnLoadLoader(vm);
    const std::string apk = ApkOfStub(tag, nullptr);
    return static_cast<std::uint32_t>(rb_runtime_boot(vm, apk.c_str(), lib.c_str()));
  }
  if ((e.flags & kStubNativeActivity) != 0) {
    auto* activity = reinterpret_cast<ANativeActivity*>(args->x[0]);
    if (!activity) return 0;
    CaptureActivityLoader(*activity);
    if (activity->env->ExceptionCheck()) return 0;
    const std::string apk = ApkOfStub(tag, nullptr);
    rb_runtime_boot(activity->vm, apk.c_str(), lib.c_str());
    Platform& plat = P();
    const auto* module = plat.boot->module(lib);
    const auto fn = module ? module->FindExport(name) : std::nullopt;
    if (fn && plat.slots) {
      rb::launcher::StartNativeActivity(*plat.slots, *plat.boot, fn->tagged(), activity,
                                       reinterpret_cast<const void*>(args->x[1]), args->x[2]);
    } else {
      plat.boot->Live("native activity: " + lib + " could not supply " + name);
      ANativeActivity_finish(activity);
    }
    return 0;
  }
  // Resolve once per export; the result is kept (stubs never unload).
  static std::mutex cache_mu;
  static std::map<std::pair<const void*, std::uint32_t>, rb::runtime::InboundTarget> cache;
  rb::runtime::InboundTarget target;
  bool have = false;
  {
    std::lock_guard<std::mutex> lk(cache_mu);
    const auto it = cache.find({tag, index});
    if (it != cache.end()) {
      target = it->second;
      have = true;
    }
  }
  if (!have) {
    rb::host::Boot* boot = P().boot.get();
    const rb::loader::GuestModule* m = boot != nullptr ? boot->module(lib) : nullptr;
    const auto at = m != nullptr ? m->FindExport(name) : std::nullopt;
    if (!at || boot == nullptr || boot->inbound() == nullptr) {
      // ART only calls a native after its library loaded; a library whose boot failed is not published, so this is
      // the native that would have run in it — said by name, in the Java caller's stack trace.
      const std::string why = m == nullptr ? lib + " did not boot (its rb-report.txt says why)"
                                           : lib + " exports no " + name;
      __android_log_print(ANDROID_LOG_ERROR, kTag, "stub: %s: %s", name.c_str(), why.c_str());
      JNIEnv* env = reinterpret_cast<JNIEnv*>(args->x[0]);
      jclass c = env->FindClass("java/lang/UnsatisfiedLinkError");
      if (c != nullptr) env->ThrowNew(c, ("RetroBug: " + name + ": " + why).c_str());
      return 0;
    }
    target = rb::runtime::InboundTarget{at->tagged(), base + e.shorty_off, name};
    std::lock_guard<std::mutex> lk(cache_mu);
    cache[{tag, index}] = target;
  }
  rb::host::Boot* boot = P().boot.get();
  if (boot == nullptr || boot->inbound() == nullptr) return 0;
  return boot->inbound()->Dispatch(target, *args);
}

rb::runtime::GuestProcess* rb_runtime_process() {
  // Defined during a boot too: null until a scope finished booting, never waiting for the boot in progress.
  rb::host::Boot* boot = P().boot.get();
  return boot != nullptr ? boot->process() : nullptr;
}

extern "C" int rb_runtime_boot(JavaVM* vm, const char* apk_path, const char* lib_name) {
  const std::string lib = lib_name != nullptr ? lib_name : "";
  const std::string apk = apk_path != nullptr ? apk_path : "";
  Platform& p = P();
  {
    std::lock_guard<std::mutex> lk(p.mu);
    if (p.vm == nullptr) p.vm = vm;  // one VM per process: the first stub's
    if (!p.boot) {
      auto config = MakeConfig(p);
      const std::string identity = "engine: revision=" RB_ENGINE_REVISION " package=" + PackageName() +
                                   " requested_tier=" + std::to_string(config.ctor_tier) +
                                   " target_sdk=" + std::to_string(config.target_sdk);
      p.boot = std::make_unique<rb::host::Boot>(std::move(config));
      p.boot->Live(identity);
    }
  }
  const rb::host::BootResult res = p.boot->BootJavaLibraries(apk, lib);
  if (res.already) return JNI_VERSION_1_6;

  const std::string pkg = PackageName();
  if (pkg.empty()) {
    p.boot->Live("rb_runtime_boot: report not written — /proc/self/cmdline names no package");
    return JNI_VERSION_1_6;
  }
  const std::string dir = "/data/user/" + std::to_string(::getuid() / 100000) + "/" + pkg + "/files";
  ::mkdir(dir.c_str(), 0771);  // usually there already; a failure shows up as the fopen's below
  const std::string path = dir + "/rb-report.txt";
  FILE* f = std::fopen(path.c_str(), "wb");
  bool written = false;
  if (f != nullptr) {
    written = std::fwrite(res.report.data(), 1, res.report.size(), f) == res.report.size();
    written = std::fclose(f) == 0 && written;
  }
  if (written) {
    __android_log_print(ANDROID_LOG_INFO, kTag, "rb_runtime_boot: report -> %s", path.c_str());
  } else {
    __android_log_print(ANDROID_LOG_WARN, kTag, "rb_runtime_boot: could not write %s: %s", path.c_str(),
                        std::strerror(errno));
  }
  return JNI_VERSION_1_6;
}

/// The performance overlay's numbers (the repack's shim, com.retrobug.shim.Overlay, asks once a second): frames since
/// the last call, counted at eglSwapBuffers, and the guest instruction rate from the slice count (kSliceSteps per
/// slice). The thunk counts are read under HostSlots' counters lock (CallsOf); the slice count is a plain racy read,
/// which is all a readout needs.
extern "C" JNIEXPORT jstring JNICALL Java_com_retrobug_shim_Overlay_nativeStats(JNIEnv* env, jclass) {
  static std::uint64_t last_frames = 0, last_slices = 0;
  static bool last_swapped = false;
  static auto last = std::chrono::steady_clock::now();
  Platform& p = P();
  // Frames: the guest's eglSwapBuffers when it swaps itself; a game drawn through Java's GLSurfaceView swaps in Java,
  // so its glClear calls stand in (games clear once per frame, nearly always).
  std::uint64_t frames = 0, swaps = 0, clears = 0, slices = 0;
  if (p.slots) {
    swaps = p.slots->CallsOf("eglSwapBuffers");
    clears = p.slots->CallsOf("glClear");
  }
  const bool swapped = swaps != 0;
  frames = swapped ? swaps : clears;
  // The count switched from glClear to eglSwapBuffers (the game's first own swap): a new baseline, not a negative
  // or a wild difference between two unrelated counters.
  if (swapped != last_swapped || frames < last_frames) last_frames = frames;
  last_swapped = swapped;
  GuestProcess* proc = p.boot ? p.boot->process() : nullptr;
  if (proc) slices = proc->abi().slices();
  const auto now = std::chrono::steady_clock::now();
  const double dt = std::max(0.001, std::chrono::duration<double>(now - last).count());
  const double fps = static_cast<double>(frames - last_frames) / dt;
  const double mips = static_cast<double>(slices - last_slices) * rb::abi::AbiContext::kSliceSteps / dt / 1e6;
  last_frames = frames;
  last_slices = slices;
  last = now;
  char buf[96];
  // A Tier I slice counts IR steps, not guest instructions (AbiContext::kSliceSteps), so its rate is named as steps.
  std::snprintf(buf, sizeof buf, "%.0f fps \xc2\xb7 %.0f M %s/s \xc2\xb7 Tier %s", fps, mips,
                Tier() == 2 ? "instr" : "steps", Tier() == 2 ? "J" : "I");
  return env->NewStringUTF(buf);
}
