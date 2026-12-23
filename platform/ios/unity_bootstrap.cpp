// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
#include "unity_bootstrap.h"

#include "egl_shim.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <variant>
#include <utility>

#include "rb/host/boot.h"
#include "rb/java/android_base.h"
#include "rb/loader/apk_assets.h"
#include <fstream>

namespace rb::platform::ios {
struct UnityJavaTasks {
  using Clock = std::chrono::steady_clock;
  struct Task { int handler, runnable; Clock::time_point due; bool timing; };
  std::mutex mutex;
  std::deque<Task> pending;
  struct WebRequest { std::uint64_t id; std::u16string url; std::optional<WebReply> reply; };
  std::deque<WebRequest> web;
  struct Message { std::u16string object, method, value; };  ///< UnitySendMessage calls a Java plug-in owes
  std::deque<Message> messages;

  bool Post(int handler, int runnable, std::int64_t delay, bool timing = false) {
    if (runnable == 0) return false;
    std::lock_guard<std::mutex> lock(mutex);
    if (pending.size() >= 1024) return false;
    // Android delays are signed milliseconds. Clamp to what the host clock can represent.
    const auto now = Clock::now();
    const auto max = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - now).count();
    const auto due = now + std::chrono::milliseconds(std::clamp<std::int64_t>(delay, 0, max));
    const auto position = std::upper_bound(pending.begin(), pending.end(), due,
                                           [](auto time, const Task& task) { return time < task.due; });
    pending.insert(position, {handler, runnable, due, timing});
    return true;
  }
};

