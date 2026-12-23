// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// See walaber_bootstrap.h.

#include "walaber_bootstrap.h"

#include <bit>
#include <filesystem>
#include <system_error>

#include "rb/abi/abi.h"
#include "rb/abi/jni_forward.h"
#include "rb/host/boot.h"
#include "rb/java/table_java.h"
#include "rb/runtime/guest_process.h"

namespace rb::platform::ios {

namespace {

using rb::abi::Value32;
using Args = std::vector<std::uint64_t>;
constexpr char kBase[] = "com/disney/common/BaseActivity";
constexpr char kActivity[] = "com/disney/common/WMWActivity";
constexpr char kRenderer[] = "com/disney/common/WMWRenderer";
constexpr char kAnalytics[] = "com/disney/DMO/DMOAnalyticsEngine";

}  // namespace

std::shared_ptr<std::atomic<bool>> WalaberBootstrap::Install(rb::java::TableJava& java, const Screen& screen) {
  using rb::java::TableJava;
  java.DefineClass(kBase, "android/app/Activity");
  java.DefineClass(kActivity, kBase);
  java.DefineClass(kRenderer, "java/lang/Object");
  java.DefineClass(kAnalytics, "java/lang/Object");
  const auto nothing = [](TableJava&, int, const Args&) { return std::uint64_t{0}; };
  constexpr char kText[] = "(Ljava/lang/String;)V";
  constexpr char kText2[] = "(Ljava/lang/String;Ljava/lang/String;)V";
  constexpr char kText3[] = "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V";
  constexpr char kText4[] = "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V";
  for (const char* name :
       {"closeActivity", "goReferralStore", "goToWMWAppInStore", "rateApp", "requestAMPSDOOFIAPDownloadCheck",
        "requestAMPSDoofIAPCancelDownload", "requestAMPSDownload", "requestAMPSDownloadAvailable",
        "requestDestroyActiveStreamingMovie", "requestLevelOfWeekAMPSDownloadStatus",
        "requestSoundManagerRemapVOFolder", "resetUserDatabase", "showAchievementsUI", "synchronizePlayerGameData",
        "cacheInterstitialLaunch", "cacheInterstitialPostGame", "doesFacebookHavePublishPermissions",
        "isFacebookLoggedIn", "isFacebookLoggedInOrLogin", "isTwitterLoggedIn", "loginFacebook", "logoutFacebook",
        "logoutTwitter", "notifyDoneGraphicContextRestore", "requestFacebookPublishPermissions",
        "requestIAPAvailability", "requestRestorePurchases", "showInterstitialLaunch", "showInterstitialPregame",
        "showInterstitialPostGame", "buyFullVersion"}) {
    java.DefineMethod(kActivity, name, "()V", false, nothing);
  }
  for (const auto& [name, sig] : std::initializer_list<std::pair<const char*, const char*>>{
           {"openURL", kText}, {"purchaseSuccessConfirmation", kText}, {"reportAchievement", kText},
           {"requestAMPSVODownloadCheck", kText}, {"requestLOTWCountDown", kText}, {"requestPurchase", kText},
           {"requestStreamMovieWithURLToTexture", kText2}, {"sendPlayerDataToCloud", kText2}, {"logEvent", kText2},
           {"requestIAPProductInfo", kText2}, {"sendTweet", kText2}, {"postToFacebook", kText3},
           {"requestFacebookPublishAction", kText4}, {"setDisplayPercent", "(F)V"}, {"hasAchievementsSupport", "()Z"},
           {"hasAchievementsUI", "()Z"}}) {
    java.DefineMethod(kActivity, name, sig, false, nothing);
  }
  const auto asked = std::make_shared<std::atomic<bool>>(false);
  for (const char* name : {"requestNetworkConnectionTest", "requestNetworkConnectionTestForDoofAssets",
                           "requestNetworkConnectionTestForTabHDAssets"}) {
    java.DefineMethod(kActivity, name, "()V", false, [asked](TableJava&, int, const Args&) {
      asked->store(true);
      return std::uint64_t{0};
    });
  }
  for (const auto& [name, value] : std::initializer_list<std::pair<const char*, std::string>>{
           {"getAppVersion", screen.version}, {"getVersion", screen.version}, {"getAppInfo", ""},
           {"getAppBuildInfo", ""}, {"getInstallationId", "retrobug"}, {"getLanguageCode", "en"},
           {"getCountryCode", "US"}, {"getDeviceModelName", "iPad"}}) {
    java.DefineMethod(kActivity, name, "()Ljava/lang/String;", false, [value](TableJava& j, int, const Args&) {
      return static_cast<std::uint64_t>(j.NewJavaString(std::u16string(value.begin(), value.end())));
    });
  }
  for (const auto& [name, pixels] : {std::pair{"Width", screen.width}, {"Height", screen.height}}) {
    java.DefineMethod(kActivity, std::string("getDisplay") + name, "()I", false,
                      [pixels](TableJava&, int, const Args&) { return static_cast<std::uint64_t>(pixels); });
    const float mm = 25.4f * static_cast<float>(pixels) / static_cast<float>(screen.dpi > 0 ? screen.dpi : 160);
    java.DefineMethod(kActivity, std::string("getDisplay") + name + "InMM", "()F", false,
                      [mm](TableJava&, int, const Args&) { return std::uint64_t{std::bit_cast<std::uint32_t>(mm)}; });
  }
  java.DefineMethod(kAnalytics, "initialize", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;)V", true,
                    nothing);
  java.DefineMethod(kAnalytics, "logEvent", kText2, true, nothing);
  for (const char* sig : {"()V", kText, kText2}) {
    java.DefineMethod(kAnalytics, "logDefaultAnalyticsCall", sig, true, nothing);
  }
  return asked;
}