namespace {
constexpr char kPlayer[] = "com/unity3d/player/UnityPlayer";
constexpr char kActivity[] = "com/unity3d/player/UnityPlayerActivity";
constexpr char kActivitySig[] = "Landroid/app/Activity;";
constexpr char kSurface[] = "android/view/Surface";
constexpr char kIntent[] = "android/content/Intent";
constexpr char kBundle[] = "android/os/Bundle";
constexpr char kManager[] = "android/content/pm/PackageManager";
constexpr char kPackageInfo[] = "android/content/pm/PackageInfo";
constexpr char kPrefs[] = "android/content/SharedPreferences";
constexpr char kEditor[] = "android/content/SharedPreferences$Editor";
constexpr char kPlayerPrefs[] = "com/unity3d/player/PlayerPrefs";
constexpr char kMotion[] = "android/view/MotionEvent";
constexpr char kConnectivity[] = "android/net/ConnectivityManager";
constexpr char kNetworkInfo[] = "android/net/NetworkInfo";
constexpr char kDisplayManager[] = "android/hardware/display/DisplayManager";
constexpr char kDisplay[] = "android/view/Display";
constexpr char kTimingProxy[] = "rb/TimingProxy";
constexpr char kHandlerCallback[] = "android/os/Handler$Callback";
constexpr char kMessage[] = "android/os/Message";
constexpr char kFrameCallback[] = "android/view/Choreographer$FrameCallback";
constexpr char kChoreographer[] = "android/view/Choreographer";
constexpr char kRunnable[] = "java/lang/Runnable";
constexpr char kBridge[] = "bitter/jnibridge/JNIBridge";
constexpr char kReflection[] = "com/unity3d/player/ReflectionHelper";
constexpr char kAssetStream[] = "android/content/res/AssetManager$AssetInputStream";
constexpr char kBridgeInvoke[] = "invoke(JLjava/lang/Class;Ljava/lang/reflect/Method;[Ljava/lang/Object;)Ljava/lang/Object;";

using Java = java::TableJava;

void InstallLegacyFmod(Java& vm, const UnityBootstrap::JavaServices& services) {
  constexpr char device[] = "org/fmod/FMODAudioDevice";
  vm.DefineClass(device, "java/lang/Object");
  const auto inactive = [](Java&, int, const auto&) { return 0u; };
  for (const char* name : {"<init>", "close", "stop", "stopAudioRecord"}) {
    vm.DefineMethod(device, name, "()V", false, inactive);
  }
  const auto logged = std::make_shared<bool>(false);
  vm.DefineMethod(device, "start", "()V", false, [log = services.log, logged](Java&, int, const auto&) {
    if (!std::exchange(*logged, true) && log) log("audio: legacy FMOD Java device has no iOS PCM bridge");
    return 0u;
  });
  vm.DefineMethod(device, "isRunning", "()Z", false, inactive);
  vm.DefineMethod(device, "startAudioRecord", "(III)I", false,
                  [](Java&, int, const auto&) { return static_cast<std::uint32_t>(-1); });
}

void InstallApkAccess(Java& vm, const std::string& apk, const std::string& native_dir) {
  struct Stream {
    std::vector<std::uint8_t> bytes;
    std::size_t position = 0;
  };
  struct AssetState {
    std::unique_ptr<loader::ApkArchive> archive;
    std::map<int, Stream> streams;
  };
  const auto state = std::make_shared<AssetState>();
  // Unity asks the class loader for a path before calling dlopen. A lookup must
  // neither run library initializers nor fall back to a different guest ABI.
  vm.DefineMethod("java/lang/ClassLoader", "findLibrary", "(Ljava/lang/String;)Ljava/lang/String;", false,
                  [state, apk, native_dir](Java& j, int, const auto& args) -> Java::Ref {
    if (!native_dir.starts_with(apk + "/") || !args.at(0)) return 0;
    const auto name = j.GetStringChars(args.at(0));
    if (name.empty() || name.find_first_of(u"/\\") != std::u16string::npos ||
        name.find(u'\0') != std::u16string::npos) return 0;
    const auto dir = native_dir.ends_with('/') ? native_dir : native_dir + "/";
    if (std::any_of(name.begin(), name.end(), [](char16_t ch) { return ch > 0x7f; })) return 0;
    const auto filename = "lib" + std::string(name.begin(), name.end()) + ".so";
    std::string error;
    if (!state->archive) state->archive = loader::ApkArchive::Open(apk, &error);
    if (!state->archive || !state->archive->EntrySize(dir.substr(apk.size() + 1) + filename).value_or(0)) return 0;
    return j.NewString(std::filesystem::path(dir + filename).u16string());
  });
  vm.DefineClass("java/io/InputStream", "java/lang/Object");
  vm.DefineClass(kAssetStream, "java/io/InputStream");
  // Unity reads boot.config with Scanner(stream, "UTF-8").useDelimiter("\\A").next().
  // Only support the whole-stream pattern for APK assets.
  constexpr char scanner[] = "java/util/Scanner";
  vm.DefineClass(scanner, "java/lang/Object");
  vm.DefineClass("java/util/NoSuchElementException", "java/lang/RuntimeException");
  vm.DefineMethod(scanner, "<init>", "(Ljava/io/InputStream;Ljava/lang/String;)V", false,
                  [](Java& j, int self, const auto& args) {
    const auto charset = j.GetStringChars(args.at(1));
    if (charset != u"UTF-8" && charset != u"utf-8" && charset != u"UTF8" && charset != u"utf8") {
      j.SetPending("java/lang/IllegalArgumentException", "Unsupported asset scanner charset");
      return 0u;
    }
    j.PutField(self, "stream", j.ObjectOf(args.at(0)));
    return 0u;
  });
  vm.DefineMethod(scanner, "useDelimiter", "(Ljava/lang/String;)Ljava/util/Scanner;", false,
                  [](Java& j, int self, const auto& args) {
    const auto pattern = j.GetStringChars(args.at(0));
    j.PutField(self, "whole", pattern == u"\\A" || pattern == u"\\Z" || pattern == u"\\z");
    return j.MakeRef(self);
  });
  vm.DefineMethod(scanner, "next", "()Ljava/lang/String;", false,
                  [state](Java& j, int self, const auto&) -> Java::Ref {
    auto it = state->streams.find(static_cast<int>(j.FieldOf(self, "stream")));
    if (it == state->streams.end() || !j.FieldOf(self, "whole") || it->second.position >= it->second.bytes.size()) {
      j.SetPending("java/util/NoSuchElementException", "No whole asset available");
      return 0;
    }
    auto& stream = it->second;
    const auto text = stream.position == 0 ? java::DecodeUtf8(stream.bytes)
        : java::DecodeUtf8({stream.bytes.begin() + stream.position, stream.bytes.end()});
    stream.position = stream.bytes.size();
    return j.NewString(text);
  });
  vm.DefineMethod(scanner, "close", "()V", false, [state](Java& j, int self, const auto&) {
    state->streams.erase(static_cast<int>(j.FieldOf(self, "stream")));
    return 0u;
  });
  const auto open = [state, apk](Java& j, int, const auto& args) -> Java::Ref {
    const auto name = std::filesystem::path(j.GetStringChars(args.at(0))).generic_string();
    const auto entry = "assets/" + name;
    std::string error;
    if (!state->archive) state->archive = loader::ApkArchive::Open(apk, &error);
    const auto size = state->archive ? state->archive->EntrySize(entry) : std::nullopt;
    if (size && *size <= 64u * 1024 * 1024) {
      if (auto bytes = state->archive->Read(entry, &error)) {
        const auto ref = j.NewInstance(kAssetStream);
        state->streams.emplace(j.ObjectOf(ref), Stream{std::move(*bytes)});
        return ref;
      }
    }
    j.SetPending("java/io/FileNotFoundException", name);
    return 0;
  };
  vm.DefineClass("java/io/FileNotFoundException", "java/io/IOException");
  vm.DefineMethod("android/content/res/AssetManager", "open", "(Ljava/lang/String;)Ljava/io/InputStream;", false, open);
  vm.DefineMethod("android/content/res/AssetManager", "open", "(Ljava/lang/String;I)Ljava/io/InputStream;", false, open);
  vm.DefineMethod(kAssetStream, "read", "()I", false, [state](Java&, int self, const auto&) -> std::int32_t {
    const auto it = state->streams.find(self);
    if (it == state->streams.end() || it->second.position == it->second.bytes.size()) return -1;
    return it->second.bytes[it->second.position++];
  });
  const auto read_array = [state](Java& j, int self, const auto& args) -> std::int32_t {
    const auto length = j.GetArrayLength(args.at(0));
    const auto offset = args.size() == 1 ? 0 : static_cast<std::int32_t>(args.at(1));
    const auto count = args.size() == 1 ? length : static_cast<std::int32_t>(args.at(2));
    if (offset < 0 || count < 0 || offset > length || count > length - offset) {
      j.SetPending("java/lang/IndexOutOfBoundsException", "invalid asset read range");
      return -1;
    }
    if (count == 0) return 0;
    const auto it = state->streams.find(self);
    if (it == state->streams.end()) return -1;
    auto& source = it->second;
    const auto size = std::min<std::size_t>(count, source.bytes.size() - source.position);
    if (size == 0 || !j.SetArrayRegion('B', args.at(0), offset, size, source.bytes.data() + source.position)) return -1;
    source.position += size;
    return static_cast<std::int32_t>(size);
  };
  vm.DefineMethod(kAssetStream, "read", "([B)I", false, read_array);
  vm.DefineMethod(kAssetStream, "read", "([BII)I", false, read_array);
  vm.DefineMethod(kAssetStream, "available", "()I", false, [state](Java&, int self, const auto&) {
    const auto it = state->streams.find(self);
    return it == state->streams.end() ? 0 : it->second.bytes.size() - it->second.position;
  });
  vm.DefineMethod(kAssetStream, "close", "()V", false, [state](Java&, int self, const auto&) {
    state->streams.erase(self);
    return 0u;
  });
}

void PutObject(Java& vm, int object, const char* field, Java::Ref value) {
  vm.PutField(object, field, vm.ObjectOf(value));
}

void PutString(Java& vm, int object, const char* field, const std::u16string& text) {
  const auto value = vm.NewString(text);
  PutObject(vm, object, field, value);
  vm.DeleteLocalRef(value);
}

// APK assets remain available through AssetManager. There is no Play Core
// service on iOS and no separately installed pack directory to advertise.
void InstallAssetPacks(Java& vm) {
  constexpr char wrapper[] = "com/unity3d/player/AssetPackManagerWrapper";
  vm.DefineClass(wrapper, "java/lang/Object");
  const auto ref = vm.NewInstance(wrapper);
  const auto manager = vm.ObjectOf(ref);
  vm.DeleteLocalRef(ref);
  vm.DefineMethod(wrapper, "init", "(Landroid/content/Context;)Lcom/unity3d/player/AssetPackManagerWrapper;",
                  true, [manager](Java& j, int, const auto&) { return j.MakeRef(manager); });
  vm.DefineMethod(wrapper, "playCoreApiMissing", "()Z", false,
                  [](Java&, int, const auto&) { return 1u; });
  vm.DefineMethod(wrapper, "getAssetPackPath", "(Ljava/lang/String;)Ljava/lang/String;", false,
                  [](Java& j, int, const auto&) { return j.NewString(u""); });
}

void InstallIntent(Java& vm) {
  vm.DefineClass(kIntent, "java/lang/Object");
  vm.DefineField(kIntent, "ACTION_MAIN", "Ljava/lang/String;", true);
  const auto intent_class = vm.FindClass(kIntent);
  const auto action_main = vm.NewString(u"android.intent.action.MAIN");
  vm.SetField('L', true, intent_class, vm.GetFieldID(intent_class, "ACTION_MAIN", "Ljava/lang/String;", true),
              action_main);
  vm.DeleteLocalRef(action_main);
  vm.DeleteLocalRef(intent_class);
  vm.DefineMethod(kIntent, "addCategory", "(Ljava/lang/String;)Landroid/content/Intent;", false,
                  [](Java& j, int self, const auto& args) {
    PutObject(j, self, "category", args.at(0));
    return j.MakeRef(self);
  });
  vm.DefineMethod(kIntent, "addFlags", "(I)Landroid/content/Intent;", false,
                  [](Java& j, int self, const auto& args) {
    j.PutField(self, "flags", j.FieldOf(self, "flags") | args.at(0));
    return j.MakeRef(self);
  });
  vm.DefineField(kIntent, "action", "Ljava/lang/String;", false);
  vm.DefineField(kIntent, "package", "Ljava/lang/String;", false);
  vm.DefineMethod(kIntent, "<init>", "()V", false, [](Java&, int, const auto&) { return 0u; });
  vm.DefineMethod(kIntent, "<init>", "(Ljava/lang/String;)V", false, [](Java& j, int self, const auto& args) {
    PutObject(j, self, "action", args.at(0));
    return 0u;
  });
  vm.DefineMethod("android/app/Activity", "getIntent", "()Landroid/content/Intent;", false,
                  [](Java& j, int, const auto&) {
    const auto intent = j.NewInstance(kIntent);
    PutString(j, j.ObjectOf(intent), "action", u"android.intent.action.MAIN");
    return intent;
  });
  vm.DefineMethod("java/lang/Object", "toString", "()Ljava/lang/String;", false,
                  [](Java& j, int self, const auto&) {
    char identity[16];
    std::snprintf(identity, sizeof identity, "%x", static_cast<unsigned>(self));
    auto name = j.ObjectClassName(self);
    std::replace(name.begin(), name.end(), '/', '.');
    const std::string text = name + "@" + identity;
    return j.NewString(std::u16string(text.begin(), text.end()));
  });
  vm.DefineMethod(kIntent, "toString", "()Ljava/lang/String;", false, [](Java& j, int self, const auto&) {
    auto action = j.StringOf(static_cast<int>(j.FieldOf(self, "action")));
    auto package = j.StringOf(static_cast<int>(j.FieldOf(self, "package")));
    std::u16string text = u"Intent {";
    if (!action.empty()) text += u" act=" + action;
    if (!package.empty()) text += u" pkg=" + package;
    return j.NewString(text + u" }");
  });
  for (const auto& [name, field] : {std::pair{"getAction", "action"}, {"getPackage", "package"}}) {
    vm.DefineMethod(kIntent, name, "()Ljava/lang/String;", false, [field](Java& j, int self, const auto&) {
      return j.MakeRef(static_cast<int>(j.FieldOf(self, field)));
    });
  }
  vm.DefineMethod(kIntent, "getExtras", "()Landroid/os/Bundle;", false,
                  [](Java&, int, const auto&) { return 0u; });
  vm.DefineMethod(kIntent, "setPackage", "(Ljava/lang/String;)Landroid/content/Intent;", false,
                  [](Java& j, int self, const auto& args) {
    PutObject(j, self, "package", args.at(0));
    return j.MakeRef(self);
  });
}

void InstallPackageManager(Java& vm, const ApkIdentity& identity, const std::u16string& apk_path,
                           const UnityBootstrap::JavaServices& services) {
  const auto empty = [](Java&, int, const auto&) { return 0u; };
  vm.DefineClass(kBundle, "java/lang/Object");
  vm.DefineClass(kManager, "java/lang/Object");
  vm.DefineField(kManager, "GET_META_DATA", "I", true);
  // External Android activities are unavailable inside the guest.
  vm.DefineClass("java/util/List", "java/lang/Object");
  vm.DefineMethod("java/util/List", "isEmpty", "()Z", false,
                  [](Java& j, int self, const auto&) { return j.FieldOf(self, "size") == 0; });
  vm.DefineMethod("java/util/List", "size", "()I", false,
                  [](Java& j, int self, const auto&) { return j.FieldOf(self, "size"); });
  vm.DefineMethod(kManager, "queryIntentActivities", "(Landroid/content/Intent;I)Ljava/util/List;", false,
                  [](Java& j, int, const auto&) { return j.NewInstance("java/util/List"); });
  vm.DefineField(kManager, "GET_INTENT_FILTERS", "I", true);
  const auto manager = vm.FindClass(kManager);
  vm.SetField('I', true, manager, vm.GetFieldID(manager, "GET_INTENT_FILTERS", "I", true), 0x20);
  vm.SetField('I', true, manager, vm.GetFieldID(manager, "GET_META_DATA", "I", true), 0x80);
  for (const auto& [name, value] : {std::pair{"PERMISSION_GRANTED", 0u}, {"PERMISSION_DENIED", 0xffffffffu}}) {
    vm.DefineField(kManager, name, "I", true);
    vm.SetField('I', true, manager, vm.GetFieldID(manager, name, "I", true), value);
  }
  vm.DefineField(kManager, "FEATURE_AUDIO_LOW_LATENCY", "Ljava/lang/String;", true);
  const auto low_latency = vm.NewString(u"android.hardware.audio.low_latency");
  vm.SetField('L', true, manager, vm.GetFieldID(manager, "FEATURE_AUDIO_LOW_LATENCY", "Ljava/lang/String;", true),
              low_latency);
  vm.DeleteLocalRef(low_latency);
  vm.DeleteLocalRef(manager);
  vm.DefineClass(kPackageInfo, "java/lang/Object");
  vm.DefineClass("android/app/ApplicationErrorReport", "java/lang/Object");
  vm.DefineField(kPackageInfo, "packageName", "Ljava/lang/String;", false);
  vm.DefineField(kPackageInfo, "versionName", "Ljava/lang/String;", false);
  vm.DefineField(kPackageInfo, "versionCode", "I", false);
  vm.DefineField(kPackageInfo, "applicationInfo", "Landroid/content/pm/ApplicationInfo;", false);
  vm.DefineField("android/content/pm/PackageItemInfo", "metaData", "Landroid/os/Bundle;", false);
  for (const auto* name : {"publicSourceDir", "dataDir", "nativeLibraryDir"}) {
    vm.DefineField("android/content/pm/ApplicationInfo", name, "Ljava/lang/String;", false);
  }
  vm.DefineField("android/content/pm/ApplicationInfo", "targetSdkVersion", "I", false);
  vm.DefineField("android/content/pm/ApplicationInfo", "splitPublicSourceDirs", "[Ljava/lang/String;", false);
  vm.DefineMethod("android/content/Context", "getPackageManager", "()Landroid/content/pm/PackageManager;",
                  false, [](Java& j, int, const auto&) { return j.NewInstance(kManager); });
  // A sideloaded APK on iOS has neither a Play installer nor an Android error-report receiver.
  vm.DefineMethod(kManager, "getInstallerPackageName", "(Ljava/lang/String;)Ljava/lang/String;", false, empty);
  vm.DefineMethod(kManager, "resolveActivity", "(Landroid/content/Intent;I)Landroid/content/pm/ResolveInfo;",
                  false, empty);
  vm.DefineMethod(kManager, "hasSystemFeature", "(Ljava/lang/String;)Z", false, empty);
  vm.DefineMethod("android/app/ApplicationErrorReport", "getErrorReportReceiver",
                  "(Landroid/content/Context;Ljava/lang/String;I)Landroid/content/ComponentName;", true, empty);
  const auto metadata = std::make_shared<decltype(identity.metadata)>(identity.metadata);
  const auto lookup = [metadata](Java& j, int self, const auto& args) -> const decltype(metadata)::element_type::mapped_type* {
    if (!j.FieldOf(self, "manifest")) return nullptr;
    const auto key = j.GetStringChars(args.at(0));
    const auto value = metadata->find(key);
    return value == metadata->end() ? nullptr : &value->second;
  };
  vm.DefineMethod(kBundle, "containsKey", "(Ljava/lang/String;)Z", false,
                  [lookup](Java& j, int self, const auto& args) { return lookup(j, self, args) != nullptr; });
  for (const auto* sig : {"(Ljava/lang/String;)Z", "(Ljava/lang/String;Z)Z"}) {
    vm.DefineMethod(kBundle, "getBoolean", sig, false,
                    [lookup](Java& j, int self, const auto& args) -> std::uint64_t {
      const auto* value = lookup(j, self, args);
      if (value != nullptr) {
        if (const auto* boolean = std::get_if<bool>(value)) return *boolean;
      }
      return args.size() > 1 ? args.at(1) : 0;
    });
  }
  for (const auto* sig : {"(Ljava/lang/String;)I", "(Ljava/lang/String;I)I"}) {
    vm.DefineMethod(kBundle, "getInt", sig, false,
                    [lookup](Java& j, int self, const auto& args) -> std::uint64_t {
      const auto* value = lookup(j, self, args);
      if (value != nullptr) {
        if (const auto* integer = std::get_if<std::int32_t>(value)) return static_cast<std::uint32_t>(*integer);
      }
      return args.size() > 1 ? args.at(1) : 0;
    });
  }
  vm.DefineMethod(kBundle, "getString", "(Ljava/lang/String;)Ljava/lang/String;", false,
                  [lookup](Java& j, int self, const auto& args) -> Java::Ref {
    const auto* value = lookup(j, self, args);
    const auto* string = value != nullptr ? std::get_if<std::u16string>(value) : nullptr;
    return string != nullptr ? j.NewString(*string) : 0;
  });
  const std::u16string package(identity.package.begin(), identity.package.end());
  const auto data_dir = std::filesystem::path(services.data_dir).u16string();
  const auto lib_dir = std::filesystem::path(services.native_library_dir).u16string();
  const auto application_info = [package, apk_path, data_dir, lib_dir, metadata,
                                 target_sdk = identity.target_sdk](Java& j, bool include_metadata) {
    const auto info = j.NewInstance("android/content/pm/ApplicationInfo");
    int object = j.ObjectOf(info);
    PutString(j, object, "packageName", package);
    PutString(j, object, "sourceDir", apk_path);
    PutString(j, object, "publicSourceDir", apk_path);
    PutString(j, object, "dataDir", data_dir);
    PutString(j, object, "nativeLibraryDir", lib_dir);
    j.PutField(object, "targetSdkVersion", target_sdk);
    if (include_metadata && !metadata->empty()) {
      const auto bundle = j.NewInstance(kBundle);
      j.PutField(j.ObjectOf(bundle), "manifest", 1);
      PutObject(j, object, "metaData", bundle);
      j.DeleteLocalRef(bundle);
    }
    return info;
  };
  vm.DefineMethod("android/content/Context", "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;",
                  false, [application_info](Java& j, int, const auto&) { return application_info(j, true); });
  const auto get_application = [package, application_info](Java& j, int, const auto& args) -> Java::Ref {
    if (j.StringOf(j.ObjectOf(args.at(0))) != package) {
      j.SetPending("android/content/pm/PackageManager$NameNotFoundException", "package is not imported");
      return 0;
    }
    return application_info(j, (args.at(1) & 0x80) != 0);
  };
  vm.DefineMethod(kManager, "getApplicationInfo", "(Ljava/lang/String;I)Landroid/content/pm/ApplicationInfo;",
                  false, get_application);
  vm.DefineMethod(kManager, "getPackageInfo", "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;", false,
                  [get_application, package, identity](Java& j, int self, const auto& args) -> Java::Ref {
    const auto application = get_application(j, self, args);
    if (application == 0) return 0;
    const auto info = j.NewInstance(kPackageInfo);
    const auto object = j.ObjectOf(info);
    PutString(j, object, "packageName", package);
    PutString(j, object, "versionName", identity.version_name);
    j.PutField(object, "versionCode", identity.version_code);
    PutObject(j, object, "applicationInfo", application);
    j.DeleteLocalRef(application);
    return info;
  });
}

// What a Unity 3 engine asks its Java player about the device. None of the sensors, joysticks or vibration
// motor it lists exists here.
void InstallLegacyPlayerQueries(Java& vm) {
  const auto nothing = [](Java&, int, const auto&) { return 0u; };
  for (const auto& [name, sig] : {std::pair{"setOrientation", "(I)V"}, {"vibrate", "(I)V"}, {"setWakeLock", "(Z)V"},
                                  {"openURL", "(Ljava/lang/String;)V"}, {"setScreenSize", "(IIZ)V"},
                                  {"setHideInputField", "(Z)V"}, {"setGyroEnabled", "(Z)V"},
                                  {"setGyroUpdateDelay", "(I)V"}, {"setCompassEnabled", "(Z)V"},
                                  {"enableSensorCompensation", "(Z)V"}, {"getScreenOrientationAngle", "()I"},
                                  {"getOrientation", "()I"}, {"getInternetReachability", "()I"},
                                  {"getScreenTimeout", "()I"}, {"getGyroUpdateDelay", "()I"},
                                  {"vibrationSupported", "()Z"}, {"hasWakeLock", "()Z"},
                                  {"getIsGyroAvailable", "()Z"}, {"getIsGyroEnabled", "()Z"},
                                  {"isCompassEnabled", "()Z"}, {"isSensorCompensationEnabled", "()Z"}}) {
    vm.DefineMethod(kPlayer, name, sig, false, nothing);
  }
  vm.DefineMethod(kPlayer, "getDeviceOrientation", "()I", false, [](Java&, int, const auto&) { return 1u; });
  vm.DefineMethod(kPlayer, "getTotalMemory", "()I", false, [](Java&, int, const auto&) { return 2048u; });
  vm.DefineMethod(kPlayer, "getScreenDPI", "()F", false,
                  [](Java&, int, const auto&) { return std::bit_cast<std::uint32_t>(264.0f); });
  vm.DefineMethod(kPlayer, "getCPUType", "()Ljava/lang/String;", false,
                  [](Java& j, int, const auto&) { return j.NewString(u"ARMv7 VFPv3 NEON"); });
  vm.DefineMethod(kPlayer, "getDeviceUniqueIdentifier", "()Ljava/lang/String;", false,
                  [](Java& j, int, const auto&) { return j.NewString(u"retrobug"); });
  vm.DefineMethod(kPlayer, "getJoystickName", "(I)Ljava/lang/String;", false,
                  [](Java& j, int, const auto&) { return j.NewString(u""); });
  vm.DefineMethod(kPlayer, "getConnectedJoysticks", "()[I", false,
                  [](Java& j, int, const auto&) { return j.NewArray('I', 0, 0, 0); });
  vm.DefineMethod(kPlayer, "getJoystickAxes", "(I)[I", false,
                  [](Java& j, int, const auto&) { return j.NewArray('I', 0, 0, 0); });
  // These three are the activity's own answers.
  const auto from_activity = [](Java& j, const char* method, const char* sig) {
    const auto player = j.FindClass(kPlayer);
    const auto activity = j.GetField('L', true, player, j.GetFieldID(player, "currentActivity", kActivitySig, true));
    const auto context = j.FindClass("android/content/Context");
    return j.Call('L', false, activity, 0, j.GetMethodID(context, method, sig, false), {});
  };
  vm.DefineMethod(kPlayer, "getPackageName", "()Ljava/lang/String;", false, [from_activity](Java& j, int, const auto&) {
    return from_activity(j, "getPackageName", "()Ljava/lang/String;");
  });
  for (const auto& [name, getter] : {std::pair{"getFilesDir", "getFilesDir"}, {"getCacheDir", "getCacheDir"}}) {
    vm.DefineMethod(kPlayer, name, "()Ljava/lang/String;", false,
                    [from_activity, getter = std::string(getter)](Java& j, int, const auto&) {
      const auto file = from_activity(j, getter.c_str(), "()Ljava/io/File;");
      const auto file_class = j.FindClass("java/io/File");
      return j.Call('L', false, file, 0, j.GetMethodID(file_class, "getAbsolutePath", "()Ljava/lang/String;", false), {});
    });
  }
}

void InstallPlayerCallbacks(Java& vm, const UnityBootstrap::JavaServices& services) {
  const auto empty = [](Java&, int, const auto&) { return 0u; };
  // Unity caches these method IDs together. For services the shell cannot supply, report zero devices,
  // unavailable, or no result according to the method's return type.
  for (const auto& [name, sig] : {
           std::pair{"Location_IsServiceEnabledByUser", "()Z"}, {"getNumCameras", "()I"},
           {"initCamera", "(IIII)[I"}, {"isCameraFrontFacing", "(I)Z"}, {"getCameraOrientation", "(I)I"},
           {"installPresentationDisplay", "(I)Z"}, {"getSplashMode", "()I"},
           {"executeGLThreadJobs", "()V"}, {"disableLogger", "()V"},
           {"startActivityIndicator", "()V"}, {"stopActivityIndicator", "()V"}, {"setFullscreen", "(Z)V"},
           {"showVideoPlayer", "(Ljava/lang/String;IIIZII)Z"}, {"loadGoogleVR", "(ZZZ)J"},
           {"setGoogleVREnabled", "(Z)V"}, {"unloadGoogleVR", "()V"}, {"addPhoneCallListener", "()V"}}) {
    vm.DefineMethod(kPlayer, name, sig, false, empty);
  }
  for (const auto& [name, sig] : {
           std::pair{"showSoftInput", "(Ljava/lang/String;IZZZZLjava/lang/String;)V"},
           {"hideSoftInput", "()V"}, {"setSoftInputStr", "(Ljava/lang/String;)V"},
           {"showVideoPlayer", "(Ljava/lang/String;IIIZII)V"}, {"Location_SetDesiredAccuracy", "(F)V"},
           {"Location_SetDistanceFilter", "(F)V"}, {"Location_StartUpdatingLocation", "()V"},
           {"Location_StopUpdatingLocation", "()V"}, {"closeCamera", "(I)V"}, {"restartFMODAudioDevice", "()V"}}) {
    vm.DefineMethod(kPlayer, name, sig, false,
                    [name, log = services.log, reported = std::make_shared<std::atomic<bool>>(false)]
                    (Java&, int, const auto&) {
      if (log && !reported->exchange(true, std::memory_order_relaxed)) {
        log(std::string("unity: Android service unavailable: UnityPlayer.") + name);
      }
      return 0u;
    });
  }
  vm.DefineMethod(kPlayer, "kill", "()V", false, [shutdown = services.request_shutdown](Java&, int, const auto&) {
    if (shutdown) shutdown();
    return 0u;
  });
  vm.DefineClass("java/lang/UnsatisfiedLinkError", "java/lang/Error");
  for (bool absolute : {false, true}) {
    vm.DefineMethod("java/lang/System", absolute ? "load" : "loadLibrary", "(Ljava/lang/String;)V", true,
                    [absolute, load = services.load_library](Java& j, int, const auto& args) {
      auto name = j.StringOf(j.ObjectOf(args.at(0)));
      // Resolve only the basename inside the APK through the guest loader.
      // Never pass the guest path to the native iOS dynamic loader.
      if (absolute && name.starts_with(u"/")) name.erase(0, name.rfind(u'/') + 1);
      const bool valid = !name.empty() && name != u"." && name != u".." &&
          (!absolute || (name.starts_with(u"lib") && name.ends_with(u".so"))) &&
          name.find_first_not_of(u"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") ==
              std::u16string::npos;
      if (!valid || !load || !load(std::string(name.begin(), name.end()))) {
        const auto error = j.FindClass("java/lang/UnsatisfiedLinkError");
        j.ThrowNew(error, "Could not load Android plugin from APK");
        j.DeleteLocalRef(error);
      }
      return 0u;
    });
  }
  vm.DefineMethod(kPlayer, "loadLibrary", "(Ljava/lang/String;)Z", false,
                  [load = services.load_library, log = services.log](Java& j, int, const auto& args) {
    const auto name = j.StringOf(j.ObjectOf(args.at(0)));
    if (name.empty() || !std::all_of(name.begin(), name.end(), [](char16_t c) {
          return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') ||
                 c == u'_' || c == u'-' || c == u'.';
        })) {
      if (log) log("unity: loadLibrary received an empty or invalid library name");
      return false;
    }
    return load && load(std::string(name.begin(), name.end()));
  });
}

void InstallSystemServices(Java& vm, const UnityBootstrap::JavaServices& services) {
  constexpr char context[] = "android/content/Context";
  constexpr char manager[] = "android/os/PowerManager";
  constexpr char lock[] = "android/os/PowerManager$WakeLock";
  vm.DefineClass(manager, "java/lang/Object");
  vm.DefineClass(lock, "java/lang/Object");
  vm.DefineField(manager, "FULL_WAKE_LOCK", "I", true);
  const auto power_class = vm.FindClass(manager);
  vm.SetField('I', true, power_class, vm.GetFieldID(power_class, "FULL_WAKE_LOCK", "I", true), 0x1a);
  vm.DeleteLocalRef(power_class);
  const auto string_constant = [&](const char* owner, const char* key, const char16_t* value) {
    vm.DefineField(owner, key, "Ljava/lang/String;", true);
    const auto klass = vm.FindClass(owner);
    const auto text = vm.NewString(value);
    vm.SetField('L', true, klass, vm.GetFieldID(klass, key, "Ljava/lang/String;", true), text);
    vm.DeleteLocalRef(text);
    vm.DeleteLocalRef(klass);
  };
  string_constant(context, "VIBRATOR_SERVICE", u"vibrator");
  string_constant("android/provider/Settings$Secure", "ANDROID_ID", u"android_id");
  vm.DefineClass("android/os/Vibrator", "java/lang/Object");
  vm.DefineMethod("android/os/Vibrator", "hasVibrator", "()Z", false,
                  [](Java&, int, const auto&) { return 0u; });
  vm.DefineMethod("java/lang/System", "identityHashCode", "(Ljava/lang/Object;)I", true,
                  [](Java& j, int, const auto& args) { return static_cast<std::uint32_t>(j.ObjectOf(args.at(0))); });
  vm.DefineField(context, "POWER_SERVICE", "Ljava/lang/String;", true);
  vm.DefineField(context, "MODE_PRIVATE", "I", true);  // Android's value is zero.
  vm.DefineField(context, "BIND_AUTO_CREATE", "I", true);
  const auto cls = vm.FindClass(context);
  vm.SetField('I', true, cls, vm.GetFieldID(cls, "BIND_AUTO_CREATE", "I", true), 1);
  const auto power_field = vm.GetFieldID(cls, "POWER_SERVICE", "Ljava/lang/String;", true);
  const auto power = vm.NewString(u"power");
  vm.SetField('L', true, cls, power_field, power);
  vm.DeleteLocalRef(power);
  vm.DeleteLocalRef(cls);
  vm.DefineField(context, "DISPLAY_SERVICE", "Ljava/lang/String;", true);
  vm.DefineField(context, "TELEPHONY_SERVICE", "Ljava/lang/String;", true);
  vm.DefineField(context, "LOCATION_SERVICE", "Ljava/lang/String;", true);
  const auto display_context = vm.FindClass(context);
  const auto display_key = vm.NewString(u"display");
  vm.SetField('L', true, display_context,
              vm.GetFieldID(display_context, "DISPLAY_SERVICE", "Ljava/lang/String;", true), display_key);
  vm.DeleteLocalRef(display_key);
  const auto phone_key = vm.NewString(u"phone");
  vm.SetField('L', true, display_context,
              vm.GetFieldID(display_context, "TELEPHONY_SERVICE", "Ljava/lang/String;", true), phone_key);
  vm.DeleteLocalRef(phone_key);
  const auto location_key = vm.NewString(u"location");
  vm.SetField('L', true, display_context,
              vm.GetFieldID(display_context, "LOCATION_SERVICE", "Ljava/lang/String;", true), location_key);
  vm.DeleteLocalRef(location_key);
  vm.DefineField(context, "MEDIA_ROUTER_SERVICE", "Ljava/lang/String;", true);
  const auto router = vm.NewString(u"media_router");
  vm.SetField('L', true, display_context,
              vm.GetFieldID(display_context, "MEDIA_ROUTER_SERVICE", "Ljava/lang/String;", true), router);
  vm.DeleteLocalRef(router);
  vm.DeleteLocalRef(display_context);
  constexpr char activity_info[] = "android/content/pm/ActivityInfo";
  const auto orientation = vm.FindClass(activity_info);
  for (const auto& [name, value] : {std::pair{"SCREEN_ORIENTATION_SENSOR_LANDSCAPE", 6},
                                   {"SCREEN_ORIENTATION_SENSOR_PORTRAIT", 7},
                                   {"SCREEN_ORIENTATION_REVERSE_LANDSCAPE", 8},
                                   {"SCREEN_ORIENTATION_REVERSE_PORTRAIT", 9}}) {
    vm.DefineField(activity_info, name, "I", true);
    vm.SetField('I', true, orientation, vm.GetFieldID(orientation, name, "I", true), value);
  }
  vm.DeleteLocalRef(orientation);
  vm.DefineClass(kDisplayManager, "java/lang/Object");
  // The guest has a single fixed display. No hotplug notifications are generated.
  vm.DefineMethod(kDisplayManager, "registerDisplayListener",
                  "(Landroid/hardware/display/DisplayManager$DisplayListener;Landroid/os/Handler;)V", false,
                  [](Java&, int, const auto&) { return 0u; });
  vm.DefineMethod(kDisplayManager, "unregisterDisplayListener",
                  "(Landroid/hardware/display/DisplayManager$DisplayListener;)V", false,
                  [](Java&, int, const auto&) { return 0u; });
  vm.DefineClass("android/telephony/TelephonyManager", "java/lang/Object");
  for (const auto* method : {"getDeviceId", "getSubscriberId", "getSimSerialNumber", "getLine1Number",
                            "getNetworkOperatorName", "getNetworkOperator", "getNetworkCountryIso",
                            "getSimCountryIso", "getSimOperatorName"}) {
    vm.DefineMethod("android/telephony/TelephonyManager", method, "()Ljava/lang/String;", false,
                    [](Java& j, int, const auto&) { return j.NewString(u""); });
  }
  vm.DefineClass("android/Manifest$permission", "java/lang/Object");
  vm.DefineField("android/Manifest$permission", "READ_PHONE_STATE", "Ljava/lang/String;", true);
  const auto permissions = vm.FindClass("android/Manifest$permission");
  const auto read_phone = vm.NewString(u"android.permission.READ_PHONE_STATE");
  vm.SetField('L', true, permissions,
              vm.GetFieldID(permissions, "READ_PHONE_STATE", "Ljava/lang/String;", true), read_phone);
  vm.DeleteLocalRef(read_phone);
  vm.DeleteLocalRef(permissions);
  vm.DefineMethod("android/telephony/TelephonyManager", "getPhoneType", "()I", false,
                  [](Java&, int, const auto&) { return 0u; });
  vm.DefineClass(kDisplay, "java/lang/Object");
  vm.DefineClass("android/view/WindowManager", "java/lang/Object");
  vm.DefineClass("android/graphics/Point", "java/lang/Object");
  vm.DefineClass("android/util/DisplayMetrics", "java/lang/Object");
  for (const char* field : {"x", "y"}) vm.DefineField("android/graphics/Point", field, "I", false);
  for (const char* field : {"widthPixels", "heightPixels", "densityDpi"}) {
    vm.DefineField("android/util/DisplayMetrics", field, "I", false);
  }
  for (const char* field : {"density", "scaledDensity", "xdpi", "ydpi"}) {
    vm.DefineField("android/util/DisplayMetrics", field, "F", false);
  }
  const auto info = [display = services.display] {
    return display ? display() : UnityBootstrap::DisplayInfo{};
  };
  for (const char* owner : {"android/graphics/Point", "android/util/DisplayMetrics"}) {
    vm.DefineMethod(owner, "<init>", "()V", false, [](Java&, int, const auto&) { return 0u; });
  }
  for (const auto& [method, member] : {
           std::pair{"getRotation", &UnityBootstrap::DisplayInfo::rotation},
           {"getOrientation", &UnityBootstrap::DisplayInfo::rotation},
           {"getWidth", &UnityBootstrap::DisplayInfo::width},
           {"getHeight", &UnityBootstrap::DisplayInfo::height}}) {
    vm.DefineMethod(kDisplay, method, "()I", false,
                    [info, member](Java&, int, const auto&) { return info().*member; });
  }
  vm.DefineMethod(kDisplay, "getRefreshRate", "()F", false, [info](Java&, int, const auto&) {
    return std::bit_cast<std::uint32_t>(info().refresh_rate);
  });
  for (const auto* method : {"getSize", "getRealSize"}) {
    vm.DefineMethod(kDisplay, method, "(Landroid/graphics/Point;)V", false, [info](Java& j, int, const auto& args) {
      const auto size = info();
      const auto point = j.ObjectOf(args.at(0));
      j.PutField(point, "x", size.width);
      j.PutField(point, "y", size.height);
      return 0u;
    });
  }
  for (const auto* method : {"getMetrics", "getRealMetrics"}) {
    vm.DefineMethod(kDisplay, method, "(Landroid/util/DisplayMetrics;)V", false, [info](Java& j, int, const auto& args) {
      const auto data = info();
      const auto metrics = j.ObjectOf(args.at(0));
      j.PutField(metrics, "widthPixels", data.width);
      j.PutField(metrics, "heightPixels", data.height);
      j.PutField(metrics, "densityDpi", data.density_dpi);
      const auto dpi = static_cast<float>(data.density_dpi);
      for (const auto* name : {"density", "scaledDensity"}) {
        j.PutField(metrics, name, std::bit_cast<std::uint32_t>(dpi / 160.f));
      }
      for (const auto* name : {"xdpi", "ydpi"}) j.PutField(metrics, name, std::bit_cast<std::uint32_t>(dpi));
      return 0u;
    });
  }
  vm.DefineMethod("android/view/WindowManager", "getDefaultDisplay", "()Landroid/view/Display;", false,
                  [](Java& j, int, const auto&) { return j.NewInstance(kDisplay); });
  vm.DefineMethod("android/app/Activity", "getWindowManager", "()Landroid/view/WindowManager;", false,
                  [](Java& j, int, const auto&) { return j.NewInstance("android/view/WindowManager"); });
  vm.DefineMethod(kDisplayManager, "getDisplay", "(I)Landroid/view/Display;", false,
                  [](Java& j, int, const auto& args) { return args.at(0) == 0 ? j.NewInstance(kDisplay) : 0; });
  vm.DefineMethod(kDisplayManager, "getDisplays", "()[Landroid/view/Display;", false,
                  [](Java& j, int, const auto&) {
    const auto cls = j.FindClass(kDisplay);
    const auto primary = j.NewInstance(kDisplay);
    const auto all = j.NewArray('L', 1, cls, primary);
    j.DeleteLocalRef(cls);
    j.DeleteLocalRef(primary);
    return all;
  });
  vm.DefineMethod(kDisplayManager, "getDisplays", "(Ljava/lang/String;)[Landroid/view/Display;", false,
                  [](Java& j, int, const auto&) {
    const auto cls = j.FindClass(kDisplay);
    const auto all = j.NewArray('L', 0, cls, 0);
    j.DeleteLocalRef(cls);
    return all;
  });
  vm.DefineMethod(kDisplay, "getDisplayId", "()I", false, [](Java&, int, const auto&) { return 0u; });
  // Games ask this before anything else online. Saying no makes some of them stop at a "no network" box.
  vm.DefineClass(kConnectivity, "java/lang/Object");
  vm.DefineClass(kNetworkInfo, "java/lang/Object");
  vm.DefineField(context, "CONNECTIVITY_SERVICE", "Ljava/lang/String;", true);
  const auto context_class = vm.FindClass(context);
  const auto connectivity = vm.NewString(u"connectivity");
  vm.SetField('L', true, context_class,
              vm.GetFieldID(context_class, "CONNECTIVITY_SERVICE", "Ljava/lang/String;", true), connectivity);
  vm.DeleteLocalRef(connectivity);
  vm.DeleteLocalRef(context_class);
  vm.DefineMethod(kConnectivity, "getActiveNetworkInfo", "()Landroid/net/NetworkInfo;", false,
                  [](Java& j, int, const auto&) { return j.NewInstance(kNetworkInfo); });
  for (const auto* method : {"isConnected", "isAvailable", "isConnectedOrConnecting"}) {
    vm.DefineMethod(kNetworkInfo, method, "()Z", false, [](Java&, int, const auto&) { return 1u; });
  }
  vm.DefineMethod(kNetworkInfo, "getType", "()I", false, [](Java&, int, const auto&) { return 1u; });
  vm.DefineMethod(kNetworkInfo, "getTypeName", "()Ljava/lang/String;", false,
                  [](Java& j, int, const auto&) { return j.NewString(u"WIFI"); });
  vm.DefineMethod(context, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", false,
                  [](Java& j, int, const auto& args) {
    const auto service = j.StringOf(j.ObjectOf(args.at(0)));
    if (service == u"vibrator") return j.NewInstance("android/os/Vibrator");
    if (service == u"power") return j.NewInstance("android/os/PowerManager");
    if (service == u"display") return j.NewInstance(kDisplayManager);
    if (service == u"window") return j.NewInstance("android/view/WindowManager");
    if (service == u"phone") return j.NewInstance("android/telephony/TelephonyManager");
    if (service == u"connectivity") return j.NewInstance(kConnectivity);
    return Java::Ref{0};
  });
  for (const auto* method : {"checkCallingOrSelfPermission", "checkSelfPermission"}) {
    vm.DefineMethod(context, method, "(Ljava/lang/String;)I", false,
                    [](Java&, int, const auto&) { return static_cast<std::uint32_t>(-1); });
  }
  vm.DefineMethod(manager, "newWakeLock", "(ILjava/lang/String;)Landroid/os/PowerManager$WakeLock;", false,
                  [](Java& j, int, const auto&) { return j.NewInstance("android/os/PowerManager$WakeLock"); });
  vm.DefineMethod(lock, "isHeld", "()Z", false,
                  [](Java& j, int self, const auto&) { return j.FieldOf(self, "held") != 0; });
  for (const auto& [name, held] : {std::pair{"acquire", true}, {"release", false}}) {
    vm.DefineMethod(lock, name, "()V", false, [held](Java& j, int self, const auto&) {
      j.PutField(self, "held", held);
      return 0u;
    });
  }
}

struct Scalar {
  char type;
  std::uint64_t bits;
};
using Value = std::variant<Scalar, std::u16string>;
using Group = std::map<std::u16string, Value>;
using Groups = std::map<std::u16string, Group>;

// The preferences file: "RBP1", then (group, key, type, value) records until the end. Text is a 32-bit count of
// UTF-16 units and the units; type 'S' is followed by text and any other by eight bytes.
constexpr std::string_view kPreferencesMagic = "RBP1";

void SavePreferences(const std::string& path, const Groups& groups) {
  if (path.empty()) return;
  std::string out(kPreferencesMagic);
  const auto raw = [&out](const void* data, std::size_t size) { out.append(static_cast<const char*>(data), size); };
  const auto text = [&raw](const std::u16string& s) {
    const auto units = static_cast<std::uint32_t>(s.size());
    raw(&units, sizeof units);
    raw(s.data(), s.size() * sizeof(char16_t));
  };
  for (const auto& [name, group] : groups) {
    for (const auto& [key, value] : group) {
      text(name);
      text(key);
      if (const auto* scalar = std::get_if<Scalar>(&value)) {
        raw(&scalar->type, 1);
        raw(&scalar->bits, sizeof scalar->bits);
      } else {
        raw("S", 1);
        text(std::get<std::u16string>(value));
      }
    }
  }
  // Written beside the old file and moved over it, so a save cut short leaves the last good one.
  const auto fresh = path + ".new";
  {
    std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
    file.write(out.data(), static_cast<std::streamsize>(out.size()));
    file.flush();
    if (!file) return;
  }
  std::error_code ignored;
  std::filesystem::rename(fresh, path, ignored);
}

Groups LoadPreferences(const std::string& path) {
  Groups groups;
  if (path.empty()) return groups;
  std::ifstream file(path, std::ios::binary);
  const std::string in((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (!std::string_view(in).starts_with(kPreferencesMagic)) return groups;
  std::size_t at = kPreferencesMagic.size();
  const auto raw = [&](void* data, std::size_t size) {
    if (size > in.size() - at) return false;
    std::copy_n(in.data() + at, size, static_cast<char*>(data));
    at += size;
    return true;
  };
  const auto text = [&](std::u16string* s) {
    std::uint32_t units = 0;
    if (!raw(&units, sizeof units) || units > (in.size() - at) / sizeof(char16_t)) return false;
    s->resize(units);
    return raw(s->data(), units * sizeof(char16_t));
  };
  while (at < in.size()) {
    std::u16string name, key, string;
    Scalar scalar{};
    if (!text(&name) || !text(&key) || !raw(&scalar.type, 1)) break;
    if (scalar.type == 'S') {
      if (!text(&string)) break;
      groups[name][key] = std::move(string);
    } else {
      if (!raw(&scalar.bits, sizeof scalar.bits)) break;
      groups[name][key] = scalar;
    }
  }
  return groups;
}

void InstallPreferences(Java& vm, const std::string& path) {
  // Each game has its own file; its preference groups stay separate inside it.
  struct State {
    struct Edit {
      bool clear = false;
      std::map<std::u16string, std::optional<Value>> changes;
    };
    std::mutex mutex;
    Groups groups;
    std::map<int, Edit> editors;
    std::map<int, Group> snapshots;
  };
  const auto state = std::make_shared<State>();
  state->groups = LoadPreferences(path);
  const auto text = [](Java& j, Java::Ref ref) { return j.StringOf(j.ObjectOf(ref)); };
  const auto group = [](Java& j, int self) { return j.StringOf(static_cast<int>(j.FieldOf(self, "group"))); };
  constexpr char map[] = "java/util/Map";
  constexpr char hash_map[] = "java/util/HashMap";
  vm.DefineClass(map, "java/lang/Object");
  vm.DefineClass(hash_map, map);
  for (const auto& [name, method, sig] : {std::tuple{"Boolean", "booleanValue", "Z"},
       {"Long", "longValue", "J"}, {"Float", "floatValue", "F"}}) {
    const std::string boxed = std::string("java/lang/") + name;
    vm.DefineClass(boxed, "java/lang/Object");
    vm.DefineMethod(boxed, method, std::string("()") + sig, false,
                    [](Java& j, int self, const auto&) { return j.FieldOf(self, "value"); });
  }
  vm.DefineMethod(kPrefs, "getAll", "()Ljava/util/Map;", false, [state, group](Java& j, int self, const auto&) {
    const auto pref_name = group(j, self);
    const auto snapshot = j.NewInstance("java/util/HashMap");
    const auto key = j.ObjectOf(snapshot);
    std::lock_guard<std::mutex> lock(state->mutex);
    if (const auto values = state->groups.find(pref_name); values != state->groups.end()) {
      state->snapshots[key] = values->second;
    }
    return snapshot;
  });
  const auto map_size = [state](int self) {
    std::lock_guard<std::mutex> lock(state->mutex);
    const auto snapshot = state->snapshots.find(self);
    return snapshot == state->snapshots.end() ? std::size_t{0} : snapshot->second.size();
  };
  vm.DefineMethod(map, "size", "()I", false, [map_size](Java&, int self, const auto&) { return map_size(self); });
  vm.DefineMethod(map, "isEmpty", "()Z", false, [map_size](Java&, int self, const auto&) { return map_size(self) == 0; });
  const auto lookup = [state, text](Java& j, int self, const auto& args) -> std::optional<Value> {
    const auto key = text(j, args.at(0));
    std::lock_guard<std::mutex> lock(state->mutex);
    if (const auto snap = state->snapshots.find(self); snap != state->snapshots.end()) {
      if (const auto entry = snap->second.find(key); entry != snap->second.end()) return entry->second;
    }
    return std::nullopt;
  };
  for (const char* sig : {"()V", "(I)V"}) {
    vm.DefineMethod(hash_map, "<init>", sig, false, [](Java&, int, const auto&) { return 0u; });
  }
  vm.DefineMethod(map, "put", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;", false,
                  [state, text](Java& j, int self, const auto& args) {
    const auto key = text(j, args.at(0));
    const auto value = text(j, args.at(1));
    std::lock_guard<std::mutex> lock(state->mutex);
    state->snapshots[self][key] = value;
    return 0u;
  });
  vm.DefineMethod(map, "containsKey", "(Ljava/lang/Object;)Z", false,
                  [lookup](Java& j, int self, const auto& args) { return lookup(j, self, args).has_value(); });
  vm.DefineMethod(map, "get", "(Ljava/lang/Object;)Ljava/lang/Object;", false,
                  [lookup](Java& j, int self, const auto& args) -> Java::Ref {
    const auto value = lookup(j, self, args);
    if (!value) return 0;
    if (const auto* string = std::get_if<std::u16string>(&*value)) return j.NewString(*string);
    const auto scalar = std::get<Scalar>(*value);
    const auto type = scalar.type == 'Z' ? "Boolean" : scalar.type == 'J' ? "Long" :
                      scalar.type == 'F' ? "Float" : "Integer";
    const auto boxed = j.NewInstance(std::string("java/lang/") + type);
    j.PutField(j.ObjectOf(boxed), "value", scalar.bits);
    return boxed;
  });
  vm.DefineMethod("android/content/Context", "getSharedPreferences",
                  "(Ljava/lang/String;I)Landroid/content/SharedPreferences;", false,
                  [](Java& j, int, const auto& args) {
    const auto prefs = j.NewInstance(kPrefs);
    PutObject(j, j.ObjectOf(prefs), "group", args.at(0));
    return prefs;
  });
  vm.DefineMethod(kPrefs, "edit", "()Landroid/content/SharedPreferences$Editor;", false,
                  [](Java& j, int self, const auto&) {
    const auto editor = j.NewInstance(kEditor);
    j.PutField(j.ObjectOf(editor), "group", j.FieldOf(self, "group"));
    return editor;
  });
  vm.DefineMethod(kPrefs, "contains", "(Ljava/lang/String;)Z", false,
                  [state, text, group](Java& j, int self, const auto& args) {
    const auto name = group(j, self), key = text(j, args.at(0));
    std::lock_guard<std::mutex> lock(state->mutex);
    const auto found = state->groups.find(name);
    return found != state->groups.end() && found->second.contains(key);
  });
  constexpr const char* primitives[][2] = {{"Int", "I"}, {"Boolean", "Z"}, {"Float", "F"}, {"Long", "J"}};
  const auto install_value = [&](const std::string& name, const std::string& sig, bool string) {
    vm.DefineMethod(kPrefs, "get" + name, "(Ljava/lang/String;" + sig + ")" + sig, false,
                    [state, text, group, string, type = sig[0]](Java& j, int self, const auto& args) -> std::uint64_t {
      const auto name = group(j, self), key = text(j, args.at(0));
      std::optional<Value> value;
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        const auto found = state->groups.find(name);
        if (found != state->groups.end()) {
          if (const auto item = found->second.find(key); item != found->second.end()) value = item->second;
        }
      }
      if (!value) return args.at(1);
      if (string && std::holds_alternative<std::u16string>(*value)) return j.NewString(std::get<std::u16string>(*value));
      if (!string) {
        if (const auto* scalar = std::get_if<Scalar>(&*value); scalar && scalar->type == type) return scalar->bits;
      }
      j.SetPending("java/lang/ClassCastException", "SharedPreferences value has the wrong type");
      return 0;
    });
    vm.DefineMethod(kEditor, "put" + name, "(Ljava/lang/String;" + sig + ")Landroid/content/SharedPreferences$Editor;",
                    false, [state, text, string, type = sig[0]](Java& j, int self, const auto& args) {
      const auto key = text(j, args.at(0));
      const auto raw = args.at(1);
      std::optional<Value> value;
      if (!string) value = Scalar{type, raw};
      else if (raw != 0) value = text(j, raw);
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->editors[self].changes[key] = std::move(value);
      }
      return j.MakeRef(self);
    });
  };
  for (const auto& [name, sig] : primitives) install_value(name, sig, false);
  install_value("String", "Ljava/lang/String;", true);
  vm.DefineMethod(kEditor, "remove", "(Ljava/lang/String;)Landroid/content/SharedPreferences$Editor;", false,
                  [state, text](Java& j, int self, const auto& args) {
    const auto key = text(j, args.at(0));
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->editors[self].changes[key] = std::nullopt;
    }
    return j.MakeRef(self);
  });
  vm.DefineMethod(kEditor, "clear", "()Landroid/content/SharedPreferences$Editor;", false,
                  [state](Java& j, int self, const auto&) {
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->editors[self].clear = true;
    }
    return j.MakeRef(self);
  });
  const auto commit = [state, group, path](Java& j, int self, const auto&) {
    const auto name = group(j, self);
    std::lock_guard<std::mutex> lock(state->mutex);
    if (const auto edit = state->editors.find(self); edit != state->editors.end()) {
      auto& values = state->groups[name];
      if (edit->second.clear) values.clear();
      for (auto& [key, value] : edit->second.changes) {
        if (value) values[key] = std::move(*value);
        else values.erase(key);
      }
      state->editors.erase(edit);
      SavePreferences(path, state->groups);
    }
    return 1u;
  };
  vm.DefineMethod(kEditor, "commit", "()Z", false, commit);
  vm.DefineMethod(kEditor, "apply", "()V", false, commit);

  // Unity 3 reads and writes them through a class of its own instead.
  vm.DefineClass(kPlayerPrefs, "java/lang/Object");
  const std::u16string own = u"playerprefs";
  const auto define = [&](const std::string& name, const std::string& sig, char type) {
    vm.DefineMethod(kPlayerPrefs, "Get" + name, "(Ljava/lang/String;" + sig + ")" + sig, false,
                    [state, text, own, type](Java& j, int, const auto& args) -> std::uint64_t {
      const auto key = text(j, args.at(0));
      std::optional<Value> value;
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        const auto& values = state->groups[own];
        if (const auto item = values.find(key); item != values.end()) value = item->second;
      }
      if (value && type == 'S' && std::holds_alternative<std::u16string>(*value)) {
        return j.NewString(std::get<std::u16string>(*value));
      }
      if (value && type != 'S') {
        if (const auto* scalar = std::get_if<Scalar>(&*value); scalar && scalar->type == type) return scalar->bits;
      }
      return args.at(1);
    });
    vm.DefineMethod(kPlayerPrefs, "Set" + name, "(Ljava/lang/String;" + sig + ")Z", false,
                    [state, text, own, path, type](Java& j, int, const auto& args) {
      const auto key = text(j, args.at(0));
      Value value = Scalar{type, args.at(1)};
      if (type == 'S') value = args.at(1) == 0 ? std::u16string{} : text(j, args.at(1));
      std::lock_guard<std::mutex> lock(state->mutex);
      state->groups[own][key] = std::move(value);
      SavePreferences(path, state->groups);
      return 1u;
    });
  };
  define("Int", "I", 'I');
  define("Float", "F", 'F');
  define("String", "Ljava/lang/String;", 'S');
  vm.DefineMethod(kPlayerPrefs, "HasKey", "(Ljava/lang/String;)Z", false, [state, text, own](Java& j, int, const auto& args) {
    const auto key = text(j, args.at(0));
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->groups[own].contains(key);
  });
  vm.DefineMethod(kPlayerPrefs, "DeleteKey", "(Ljava/lang/String;)V", false,
                  [state, text, own, path](Java& j, int, const auto& args) {
    const auto key = text(j, args.at(0));
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->groups[own].erase(key) != 0) SavePreferences(path, state->groups);
    return 0u;
  });
  vm.DefineMethod(kPlayerPrefs, "DeleteAll", "()V", false, [state, own, path](Java&, int, const auto&) {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->groups[own].clear();
    SavePreferences(path, state->groups);
    return 0u;
  });
  vm.DefineMethod(kPlayerPrefs, "Sync", "()V", false, [](Java&, int, const auto&) { return 0u; });
}

void InstallServiceConnection(Java& vm, const UnityBootstrap::JavaServices& services) {
  vm.DefineClass(kBridge, "java/lang/Object");
  vm.DefineClass(kHandlerCallback, "java/lang/Object");
  const auto dispatch_message = [](Java& j, int self, const auto& args) {
    const auto handle = j.FieldOf(self, "nativeHandle");
    if (!handle) return false;
    const auto cls = j.FindClass(kHandlerCallback);
    const auto method = j.GetMethodID(cls, "handleMessage", "(Landroid/os/Message;)Z", false);
    const auto reflected = j.ToReflected(cls, method, false, false);
    const auto object = j.FindClass("java/lang/Object");
    const auto params = j.NewArray('L', 1, object, args.at(0));
    const auto result = j.CallNative(kBridge, kBridgeInvoke, {handle, cls, reflected, params});
    const bool handled = j.FieldOf(j.ObjectOf(result), "value") != 0;
    for (auto ref : {params, object, reflected, cls}) j.DeleteLocalRef(ref);
    j.DeleteLocalRef(result);
    return handled;
  };
  vm.DefineClass(kFrameCallback, "java/lang/Object");
  // The same native proxy can receive Handler messages and frame ticks.
  vm.DefineClass(kTimingProxy, kFrameCallback);
  for (const auto* type : {kTimingProxy, kHandlerCallback}) {
    vm.DefineMethod(type, "handleMessage", "(Landroid/os/Message;)Z", false, dispatch_message);
  }
  vm.DefineMethod(kFrameCallback, "doFrame", "(J)V", false, [](Java& j, int self, const auto& args) {
    const auto handle = j.FieldOf(self, "nativeHandle");
    if (!handle) return 0u;
    const auto cls = j.FindClass(kFrameCallback);
    const auto method = j.GetMethodID(cls, "doFrame", "(J)V", false);
    const auto reflected = j.ToReflected(cls, method, false, false);
    const auto time = j.NewInstance("java/lang/Long");
    j.PutField(j.ObjectOf(time), "value", args.at(0));
    const auto object = j.FindClass("java/lang/Object");
    const auto params = j.NewArray('L', 1, object, time);
    const auto result = j.CallNative(kBridge, kBridgeInvoke, {handle, cls, reflected, params});
    for (auto ref : {params, object, time, reflected, cls}) j.DeleteLocalRef(ref);
    j.DeleteLocalRef(result);
    return 0u;
  });
  vm.DefineClass(kRunnable, "java/lang/Object");
  vm.DefineClass("android/content/ServiceConnection", "java/lang/Object");
  const auto proxy = [](Java& j, Java::Ref requested, std::uint64_t handle) -> Java::Ref {
    const auto name = j.ClassName(j.ObjectOf(requested));
    if (name != "android/content/ServiceConnection" && name != kRunnable &&
        name != kFrameCallback && name != kHandlerCallback) return 0;
    const auto result = j.NewInstance(name);
    j.PutField(j.ObjectOf(result), "nativeHandle", handle);
    return result;
  };
  // Android services are unavailable. Unity can still create its ServiceConnection before bindService returns false.
  // ReflectionHelper dispatches by name. Preserve the descriptor as well as
  // the handle, since even small values can belong to a long-signature proxy.
  const auto wide_proxy = [proxy](Java& j, Java::Ref cls, std::uint64_t handle) {
    const auto ref = proxy(j, cls, handle);
    if (ref) j.PutField(j.ObjectOf(ref), "unityProxy", 2);
    return ref;
  };
  vm.DefineMethod(kReflection, "newProxyInstance", "(JLjava/lang/Class;)Ljava/lang/Object;", true,
                  [wide_proxy](Java& j, int, const auto& args) {
    return wide_proxy(j, args.at(1), args.at(0));
  });
  vm.DefineMethod(kReflection, "newProxyInstance", "(J[Ljava/lang/Class;)Ljava/lang/Object;", true,
                  [wide_proxy](Java& j, int, const auto& args) -> Java::Ref {
    if (j.GetArrayLength(args.at(1)) != 1) return 0;
    const auto cls = j.GetObjectArrayElement(args.at(1), 0);
    const auto ref = wide_proxy(j, cls, args.at(0));
    j.DeleteLocalRef(cls);
    return ref;
  });
  const auto unity_proxy = [proxy](Java& j, Java::Ref cls, std::uint64_t handle) {
    const auto ref = proxy(j, cls, static_cast<std::uint32_t>(handle));
    if (ref) j.PutField(j.ObjectOf(ref), "unityProxy", 1);
    return ref;
  };
  vm.DefineMethod(kReflection, "newProxyInstance", "(ILjava/lang/Class;)Ljava/lang/Object;", true,
                  [unity_proxy](Java& j, int, const auto& args) {
    return unity_proxy(j, args.at(1), args.at(0));
  });
  vm.DefineMethod(kReflection, "newProxyInstance", "(I[Ljava/lang/Class;)Ljava/lang/Object;", true,
                  [unity_proxy](Java& j, int, const auto& args) -> Java::Ref {
    if (j.GetArrayLength(args.at(1)) != 1) return 0;
    const auto cls = j.GetObjectArrayElement(args.at(1), 0);
    const auto ref = unity_proxy(j, cls, args.at(0));
    j.DeleteLocalRef(cls);
    return ref;
  });
  vm.DefineMethod(kBridge, "newInterfaceProxy", "(JLjava/lang/Class;)Ljava/lang/Object;", true,
                  [proxy](Java& j, int, const auto& args) { return proxy(j, args.at(1), args.at(0)); });
  vm.DefineMethod(kBridge, "newInterfaceProxy", "(J[Ljava/lang/Class;)Ljava/lang/Object;", true,
                  [proxy, log = services.log](Java& j, int, const auto& args) -> Java::Ref {
    if (j.GetArrayLength(args.at(1)) == 2) {
      const auto a = j.GetObjectArrayElement(args.at(1), 0);
      const auto b = j.GetObjectArrayElement(args.at(1), 1);
      const auto first = j.ClassName(j.ObjectOf(a));
      const auto second = j.ClassName(j.ObjectOf(b));
      if (log) log("Unity proxy interfaces: " + first + ", " + second);
      j.DeleteLocalRef(a);
      j.DeleteLocalRef(b);
      if ((first == kFrameCallback && second == kHandlerCallback) ||
          (second == kFrameCallback && first == kHandlerCallback)) {
        const auto result = j.NewInstance(kTimingProxy);
        j.PutField(j.ObjectOf(result), "nativeHandle", args.at(0));
        return result;
      }
      return 0;
    }
    if (j.GetArrayLength(args.at(1)) != 1) return 0;
    const auto requested = j.GetObjectArrayElement(args.at(1), 0);
    const auto result = proxy(j, requested, args.at(0));
    j.DeleteLocalRef(requested);
    return result;
  });
  const auto empty = [](Java&, int, const auto&) { return 0u; };
  vm.DefineMethod(kBridge, "disableInterfaceProxy", "(Ljava/lang/Object;)V", true,
                  [](Java& j, int, const auto& args) {
    j.PutField(j.ObjectOf(args.at(0)), "nativeHandle", 0);
    return 0u;
  });
  vm.DefineMethod(kRunnable, "run", "()V", false, [](Java& j, int self, const auto&) {
    const auto handle = j.FieldOf(self, "nativeHandle");
    if (handle == 0) return 0u;
    if (const auto kind = j.FieldOf(self, "unityProxy")) {
      const auto method = j.NewString(u"run");
      const auto result = j.CallNative(kReflection,
          kind == 2 ? "nativeProxyInvoke(JLjava/lang/String;[Ljava/lang/Object;)Ljava/lang/Object;"
                    : "nativeProxyInvoke(ILjava/lang/String;[Ljava/lang/Object;)Ljava/lang/Object;",
          {handle, method, 0});
      j.DeleteLocalRef(result);
      j.DeleteLocalRef(method);
      return 0u;
    }
    const auto cls = j.FindClass(kRunnable);
    const auto method = j.GetMethodID(cls, "run", "()V", false);
    const auto reflected = j.ToReflected(cls, method, false, false);
    const auto result = j.CallNative(kBridge, kBridgeInvoke, {handle, cls, reflected, 0});
    j.DeleteLocalRef(result);
    j.DeleteLocalRef(reflected);
    j.DeleteLocalRef(cls);
    return 0u;
  });
  vm.DefineMethod("android/content/Context", "bindService",
                  "(Landroid/content/Intent;Landroid/content/ServiceConnection;I)Z", false, empty);
  vm.DefineMethod("android/content/Context", "unbindService", "(Landroid/content/ServiceConnection;)V", false, empty);
}