WalaberBootstrap::WalaberBootstrap(rb::host::Boot& boot, rb::java::TableJava& java, std::string lib,
                                   std::string data_dir, int dpi, std::shared_ptr<std::atomic<bool>> network_asked)
    : boot_(boot), java_(java), lib_(std::move(lib)), data_dir_(std::move(data_dir)), dpi_(dpi),
      network_asked_(std::move(network_asked)) {}

std::uint32_t WalaberBootstrap::Export(const std::string& name) const {
  const auto* module = boot_.module(lib_);
  if (module == nullptr) return 0;
  const auto symbol = module->FindExport(name);
  return symbol ? symbol->tagged() : 0;
}

bool WalaberBootstrap::Call(const char* name, const char* shorty, std::uint32_t receiver, std::vector<Value32> args,
                            std::string* err) {
  const std::uint32_t fn = Export(std::string("Java_com_disney_common_") + name);
  if (fn == 0 || receiver == 0) {
    if (err != nullptr) *err = lib_ + " exports no " + name;
    return false;
  }
  args.insert(args.begin(), {Value32::Ptr(boot_.jni()->env()), Value32::Ptr(receiver)});
  rb::exec::RunResult result{};
  boot_.process()->abi().CallGuestToCompletion(fn, rb::abi::Args32{args}, rb::abi::Shorty::For(shorty),
                                               rb::runtime::GuestProcess::kThreadTurnBudget, &result);
  if (result.reason == rb::exec::StopReason::Returned) return true;
  if (err != nullptr) *err = std::string(name) + " stopped: " + result.detail;
  return false;
}