void InstallMainLooper(Java& vm, const std::shared_ptr<UnityJavaTasks>& tasks) {
  constexpr char looper[] = "android/os/Looper";
  constexpr char handler[] = "android/os/Handler";
  vm.DefineClass(looper, "java/lang/Object");
  vm.DefineClass(handler, "java/lang/Object");
  const auto main_ref = vm.NewInstance(looper);
  const auto main = vm.ObjectOf(main_ref);
  vm.DeleteLocalRef(main_ref);
  for (const char* method : {"getMainLooper", "myLooper"}) {
    vm.DefineMethod(looper, method, "()Landroid/os/Looper;", true,
                    [main](Java& j, int, const auto&) { return j.MakeRef(main); });
  }
  // Unity waits for its timing handler during nativeRender. Model a distinct
  // looper whose callbacks can run while the render thread is waiting.
  constexpr char worker[] = "android/os/HandlerThread";
  vm.DefineClass("java/lang/Thread", "java/lang/Object");
  vm.DefineClass(worker, "java/lang/Thread");
  for (const auto* sig : {"(Ljava/lang/String;)V", "(Ljava/lang/String;I)V"}) {
    vm.DefineMethod(worker, "<init>", sig, false, [](Java& j, int self, const auto& args) {
      PutObject(j, self, "name", args.at(0));
      return 0u;
    });
  }
  vm.DefineMethod("java/lang/Thread", "start", "()V", false, [](Java& j, int self, const auto&) {
    if (j.ObjectClassName(self) == "android/os/HandlerThread" && !j.FieldOf(self, "looper")) {
      const auto ref = j.NewInstance("android/os/Looper");
      j.PutField(j.ObjectOf(ref), "worker", 1);
      PutObject(j, self, "looper", ref);
      j.DeleteLocalRef(ref);
    }
    return 0u;
  });
  vm.DefineMethod(worker, "getLooper", "()Landroid/os/Looper;", false,
                  [](Java& j, int self, const auto&) { return j.MakeRef(j.FieldOf(self, "looper")); });
  for (const auto* name : {"quit", "quitSafely"}) {
    vm.DefineMethod(worker, name, "()Z", false, [](Java& j, int self, const auto&) {
      const bool active = j.FieldOf(self, "looper") != 0;
      j.PutField(self, "looper", 0);
      return active;
    });
  }
  vm.DefineClass(kChoreographer, "java/lang/Object");
  const auto timing = vm.NewInstance(kChoreographer);
  const auto clock = vm.ObjectOf(timing);
  vm.DeleteLocalRef(timing);
  vm.DefineMethod(kChoreographer, "getInstance", "()Landroid/view/Choreographer;", true,
                  [clock](Java& j, int, const auto&) { return j.MakeRef(clock); });
  for (const auto delayed : {false, true}) {
    vm.DefineMethod(kChoreographer, delayed ? "postFrameCallbackDelayed" : "postFrameCallback",
                    delayed ? "(Landroid/view/Choreographer$FrameCallback;J)V"
                            : "(Landroid/view/Choreographer$FrameCallback;)V", false,
                    [tasks, delayed](Java& j, int self, const auto& args) {
      const auto delay = delayed ? static_cast<std::int64_t>(args.at(1)) : 0;
      tasks->Post(self, j.ObjectOf(args.at(0)), std::max<std::int64_t>(16, delay), true);
      return 0u;
    });
  }
  vm.DefineMethod(kChoreographer, "removeFrameCallback", "(Landroid/view/Choreographer$FrameCallback;)V", false,
                  [tasks](Java& j, int self, const auto& args) {
    const auto callback = j.ObjectOf(args.at(0));
    std::lock_guard<std::mutex> lock(tasks->mutex);
    std::erase_if(tasks->pending, [&](const auto& task) { return task.handler == self && task.runnable == callback; });
    return 0u;
  });
  vm.DefineMethod(handler, "<init>", "()V", false, [main](Java& j, int self, const auto&) {
    j.PutField(self, "looper", main);
    return 0u;
  });
  vm.DefineMethod(handler, "<init>", "(Landroid/os/Looper;)V", false,
                  [](Java& j, int self, const auto& args) { PutObject(j, self, "looper", args.at(0)); return 0u; });
  vm.DefineMethod(handler, "<init>", "(Landroid/os/Looper;Landroid/os/Handler$Callback;)V", false,
                  [](Java& j, int self, const auto& args) {
    PutObject(j, self, "looper", args.at(0));
    PutObject(j, self, "callback", args.at(1));
    return 0u;
  });
  vm.DefineClass(kMessage, "java/lang/Object");
  vm.DefineField(kMessage, "what", "I", false);
  vm.DefineMethod(handler, "obtainMessage", "(I)Landroid/os/Message;", false,
                  [](Java& j, int self, const auto& args) {
    const auto message = j.NewInstance(kMessage);
    j.PutField(j.ObjectOf(message), "what", args.at(0));
    j.PutField(j.ObjectOf(message), "target", self);
    return message;
  });
  const auto deliver = [](Java& j, int self, const auto&) {
    const auto target = j.FieldOf(self, "target");
    const auto callback = j.MakeRef(j.FieldOf(target, "callback"));
    if (callback) {
      const auto cls = j.GetObjectClass(callback);
      const auto handle = j.GetMethodID(cls, "handleMessage", "(Landroid/os/Message;)Z", false);
      const auto message = j.MakeRef(self);
      if (handle) j.Call('Z', false, callback, 0, handle, {message});
      j.DeleteLocalRef(message);
      j.DeleteLocalRef(cls);
      j.DeleteLocalRef(callback);
    }
    return 0u;
  };
  vm.DefineMethod(kMessage, "run", "()V", false, deliver);
  vm.DefineMethod(kMessage, "sendToTarget", "()V", false, [tasks, deliver](Java& j, int self, const auto& args) {
    const auto target = j.FieldOf(self, "target");
    if (j.FieldOf(j.FieldOf(target, "looper"), "worker")) {
      // The sender still owns its mutex. Deliver only on the timing looper.
      tasks->Post(target, self, 0, true);
      return 0u;
    }
    return deliver(j, self, args);
  });
  vm.DefineMethod(handler, "getLooper", "()Landroid/os/Looper;", false,
                  [](Java& j, int self, const auto&) { return j.MakeRef(j.FieldOf(self, "looper")); });
  vm.DefineMethod(handler, "post", "(Ljava/lang/Runnable;)Z", false, [tasks](Java& j, int self, const auto& args) {
    const bool timing = j.FieldOf(j.FieldOf(self, "looper"), "worker") != 0;
    return tasks->Post(self, j.ObjectOf(args.at(0)), 0, timing);
  });
  vm.DefineMethod(handler, "postDelayed", "(Ljava/lang/Runnable;J)Z", false,
                  [tasks](Java& j, int self, const auto& args) {
    const bool timing = j.FieldOf(j.FieldOf(self, "looper"), "worker") != 0;
    return tasks->Post(self, j.ObjectOf(args.at(0)), static_cast<std::int64_t>(args.at(1)), timing);
  });
  vm.DefineMethod(handler, "removeCallbacks", "(Ljava/lang/Runnable;)V", false,
                  [tasks](Java& j, int self, const auto& args) {
    const auto runnable = j.ObjectOf(args.at(0));
    std::lock_guard<std::mutex> lock(tasks->mutex);
    std::erase_if(tasks->pending, [&](const auto& task) { return task.handler == self && task.runnable == runnable; });
    return 0u;
  });
  vm.DefineMethod("android/app/Activity", "runOnUiThread", "(Ljava/lang/Runnable;)V", false,
                  [tasks](Java& j, int, const auto& args) {
    tasks->Post(0, j.ObjectOf(args.at(0)), 0);
    return 0u;
  });
}

void InstallMotionEvent(Java& vm) {
  vm.DefineClass("android/view/InputEvent", "java/lang/Object");
  vm.DefineClass(kMotion, "android/view/InputEvent");
  for (const auto& [name, field, sig] : {
           std::tuple{"getAction", "action", "()I"}, {"getPointerCount", "count", "()I"},
           {"getEventTime", "time", "()J"}, {"getDownTime", "down", "()J"}}) {
    vm.DefineMethod(kMotion, name, sig, false,
                    [field](Java& j, int self, const auto&) { return j.FieldOf(self, field); });
  }
  for (const auto& [name, field, sig] : {
           std::tuple{"getPointerId", "id", "(I)I"}, {"getX", "x", "(I)F"}, {"getY", "y", "(I)F"},
           {"getHistoricalX", "x", "(II)F"}, {"getHistoricalY", "y", "(II)F"}}) {
    vm.DefineMethod(kMotion, name, sig, false, [field](Java& j, int self, const auto& args) {
      return j.FieldOf(self, std::string(field) + std::to_string(args.at(0)));
    });
  }
  const auto zero = [](Java&, int, const auto&) { return 0u; };
  for (const char* name : {"getHistorySize", "getMetaState", "getButtonState", "getDeviceId"}) {
    vm.DefineMethod(kMotion, name, "()I", false, zero);
  }
  vm.DefineMethod("android/view/InputEvent", "getSource", "()I", false,
                  [](Java&, int, const auto&) { return 0x1002u; });  // SOURCE_TOUCHSCREEN
  vm.DefineMethod(kMotion, "getToolType", "(I)I", false,
                  [](Java&, int, const auto&) { return 1u; });  // TOOL_TYPE_FINGER
  vm.DefineMethod(kMotion, "getHistoricalEventTime", "(I)J", false, zero);
  vm.DefineMethod(kMotion, "getAxisValue", "(I)F", false, zero);
  vm.DefineMethod(kMotion, "getAxisValue", "(II)F", false, zero);
  struct Pool {
    std::mutex mutex;
    std::set<int> free, borrowed;
  };
  const auto pool = std::make_shared<Pool>();
  vm.DefineMethod(kMotion, "obtain", "(Landroid/view/MotionEvent;)Landroid/view/MotionEvent;", true,
                  [pool](Java& j, int, const auto& args) -> Java::Ref {
    const int original = j.ObjectOf(args.at(0));
    if (original == 0) return 0;
    int copy = 0;
    {
      std::lock_guard<std::mutex> lock(pool->mutex);
      if (!pool->free.empty()) {
        copy = *pool->free.begin();
        pool->free.erase(pool->free.begin());
      }
    }
    const auto event = copy != 0 ? j.MakeRef(copy) : j.NewInstance(kMotion);
    copy = j.ObjectOf(event);
    {
      std::lock_guard<std::mutex> lock(pool->mutex);
      pool->borrowed.insert(copy);
    }
    for (const char* field : {"action", "time", "down", "count"}) j.PutField(copy, field, j.FieldOf(original, field));
    const auto count = std::min<std::uint64_t>(j.FieldOf(original, "count"), 32);
    for (std::uint64_t i = 0; i < count; ++i) {
      for (const char* prefix : {"id", "x", "y"}) {
        const auto field = prefix + std::to_string(i);
        j.PutField(copy, field, j.FieldOf(original, field));
      }
    }
    return event;
  });
  vm.DefineMethod(kMotion, "recycle", "()V", false, [pool](Java&, int self, const auto&) {
    std::lock_guard<std::mutex> lock(pool->mutex);
    if (pool->borrowed.erase(self) != 0) pool->free.insert(self);
    return 0u;
  });
}
}