bool WalaberBootstrap::Start(const std::string& apk_path, int width, int height, std::string* err) {
  auto* jni = boot_.jni();
  if (jni == nullptr || boot_.process() == nullptr) {
    if (err != nullptr) *err = "the JNI bridge is not up";
    return false;
  }
  std::error_code ignored;
  std::filesystem::create_directories(data_dir_, ignored);
  width_ = width > 0 ? width : 1;
  height_ = height > 0 ? height : 1;
  activity_ = java_.NewGlobalRef(java_.NewInstance(kActivity));
  renderer_ = java_.NewGlobalRef(java_.NewInstance(kRenderer));
  jni->PushFrame();
  std::string why;
  const auto text = [&](const std::string& s) {
    return Value32::Ptr(jni->ToGuestLocal(java_.NewJavaString(std::filesystem::path(s).u16string()), &why));
  };
  const auto renderer = jni->ToGuestLocal(renderer_, &why);
  const auto activity = jni->ToGuestLocal(activity_, &why);
  started_ = Call("WMWRenderer_rendererInit", "VIIIIIIF", renderer,
                  {text(apk_path), text(data_dir_), Value32::Ptr(activity), text("Google"),
                   Value32::F32(static_cast<float>(dpi_) / 160.0f)}, err) &&
             Call("WMWRenderer_rendererResized", "VIIII", renderer, {Value32::S32(width_), Value32::S32(height_)}, err);
  jni->PopFrame(0);
  return started_;
}

bool WalaberBootstrap::Render(std::string* err) {
  auto* jni = boot_.jni();
  jni->PushFrame();
  std::string why;
  if (network_asked_ && network_asked_->exchange(false)) {
    Call("BaseActivity_notifyReachability", "VIIII", jni->ToGuestLocal(activity_, &why),
         {Value32::S32(0), Value32::S32(0)}, nullptr);
  }
  const bool ok = Call("WMWRenderer_rendererDrawFrame", "VII", jni->ToGuestLocal(renderer_, &why), {}, err);
  jni->PopFrame(0);
  return ok;
}

void WalaberBootstrap::Pause() {
  if (!started_) return;
  boot_.jni()->PushFrame();
  std::string why;
  Call("BaseActivity_onGamePause", "VII", boot_.jni()->ToGuestLocal(activity_, &why), {}, nullptr);
  boot_.jni()->PopFrame(0);
}

void WalaberBootstrap::Resume() {
  if (!started_) return;
  boot_.jni()->PushFrame();
  std::string why;
  Call("BaseActivity_onGameResume", "VII", boot_.jni()->ToGuestLocal(activity_, &why), {}, nullptr);
  boot_.jni()->PopFrame(0);
}

std::uint32_t WalaberBootstrap::Floats(float value) {
  const auto array = java_.NewArray('F', 1, 0, 0);
  java_.SetArrayRegion('F', array, 0, 1, &value);
  std::string why;
  return boot_.jni()->ToGuestLocal(array, &why);
}

void WalaberBootstrap::Touch(int id, int action, float x, float y) {
  if (!started_) return;
  x /= static_cast<float>(width_);
  y /= static_cast<float>(height_);
  auto* jni = boot_.jni();
  jni->PushFrame();
  std::string why;
  const auto renderer = jni->ToGuestLocal(renderer_, &why);
  const auto ids = java_.NewArray('I', 1, 0, 0);
  const std::int32_t pointer = id;
  java_.SetArrayRegion('I', ids, 0, 1, &pointer);
  const auto id_array = Value32::Ptr(jni->ToGuestLocal(ids, &why));
  const auto one = Value32::S32(1);
  const auto now_x = Value32::Ptr(Floats(x)), now_y = Value32::Ptr(Floats(y));
  if (action == 2) {
    const auto from = last_.count(id) != 0 ? last_[id] : std::pair{x, y};
    Call("WMWRenderer_rendererTouchMoved", "VIIIIIIII", renderer,
         {one, now_x, now_y, Value32::Ptr(Floats(from.first)), Value32::Ptr(Floats(from.second)), id_array}, nullptr);
  } else {
    Call(action == 0 ? "WMWRenderer_rendererTouchBegan" : "WMWRenderer_rendererTouchEnded", "VIIIIII", renderer,
         {one, now_x, now_y, id_array}, nullptr);
  }
  if (action == 0 || action == 2) last_[id] = {x, y};
  else last_.erase(id);
  jni->PopFrame(0);
}

}  // namespace rb::platform::ios