namespace {

constexpr char kWeb[] = "com/unity3d/player/WWW";
constexpr char kWebRequest[] = "com/unity3d/player/UnityWebRequest";

// Older Unity reads StreamingAssets through this class as well as the web. Android answers on the class's own
// thread; here the answer waits for the next frame, so libunity has stored its request before hearing back.
void InstallWebRequests(java::TableJava& java, const std::shared_ptr<UnityJavaTasks>& tasks,
                        const UnityBootstrap::JavaServices& services) {
  java.DefineClass(kWeb, "java/lang/Object");
  java.DefineMethod(kWeb, "<init>", "(ILjava/lang/String;[BLjava/util/Map;)V", false,
                    [tasks, log = services.log, fetch = services.fetch](java::TableJava& j, int, const auto& args) {
    const auto url = j.GetStringChars(args.at(1));
    if (log) log("unity: web request " + std::filesystem::path(url).string());
    const std::uint64_t id = args.at(0);
    if (fetch) {
      std::vector<std::uint8_t> post;
      if (args.at(2) != 0) {
        post.resize(static_cast<std::size_t>(j.GetArrayLength(args.at(2))));
        if (!post.empty()) j.GetArrayRegion('B', args.at(2), 0, static_cast<std::int32_t>(post.size()), post.data());
      }
      // The reply arrives on the network's thread and joins the queue the frame loop already answers.
      const auto answer = [weak = std::weak_ptr<UnityJavaTasks>(tasks), log, id, url](WebReply reply) {
        const auto live = weak.lock();
        if (!live) return;
        if (log) log("unity: web reply " + std::to_string(reply.status) + " " + reply.error + " " +
                     std::to_string(reply.body.size()) + " bytes");
        std::lock_guard<std::mutex> lock(live->mutex);
        live->web.push_back({id, url, std::move(reply)});
      };
      if (fetch(std::filesystem::path(url).string(), post, answer)) return 0u;
    }
    std::lock_guard<std::mutex> lock(tasks->mutex);
    tasks->web.push_back({id, url, std::nullopt});
    return 0u;
  });
  // The constructor queues the answer, so there is no thread to start or wait for.
  const auto done = [](java::TableJava&, int, const auto&) { return 0u; };
  java.DefineMethod(kWeb, "start", "()V", false, done);
  java.DefineMethod(kWeb, "join", "()V", false, done);
  java.DefineMethod(kWeb, "isAlive", "()Z", false, done);
}

// A consent box the game shows through its own Java. There is no such box here, so the answer is the private
// one, "not agreed", sent the way the plug-in sends it. The game waits on this reply before going past its splash.
void InstallConsent(java::TableJava& java, const std::shared_ptr<UnityJavaTasks>& tasks) {
  constexpr char kGdpr[] = "com/cmplay/policy/gdpr/GDPRController";
  java.DefineClass(kGdpr, "java/lang/Object");
  java.DefineMethod(kGdpr, "showGDPRDialog", "(Lcom.unity3d.player.UnityPlayerActivity;Ljava/lang/String;)V", true,
                    [tasks](java::TableJava& j, int, const auto& args) {
    const auto receiver = j.GetStringChars(args.at(1));
    std::lock_guard<std::mutex> lock(tasks->mutex);
    tasks->messages.push_back({receiver, u"onGDPRAgree", u"false"});
    return 0u;
  });
  // Spil's activity (Crash Drive 2) shows its policy, then tells the game it was accepted. The game loads nothing
  // until it hears that, and there is no other answer it goes on from. No request of this game's leaves the app.
  java.DefineMethod(kActivity, "checkPrivacyPolicy", "()Ljava/lang/String;", false,
                    [tasks](java::TableJava& j, int, const auto&) {
    std::lock_guard<std::mutex> lock(tasks->mutex);
    tasks->messages.push_back({u"SpilSDK", u"PrivacyPolicyStatus", u"true"});
    return j.NewString(u"");
  });
  // What it asks for next: online stores, events and prizes, none of which exist here. A missing method would
  // throw in the middle of the game's own start-up.
  for (const auto& [params, methods] : std::initializer_list<std::pair<const char*, std::vector<const char*>>>{
           {"()", {"disableNotification", "enableNotifications", "getAllPackages", "getAllPromotions",
                   "getAllTieredEvents", "getAssetBundles", "getConfigAll", "getDailyBonusConfig", "getDeviceId",
                   "getInventory", "getPrivValue", "getPrivateGameState", "getPublicGameState", "getSpilGameData",
                   "getSpilUserId", "getUserId", "getUserProvider", "getWallet", "hideBannerAd", "isLoggedIn",
                   "requestDailyBonus", "requestGameConfig", "requestLiveEvent", "requestPackages",
                   "requestPromotions", "requestServerTime", "requestTieredEvents", "requestUserData",
                   "setProductionEnvironment", "setStagingEnvironment", "updatePlayerData"}},
           {"(ZZ)", {"init"}},
           {"(Ljava/lang/String;)", {"requestSplashScreen", "setApplicationPackageName", "setPrivateGameState",
                                     "setPublicGameState", "showInterstitial"}},
           {"(Ljava/lang/String;Ljava/lang/String;)", {"claimToken", "playVideo", "registerDevice", "setUserId",
                                                       "startAdMob", "startChartboost", "trackEvent"}},
           {"(Ljava/lang/String;Ljava/lang/Object;)", {"trackEvent", "registerDevice"}}}) {
    for (const char* method : methods) {
      java.DefineMethod(kActivity, method, std::string(params) + "Ljava/lang/String;", false,
                        [](java::TableJava& j, int, const auto&) { return j.NewString(u""); });
      java.DefineMethod(kActivity, method, std::string(params) + "V", false,
                        [](java::TableJava&, int, const auto&) { return 0u; });
    }
  }
  // Rolling Sky puts these two into request headers, where Unity refuses a missing value.
  constexpr char kRollingUtil[] = "com/turbochilli/rollingsky/util/NativeUtil";
  java.DefineClass(kRollingUtil, "java/lang/Object");
  java.DefineMethod(kRollingUtil, "<init>", "()V", false, [](java::TableJava&, int, const auto&) { return 0u; });
  for (const auto& [name, value] : {std::pair{"getResumeUserId", u"0"}, {"getVersionCode", u"10100271"}}) {
    java.DefineMethod(kRollingUtil, name, "()Ljava/lang/String;", false,
                      [value](java::TableJava& j, int, const auto&) { return j.NewString(value); });
  }
  // The rest of its device description. "0" rather than anything that identifies this iPad.
  for (const auto* name : {"getMCC", "getAndroidId", "getBrand", "getModel", "getDevice", "getProduct",
                           "getManufacturer", "getHardware", "getBoard", "getDisplay", "getOSVersion", "getCodeName",
                           "getCountryCode", "getLanguageCode", "getSystemLanguage", "getUUID", "getID",
                           "getChannel", "getChildChannel", "getVersionName"}) {
    java.DefineMethod(kRollingUtil, name, "()Ljava/lang/String;", false,
                      [](java::TableJava& j, int, const auto&) { return j.NewString(u"0"); });
  }
  // Free space, which it checks before unpacking levels.
  const auto space = [](java::TableJava&, int, const auto&) { return std::uint64_t{1} << 32; };
  java.DefineMethod(kRollingUtil, "getPathMemory", "(Ljava/lang/String;)J", false, space);
  java.DefineMethod(kRollingUtil, "getInnerMem", "()J", false, space);
  java.DefineMethod(kRollingUtil, "getSdCardMem", "()J", false, space);
}

// jar:file://<apk>!/<entry> and file://<path>. Anything else has no network here.
std::optional<std::vector<std::uint8_t>> ReadLocalUrl(const std::string& url, std::string* why) {
  if (url.starts_with("jar:file://")) {
    const auto split = url.find("!/");
    if (split == std::string::npos) {
      *why = "not a jar entry: " + url;
      return std::nullopt;
    }
    const auto archive = loader::ApkArchive::Open(url.substr(11, split - 11), why);
    if (!archive) return std::nullopt;
    return archive->Read(url.substr(split + 2), why);
  }
  if (url.starts_with("file://")) {
    std::ifstream file(url.substr(7), std::ios::binary);
    if (file) return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    *why = "file not found: " + url;
    return std::nullopt;
  }
  *why = "offline: web requests are not available";
  return std::nullopt;
}

// Unity 2017 and later replaced WWW with this class. libunity builds one per request and calls run() on a thread of
// its own, so the whole answer is given before run() returns, as on Android.
void InstallUnityWebRequest(java::TableJava& java, const UnityBootstrap::JavaServices& services) {
  java.DefineClass(kWebRequest, "java/lang/Object");
  java.DefineMethod(kWebRequest, "<init>", "(JLjava/lang/String;Ljava/util/Map;Ljava/lang/String;ZI)V", false,
                    [](Java& j, int self, const auto& args) {
    j.PutField(self, "id", args.at(0));
    j.PutField(self, "url", j.NewGlobalRef(args.at(1)));
    j.PutField(self, "get", j.GetStringChars(args.at(3)) == u"GET");
    return 0u;
  });
  const auto nothing = [](Java&, int, const auto&) { return 0u; };
  java.DefineMethod(kWebRequest, "setupTransferSettings", "(JZZ)V", false, nothing);
  java.DefineMethod(kWebRequest, "abort", "()V", false, nothing);
  java.DefineMethod(kWebRequest, "clearCookieCache", "(Ljava/lang/String;Ljava/lang/String;)V", true, nothing);
  // The bridge keeps a copy of each buffer in the game's memory for as long as the process runs, so they are reused.
  // One over 1 MiB is copied when the game asks for its address; a smaller one is compared at every call into Java.
  static constexpr std::size_t kChunk = (1 << 20) + 4096;
  struct Buffers {
    std::mutex mutex;
    std::deque<std::vector<std::uint8_t>> all;
    std::vector<std::uint8_t*> free;
  };
  const auto buffers = std::make_shared<Buffers>();
  java.DefineMethod(kWebRequest, "run", "()V", false,
                    [log = services.log, fetch = services.fetch, buffers](Java& j, int self, const auto&) {
    const std::uint64_t id = j.FieldOf(self, "id");
    const auto url_ref = j.FieldOf(self, "url");
    const std::string url = std::filesystem::path(j.GetStringChars(url_ref)).string();
    j.PutField(self, "url", 0);
    j.DeleteGlobalRef(url_ref);
    std::string why, type;
    int status = 0;
    int error = url.starts_with("http") ? 7 : 2;  // libunity's codes: 7 the host was not found, 2 anything else
    std::optional<std::vector<std::uint8_t>> body;
    std::promise<WebReply> promise;
    auto future = promise.get_future();
    const auto shared = std::make_shared<std::promise<WebReply>>(std::move(promise));
    if (fetch && j.FieldOf(self, "get") != 0 &&
        fetch(url, {}, [shared](WebReply reply) { shared->set_value(std::move(reply)); })) {
      if (future.wait_for(std::chrono::seconds(60)) == std::future_status::ready) {
        auto reply = future.get();
        status = reply.status;
        type = reply.content_type;
        why = reply.error;
        if (status != 0) body = std::move(reply.body);
      } else {
        why = "timed out";
        error = 14;
      }
    } else {
      body = ReadLocalUrl(url, &why);
    }
    if (log) log("unity: web request " + url + (body ? ": " + std::to_string(body->size()) + " bytes" : ": " + why));
    const auto text = [&j](const std::string& value) { return j.NewString(std::u16string(value.begin(), value.end())); };
    j.PushLocalFrame(16);
    if (body) {
      const auto header = [&](const char* name, const std::string& value) {
        j.CallNative(kWebRequest, "headerCallback(JLjava/lang/String;Ljava/lang/String;)V",
                     {id, text(name), text(value)});
      };
      if (status != 0) j.CallNative(kWebRequest, "responseCodeCallback(JI)V", {id, static_cast<std::uint64_t>(status)});
      header("content-length", std::to_string(body->size()));
      if (!type.empty()) header("content-type", type);
      j.CallNative(kWebRequest, "contentLengthCallback(JI)V", {id, body->size()});
      std::uint8_t* chunk = nullptr;
      {
        std::lock_guard<std::mutex> lock(buffers->mutex);
        if (buffers->free.empty()) buffers->free.push_back(buffers->all.emplace_back(kChunk).data());
        chunk = buffers->free.back();
        buffers->free.pop_back();
      }
      const auto buffer = j.NewHostDirectBuffer(chunk, kChunk);
      for (std::size_t at = 0; at < body->size(); at += kChunk) {
        const auto n = std::min(kChunk, body->size() - at);
        std::copy_n(body->data() + at, n, chunk);
        if (j.CallNative(kWebRequest, "downloadCallback(JLjava/nio/ByteBuffer;I)Z", {id, buffer, n}) == 0) break;
      }
      std::lock_guard<std::mutex> lock(buffers->mutex);
      buffers->free.push_back(chunk);
    } else {
      j.CallNative(kWebRequest, "errorCallback(JILjava/lang/String;)V",
                   {id, static_cast<std::uint64_t>(error), text(why)});
    }
    j.PopLocalFrame(0);
    return 0u;
  });
}

void AnswerWebRequest(java::TableJava& java, const UnityJavaTasks::WebRequest& request) {
  std::string why;
  const std::string url = std::filesystem::path(request.url).string();
  std::optional<std::vector<std::uint8_t>> body;
  std::string head;
  if (!request.reply) {
    body = ReadLocalUrl(url, &why);
  } else if (const auto& reply = *request.reply; reply.status >= 200 && reply.status < 300) {
    body = reply.body;
    head = "HTTP/1.1 " + std::to_string(reply.status) + " OK\n\rcontent-type: " + reply.content_type + "\n\r";
  } else {
    why = reply.status ? std::to_string(reply.status) + " server error" : reply.error;
  }
  java.PushLocalFrame(8);
  if (body) {
    const auto text = head + "content-length: " + std::to_string(body->size()) + "\n\r";
    java.CallNative(kWeb, "headerCallback(ILjava/lang/String;)Z",
                    {request.id, java.NewString(std::u16string(text.begin(), text.end()))});
    constexpr std::size_t kChunk = 1 << 16;
    for (std::size_t at = 0; at < body->size(); at += kChunk) {
      const auto n = static_cast<std::int32_t>(std::min(kChunk, body->size() - at));
      const auto bytes = java.NewArray('B', n, 0, 0);
      java.SetArrayRegion('B', bytes, 0, n, body->data() + at);
      java.CallNative(kWeb, "readCallback(I[BI)Z", {request.id, bytes, static_cast<std::uint64_t>(n)});
      java.DeleteLocalRef(bytes);
    }
    java.CallNative(kWeb, "doneCallback(I)V", {request.id});
  } else {
    java.CallNative(kWeb, "errorCallback(ILjava/lang/String;)V",
                    {request.id, java.NewString(std::u16string(why.begin(), why.end()))});
  }
  java.PopLocalFrame(0);
}

}  // namespace

std::shared_ptr<UnityJavaTasks> UnityBootstrap::InstallJava(java::TableJava& java, const std::string& apk, const ApkIdentity& identity,
                                 const JavaServices& services) {
  java.DefineClass("android/view/ViewGroup", "android/view/View");
  java.DefineClass("android/widget/FrameLayout", "android/view/ViewGroup");
  java.DefineClass(kPlayer, "android/widget/FrameLayout");
  // AndroidJavaObject resolves these helpers together. Return actual table
  // members so FromReflectedMethod/Field recover their original JNI IDs.
  constexpr auto helper = kReflection;
  java.DefineClass(helper, "java/lang/Object");
  java.DefineClass("java/lang/reflect/Field", "java/lang/Object");
  java.DefineMethod("java/lang/reflect/Field", "getDeclaringClass", "()Ljava/lang/Class;", false,
                    [](Java& j, int self, const auto&) { return j.MakeRef(j.FieldOf(self, "declaringClass")); });
  java.DefineMethod(helper, "getFieldSignature", "(Ljava/lang/reflect/Field;)Ljava/lang/String;", true,
                    [](Java& j, int, const auto& args) -> Java::Ref {
    std::string name, sig;
    bool is_static = false;
    if (!j.FromReflected(args.at(0), true, &name, &sig, &is_static)) return 0;
    return j.NewString(std::u16string(sig.begin(), sig.end()));
  });
  const auto lookup = [](bool ctor, bool field) {
    return [ctor, field](Java& j, int, const auto& args) -> Java::Ref {
      const auto text = [&](unsigned i) {
        auto s = j.GetStringChars(args.at(i));
        return std::string(s.begin(), s.end());
      };
      const auto cls = args.at(0);
      const auto name = ctor ? std::string("<init>") : text(1);
      const auto sig = text(ctor ? 1 : 2);
      const bool is_static = !ctor && args.at(3) != 0;
      const auto id = field ? j.ResolveReflectedField(cls, name, sig, is_static)
                            : j.ResolveReflectedMethod(cls, name, sig, is_static);
      return id ? j.ToReflected(cls, id, field, is_static) : 0;
    };
  };
  java.DefineMethod(helper, "getConstructorID",
                    "(Ljava/lang/Class;Ljava/lang/String;)Ljava/lang/reflect/Constructor;", true, lookup(true, false));
  java.DefineMethod(helper, "getMethodID",
                    "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;", true,
                    lookup(false, false));
  java.DefineMethod(helper, "getFieldID",
                    "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Field;", true,
                    lookup(false, true));
  java.DefineClass(kActivity, "android/app/Activity");
  java.DefineClass(kSurface, "java/lang/Object");
  InstallAssetPacks(java);
  InstallIntent(java);
  {
    // Rolling Sky reads its tuning through a Java helper that hands back the caller's default when no cloud
    // value exists, which is always the case here. The game parses the result without checking it.
    constexpr char kNativeUtil[] = "com/turbochilli/rollingsky/util/NativeUtil";
    java.DefineClass(kNativeUtil, "java/lang/Object");
    java.DefineMethod(kNativeUtil, "getStringValue",
                      "(ILjava/lang/String;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;", false,
                      [](Java& j, int, const auto& args) { return j.NewString(j.GetStringChars(args.at(3))); });
    java.DefineMethod(kNativeUtil, "IsTapTapChannel", "()Z", false, [](Java&, int, const auto&) { return 0u; });
    java.DefineMethod(kNativeUtil, "initPay", "(Ljava/lang/String;Ljava/lang/String;)Z", false,
                      [](Java&, int, const auto&) { return 0u; });
    java.DefineMethod(kNativeUtil, "getIntValue", "(ILjava/lang/String;Ljava/lang/String;I)I", false,
                      [](Java&, int, const auto& args) { return args.at(3); });
    java.DefineMethod(kNativeUtil, "getData", "(ILjava/lang/String;)Ljava/lang/String;", false,
                      [](Java& j, int, const auto&) { return j.NewString(u""); });
    java.DefineMethod(kNativeUtil, "getBuildConfig", "()Z", false, [](Java&, int, const auto&) { return 0u; });
    const auto nothing = [](Java&, int, const auto&) { return 0u; };
    java.DefineMethod(kNativeUtil, "<init>", "()V", false, nothing);
    java.DefineMethod(kNativeUtil, "reportInfoc", "(Ljava/lang/String;Ljava/lang/String;Z)V", false, nothing);
    java.DefineMethod(kNativeUtil, "setLanguage", "(Ljava/lang/String;Ljava/lang/String;)V", false, nothing);
    java.DefineMethod(kNativeUtil, "onLanguageInitOver", "()V", false, nothing);
    // Nothing is percent-encoded in what this game passes through Uri.decode.
    java.DefineMethod("android/net/Uri", "decode", "(Ljava/lang/String;)Ljava/lang/String;", true,
                      [](Java& j, int, const auto& args) { return j.NewString(j.GetStringChars(args.at(0))); });
  }
  {
    // Prime31's Android helper is a Java plug-in inside the APK; its callers only need to hear that no
    // permission prompt has to be explained.
    constexpr char kEtcetera[] = "com/prime31/EtceteraPlugin";
    java.DefineClass(kEtcetera, "java/lang/Object");
    java.DefineMethod(kEtcetera, "instance", "()Ljava/lang/Object;", true, [](Java& j, int, const auto&) {
      return j.NewInstance("com/prime31/EtceteraPlugin");
    });
    // The app's own storage is always writable, so every permission it asks about is already held.
    java.DefineMethod(kEtcetera, "checkSelfPermission", "(Ljava/lang/String;)Z", false,
                      [](Java&, int, const auto&) { return 1u; });
    java.DefineMethod(kEtcetera, "shouldShowRequestPermissionRationale", "(Ljava/lang/String;)Z", false,
                      [](Java&, int, const auto&) { return 0u; });
  }
  {
    // Plug-ins a game's start-up scripts fetch and use without checking: a missing object stops the script, so
    // each gets an object whose store, social and crash-report services never answer.
    for (const char* name : {"com/prime31/GoogleIABPlugin", "com/prime31/TwitterPlugin", "com/dismo/IapPlugin"}) {
      java.DefineClass(name, "java/lang/Object");
      java.DefineMethod(name, "instance", "()Ljava/lang/Object;", true,
                        [name](Java& j, int, const auto&) { return j.NewInstance(name); });
    }
    constexpr char kConfig[] = "com/crittercism/app/CrittercismConfig";
    java.DefineClass(kConfig, "java/lang/Object");
    java.DefineMethod(kConfig, "<init>", "()V", false, [](Java&, int, const auto&) { return 0u; });
    // The questions a wrapper activity (Spil's, in Crash Drive 2) is asked: no remote settings and no adverts.
    const auto empty = [](Java& j, int, const auto&) { return j.NewString(u""); };
    for (const char* method : {"getConfigValue", "requestMoreApps"}) {
      const bool takes_key = std::string_view(method) == "getConfigValue";
      java.DefineMethod(kActivity, method,
                        takes_key ? "(Ljava/lang/String;)Ljava/lang/String;" : "()Ljava/lang/String;", false, empty);
    }
    java.DefineMethod(kActivity, "setPluginInformation",
                      "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;", false, empty);
    java.DefineMethod(kActivity, "requestRewardVideo",
                      "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/String;", false, empty);
  }
  {
    // Firebase refuses to start without options from the app's resources, and a game's start-up can stop on that
    // failure. Placeholder options let it start; nothing here reaches a server.
    constexpr char kOptions[] = "com/google/firebase/FirebaseOptions";
    constexpr char kApp[] = "com/google/firebase/FirebaseApp";
    java.DefineClass(kOptions, "java/lang/Object");
    java.DefineClass(kApp, "java/lang/Object");
    java.DefineMethod(kOptions, "fromResource",
                      "(Landroid/content/Context;)Lcom/google/firebase/FirebaseOptions;", true,
                      [](Java& j, int, const auto&) { return j.NewInstance("com/google/firebase/FirebaseOptions"); });
    for (const char* getter : {"getApiKey", "getApplicationId", "getDatabaseUrl", "getGcmSenderId",
                               "getStorageBucket"}) {
      java.DefineMethod(kOptions, getter, "()Ljava/lang/String;", false,
                        [](Java& j, int, const auto&) { return j.NewString(u"offline"); });
    }
    const auto app = [](Java& j, int, const auto&) { return j.NewInstance("com/google/firebase/FirebaseApp"); };
    for (const char* sig :
         {"(Landroid/content/Context;Lcom/google/firebase/FirebaseOptions;Ljava/lang/String;)"
          "Lcom/google/firebase/FirebaseApp;",
          "(Landroid/content/Context;Lcom/google/firebase/FirebaseOptions;)Lcom/google/firebase/FirebaseApp;"}) {
      java.DefineMethod(kApp, "initializeApp", sig, true, app);
    }
    java.DefineMethod(kApp, "getInstance", "()Lcom/google/firebase/FirebaseApp;", true, app);
    java.DefineMethod(kApp, "getInstance", "(Ljava/lang/String;)Lcom/google/firebase/FirebaseApp;", true, app);
  }
  InstallLegacyFmod(java, services);
  InstallApkAccess(java, apk, services.native_library_dir);
  const auto class_name = [](Java& j, int, const auto& args) {
    auto name = std::filesystem::path(j.GetStringChars(args.at(0))).generic_string();
    std::replace(name.begin(), name.end(), '.', '/');
    return j.FindClass(name);
  };
  java.DefineMethod("java/lang/Class", "forName", "(Ljava/lang/String;)Ljava/lang/Class;", true, class_name);
  java.DefineMethod("java/lang/Class", "forName", "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;",
                    true, class_name);
  java.DefineMethod("android/content/Context", "getObbDirs", "()[Ljava/io/File;", false,
                    [](Java& j, int self, const auto&) {
    const auto context = j.FindClass("android/content/Context");
    const auto file_class = j.FindClass("java/io/File");
    const auto method = j.GetMethodID(context, "getObbDir", "()Ljava/io/File;", false);
    const auto receiver = j.MakeRef(self);
    const auto path = method ? j.Call('L', false, receiver, 0, method, {}) : 0;
    const auto dirs = j.NewArray('L', path ? 1 : 0, file_class, path);
    j.DeleteLocalRef(receiver);
    j.DeleteLocalRef(path);
    j.DeleteLocalRef(context);
    j.DeleteLocalRef(file_class);
    return dirs;
  });
  InstallPlayerCallbacks(java, services);
  InstallLegacyPlayerQueries(java);
  InstallSystemServices(java, services);
  InstallPreferences(java, services.preferences_file);
  InstallServiceConnection(java, services);
  auto tasks = std::make_shared<UnityJavaTasks>();
  InstallMainLooper(java, tasks);
  InstallWebRequests(java, tasks, services);
  InstallUnityWebRequest(java, services);
  InstallConsent(java, tasks);
  InstallMotionEvent(java);
  java.DefineField(kPlayer, "currentActivity", kActivitySig, true);
  {
    // On a device the activity exists before the engine library loads; old Unity loaders read it from JNI_OnLoad.
    const auto player = java.FindClass(kPlayer);
    const auto field = java.GetFieldID(player, "currentActivity", kActivitySig, true);
    const auto activity = java.NewInstance(kActivity);
    java.SetField('L', true, player, field, java.NewGlobalRef(activity));
    java.DeleteLocalRef(activity);
    java.DeleteLocalRef(player);
  }
  java.DefineMethod(kPlayer, "initializeGoogleAr", "()Z", false,
                    [](Java&, int, const auto&) { return 0u; });
  const auto apk_path = std::filesystem::path(apk).u16string();
  InstallPackageManager(java, identity, apk_path, services);
  for (const char* method : {"getPackageCodePath", "getPackageResourcePath"}) {
    java.DefineMethod("android/content/Context", method, "()Ljava/lang/String;", false,
                      [apk_path](java::TableJava& vm, int, const auto&) { return vm.NewString(apk_path); });
  }
  return tasks;
}

UnityBootstrap::UnityBootstrap(host::Boot& boot, java::TableJava& java, std::shared_ptr<UnityJavaTasks> tasks)
    : boot_(boot), java_(java), tasks_(std::move(tasks)) {}

bool UnityBootstrap::RunJavaTasks(java::TableJava& java, const std::shared_ptr<UnityJavaTasks>& tasks,
                                  std::string* why, bool timing) {
  if (!tasks) return true;
  {
    // Both passes answer requests. A game may wait for one inside nativeRender, and then only the timing thread is
    // free to deliver it, as Android's own request thread would.
    std::deque<UnityJavaTasks::WebRequest> requests;
    {
      std::lock_guard<std::mutex> lock(tasks->mutex);
      requests.swap(tasks->web);
    }
    for (const auto& request : requests) AnswerWebRequest(java, request);
  }
  if (!timing) {
    std::deque<UnityJavaTasks::Message> messages;
    {
      std::lock_guard<std::mutex> lock(tasks->mutex);
      messages.swap(tasks->messages);
    }
    for (const auto& message : messages) {
      java.PushLocalFrame(8);
      java.CallNative(kPlayer, "nativeUnitySendMessage(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
                      {java.NewString(message.object), java.NewString(message.method), java.NewString(message.value)});
      java.PopLocalFrame(0);
    }
  }
  for (unsigned i = 0; i < 32; ++i) {
    int runnable;
    {
      std::lock_guard<std::mutex> lock(tasks->mutex);
      const auto it = std::find_if(tasks->pending.begin(), tasks->pending.end(),
                                   [timing](const auto& task) { return task.timing == timing; });
      if (it == tasks->pending.end() || it->due > UnityJavaTasks::Clock::now()) break;
      runnable = it->runnable;
      tasks->pending.erase(it);
    }
    java.PushLocalFrame(8);
    const auto object = java.MakeRef(runnable);
    const auto type = java.GetObjectClass(object);
    if (const auto name = java.ObjectClassName(runnable); name == kFrameCallback || name == kTimingProxy) {
      const auto frame = java.GetMethodID(type, "doFrame", "(J)V", false);
      const auto now = UnityJavaTasks::Clock::now().time_since_epoch();
      const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
      if (frame) java.Call('V', false, object, 0, frame, {static_cast<std::uint64_t>(ns)});
    } else {
      const auto run = java.GetMethodID(type, "run", "()V", false);
      if (run) java.Call('V', false, object, 0, run, {});
    }
    java.PopLocalFrame(0);
    if (java.ExceptionCheck()) {
      *why = "Unity Android callback: " + java.PendingClass() + ": " + java.PendingMessage();
      return false;
    }
  }
  return true;
}

UnityBootstrap::~UnityBootstrap() {
  if (receiver_ != 0) java_.DeleteGlobalRef(receiver_);
  if (activity_ != 0) java_.DeleteGlobalRef(activity_);
  if (surface_ != 0) java_.DeleteGlobalRef(surface_);
  if (touch_event_ != 0) java_.DeleteGlobalRef(touch_event_);
}

bool UnityBootstrap::Has(const char* name, const char* signature) const {
  for (const auto& binding : java_.natives(kPlayer)) {
    if (binding.name == name && binding.sig == signature) return true;
  }
  return false;
}

bool UnityBootstrap::Call(const char* name, const char* signature, const std::vector<std::uint64_t>& args,
                          std::string* why, std::uint64_t* result) {
  const auto method = std::string(name) + signature;
  std::string error;
  const auto value = boot_.CallNative(method, receiver_, args, &error);
  if (error.empty() && java_.ExceptionCheck()) {
    error = "pending Java exception " + java_.PendingClass();
    const auto message = java_.PendingMessage();
    if (!message.empty()) error += ": " + message;
  }
  // Inbound reports a guest fault separately from the method lookup error.
  if (error.empty() && boot_.process()->monitor().group_exited()) error = "guest process exited";
  if (!error.empty()) {
    *why = "UnityPlayer." + method + ": " + error;
    return false;
  }
  if (result != nullptr) *result = value;
  return true;
}

bool UnityBootstrap::StartLegacy(const std::string& apk, std::string* why) {
  for (const auto& [name, sig] : {std::pair{"nativeRecreateGfxState", "()V"}, {"nativeResize", "(IIII)V"},
                                 {"nativeRender", "()Z"}, {"nativeResume", "()V"},
                                 {"nativePause", "()Z"}, {"nativeFocusChanged", "(Z)V"},
                                 {"unityAndroidPrepareGameLoop", "()V"}, {"nativeFile", "(Ljava/lang/String;)V"}}) {
    if (!Has(name, sig)) {
      *why = std::string("libunity.so did not register UnityPlayer.") + name + sig;
      return false;
    }
  }
  const auto player = java_.FindClass(kPlayer);
  const auto field = java_.GetFieldID(player, "currentActivity", kActivitySig, true);
  activity_ = java_.NewGlobalRef(java_.GetField('L', true, player, field));
  java_.DeleteLocalRef(player);
  const auto local = java_.NewInstance(kPlayer);
  receiver_ = java_.NewGlobalRef(local);
  java_.DeleteLocalRef(local);

  const auto call_string = [this, why](const char* name, const char* sig, const std::u16string& text) {
    const auto value = java_.NewString(text);
    const bool ok = Call(name, sig, {value}, why);
    java_.DeleteLocalRef(value);
    return ok;
  };
  const auto apk_path = std::filesystem::path(apk).u16string();
  boot_.Live("unity: Unity 3 startup");
  // Its Java side loads "mono" before the engine. That library is a small loader whose JNI_OnLoad opens the
  // real one from the APK's assets; without it every forwarded Mono call has nowhere to go.
  if (!boot_.LoadJavaPlugin("libmono.so", why)) return false;
  if (!call_string("nativeFile", "(Ljava/lang/String;)V", apk_path)) return false;
  if (!Call("initJni", "()V", {}, why)) return false;
  // Next its Java side builds the PlayerPrefs object, whose constructor hands itself to the engine.
  if (!java_.natives(kPlayerPrefs).empty()) {
    const auto prefs = java_.NewInstance(kPlayerPrefs);
    std::string error;
    boot_.CallNative("InitPlayerPrefs()V", prefs, {}, &error);
    java_.DeleteLocalRef(prefs);
    if (!error.empty()) {
      *why = "PlayerPrefs.InitPlayerPrefs: " + error;
      return false;
    }
  }
  if (Has("nativeInitWWW", "(Ljava/lang/Class;)V")) {
    const auto web = java_.FindClass(kWeb);
    const bool accepted = Call("nativeInitWWW", "(Ljava/lang/Class;)V", {web}, why);
    java_.DeleteLocalRef(web);
    if (!accepted) return false;
  }

  // No native EGL here: the game expects a current context when the surface callbacks arrive.
  auto& egl = EglShim::Instance();
  if (!egl.Begin(why)) return false;
  std::int32_t width = 0, height = 0;
  egl.QuerySurface(this, this, 0x3057, &width);   // EGL_WIDTH
  egl.QuerySurface(this, this, 0x3056, &height);  // EGL_HEIGHT
  const std::vector<std::uint64_t> size{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                                        static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
  if (!Call("nativeRecreateGfxState", "()V", {}, why) || !Call("nativeResize", "(IIII)V", size, why)) return false;

  const auto assets = java_.NewString(u"assets/bin/");
  const auto libraries = java_.NewString(apk_path + u"/lib");
  const bool initialized = Call("unityAndroidInit", "(Ljava/lang/String;Ljava/lang/String;)Z", {assets, libraries}, why);
  java_.DeleteLocalRef(assets);
  java_.DeleteLocalRef(libraries);
  if (!initialized) return false;
  return Call("unityAndroidPrepareGameLoop", "()V", {}, why) && Call("nativeResize", "(IIII)V", size, why) &&
         Resume(why);
}

bool UnityBootstrap::Start(const std::string& apk, std::string* why) {
  if (receiver_ != 0) {
    return legacy_ ? Resume(why) : Attach(why);
  }
  legacy_ = Has("initJni", "()V") && Has("unityAndroidInit", "(Ljava/lang/String;Ljava/lang/String;)Z");
  if (legacy_) return StartLegacy(apk, why);
  // Unity 4.3 to 4.6 draws into the surface it is given, as later versions do, but knows only one display.
  single_display_ = Has("nativeRecreateGfxState", "(Landroid/view/Surface;)V") && Has("nativeResize", "(IIII)V");
  for (const auto& [name, sig] : {std::pair{"initJni", "(Landroid/content/Context;)V"},
                                 {"nativeRecreateGfxState", single_display_ ? "(Landroid/view/Surface;)V"
                                                                            : "(ILandroid/view/Surface;)V"},
                                 {"nativeRender", "()Z"}, {"nativeResume", "()V"},
                                 {"nativePause", "()Z"}, {"nativeFocusChanged", "(Z)V"}}) {
    if (!Has(name, sig)) {
      *why = std::string("libunity.so did not register UnityPlayer.") + name + sig;
      return false;
    }
  }
  const auto pin = [this](const char* name) {
    const auto local = java_.NewInstance(name);
    const auto global = java_.NewGlobalRef(local);
    java_.DeleteLocalRef(local);
    return global;
  };
  receiver_ = pin(kPlayer);
  surface_ = pin(kSurface);
  touch_available_ = Has("nativeInjectEvent", "(Landroid/view/InputEvent;)Z");
  if (touch_available_) touch_event_ = pin(kMotion);
  const auto player = java_.FindClass(kPlayer);
  const auto activity_field = java_.GetFieldID(player, "currentActivity", kActivitySig, true);
  activity_ = java_.NewGlobalRef(java_.GetField('L', true, player, activity_field));
  java_.DeleteLocalRef(player);

  const auto register_apk = [&] {
    if (!Has("nativeFile", "(Ljava/lang/String;)V")) return true;
    boot_.Live("unity: register the APK as a data source");
    const auto path = java_.NewString(std::filesystem::path(apk).u16string());
    const bool accepted = Call("nativeFile", "(Ljava/lang/String;)V", {path}, why);
    java_.DeleteLocalRef(path);
    return accepted;
  };
  if (single_display_ && !register_apk()) return false;  // its constructor does this first
  boot_.Live("unity: initJni with UnityPlayerActivity");
  if (!Call("initJni", "(Landroid/content/Context;)V", {activity_}, why)) return false;
  // UnityPlayer's constructor hands libunity its WWW class here; without it the first request is made on a null class.
  if (Has("nativeInitWWW", "(Ljava/lang/Class;)V")) {
    const auto web = java_.FindClass(kWeb);
    const bool accepted = Call("nativeInitWWW", "(Ljava/lang/Class;)V", {web}, why);
    java_.DeleteLocalRef(web);
    if (!accepted) return false;
  }
  // Newer players hand over this one instead, and fail every request before it starts when they were not given it.
  if (Has("nativeInitWebRequest", "(Ljava/lang/Class;)V")) {
    const auto web = java_.FindClass(kWebRequest);
    const bool accepted = Call("nativeInitWebRequest", "(Ljava/lang/Class;)V", {web}, why);
    java_.DeleteLocalRef(web);
    if (!accepted) return false;
  }
  if (single_display_) {
    if (Has("nativeSetDefaultDisplay", "(I)V") && !Call("nativeSetDefaultDisplay", "(I)V", {0}, why)) return false;
  } else if (!register_apk()) {
    return false;
  }
  return Attach(why);
}

bool UnityBootstrap::Attach(std::string* why) {
  boot_.Live("unity: attach primary render surface");
  if (single_display_) {
    if (!Call("nativeRecreateGfxState", "(Landroid/view/Surface;)V", {surface_}, why)) return false;
    auto& egl = EglShim::Instance();
    const auto width = static_cast<std::uint32_t>(egl.width()), height = static_cast<std::uint32_t>(egl.height());
    return Call("nativeResize", "(IIII)V", {width, height, width, height}, why) && Resume(why);
  }
  if (!Call("nativeRecreateGfxState", "(ILandroid/view/Surface;)V", {0, surface_}, why)) return false;
  if (Has("nativeSendSurfaceChangedEvent", "()V") && !Call("nativeSendSurfaceChangedEvent", "()V", {}, why)) {
    return false;
  }
  return Resume(why);
}

bool UnityBootstrap::Render(std::string* why) {
  if (!RunJavaTasks(java_, tasks_, why)) return false;
  std::uint64_t keep_running = 0;
  if (!Call("nativeRender", "()Z", {}, why, &keep_running)) return false;
  if (keep_running != 0) return !legacy_ || EglShim::Instance().Present(why);
  *why = "UnityPlayer.nativeRender returned false";
  return false;
}

bool UnityBootstrap::Pause(std::string* why) {
  if (!pointers_.empty()) Touch(3, 0, 0, 0);
  std::uint64_t should_quit = 0;
  if (!Call("nativeFocusChanged", "(Z)V", {0}, why) ||
      !Call("nativePause", "()Z", {}, why, &should_quit)) return false;
  if (should_quit == 0) return true;
  *why = "UnityPlayer.nativePause requested shutdown";
  return false;
}

bool UnityBootstrap::Resume(std::string* why) {
  return Call("nativeFocusChanged", "(Z)V", {1}, why) && Call("nativeResume", "()V", {}, why);
}

void UnityBootstrap::Touch(int kind, int id, float x, float y) {
  if (!touch_available_) return;
  const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
  auto found = std::find_if(pointers_.begin(), pointers_.end(), [id](const Pointer& p) { return p.input_id == id; });
  int action = 3;  // ACTION_CANCEL
  if (kind == 0) {
    if (found != pointers_.end() || pointers_.size() == 32) return;
    std::uint32_t used = 0;
    for (const auto& pointer : pointers_) used |= std::uint32_t{1} << pointer.android_id;
    if (pointers_.empty()) down_time_ = now;
    action = pointers_.empty() ? 0 : 5 | (static_cast<int>(pointers_.size()) << 8);
    pointers_.push_back({id, static_cast<unsigned>(std::countr_zero(~used)), x, y});
  } else if (kind == 1 || kind == 2) {
    if (found == pointers_.end()) return;
    found->x = x;
    found->y = y;
    const int index = static_cast<int>(found - pointers_.begin());
    action = kind == 1 ? 2 : pointers_.size() == 1 ? 1 : 6 | (index << 8);
  } else if (pointers_.empty()) {
    return;
  }
  const int object = java_.ObjectOf(touch_event_);
  java_.PutField(object, "action", static_cast<unsigned>(action));
  java_.PutField(object, "time", now);
  java_.PutField(object, "down", down_time_);
  java_.PutField(object, "count", pointers_.size());
  for (std::size_t i = 0; i < pointers_.size(); ++i) {
    const auto index = std::to_string(i);
    java_.PutField(object, "id" + index, pointers_[i].android_id);
    java_.PutField(object, "x" + index, std::bit_cast<std::uint32_t>(pointers_[i].x));
    java_.PutField(object, "y" + index, std::bit_cast<std::uint32_t>(pointers_[i].y));
  }
  if (kind == 2) pointers_.erase(found);
  if (kind == 3) pointers_.clear();
  std::string error;
  if (!Call("nativeInjectEvent", "(Landroid/view/InputEvent;)Z", {touch_event_}, &error)) {
    boot_.Live("unity: touch disabled for this session: " + error);
    touch_available_ = false;
    java_.ExceptionClear();
  }
}

}  // namespace rb::platform::ios
