// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Disney's Walaber engine (Where's My Mickey?). Its Java is an Activity and a GLSurfaceView.Renderer that call
// natives the library exports. iOS has no VM, so the shell makes those calls in the same order:
//
//   WMWRenderer.rendererInit(apk, data dir, activity, sku, density)   the first onSurfaceCreated
//   WMWRenderer.rendererResized(w, h)                                 onSurfaceChanged
//   WMWRenderer.rendererDrawFrame()                                   onDrawFrame
//   WMWRenderer.rendererTouch{Began,Moved,Ended}(count, x[], y[], ..) positions as fractions of the view
//   BaseActivity.onGamePause() / onGameResume()
//
// The engine asks its activity for the display, the language and a number of online services. `Install` defines
// that activity; the services answer that there is nothing there.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rb::abi {
struct Value32;
}
namespace rb::host {
class Boot;
}
namespace rb::java {
class TableJava;
}

namespace rb::platform::ios {

class WalaberBootstrap {
 public:
  static constexpr const char* kInitExport = "Java_com_disney_common_WMWRenderer_rendererInit";
  struct Screen {
    int width = 0, height = 0, dpi = 160;
    std::u16string version;
  };
  /// Defines the activity's class. Before any library loads. The result is set when the engine asks for the network.
  static std::shared_ptr<std::atomic<bool>> Install(rb::java::TableJava& java, const Screen& screen);

  WalaberBootstrap(rb::host::Boot& boot, rb::java::TableJava& java, std::string lib, std::string data_dir, int dpi,
                   std::shared_ptr<std::atomic<bool>> network_asked);
  bool Start(const std::string& apk_path, int width, int height, std::string* err);
  bool Render(std::string* err);
  void Pause();
  void Resume();
  /// `action` is Android's MotionEvent action; `x` and `y` are pixels.
  void Touch(int id, int action, float x, float y);

 private:
  std::uint32_t Export(const std::string& name) const;
  bool Call(const char* name, const char* shorty, std::uint32_t receiver, std::vector<rb::abi::Value32> args,
            std::string* err);
  std::uint32_t Floats(float value);

  rb::host::Boot& boot_;
  rb::java::TableJava& java_;
  std::string lib_, data_dir_;
  int dpi_, width_ = 1, height_ = 1;
  std::shared_ptr<std::atomic<bool>> network_asked_;
  std::uint64_t activity_ = 0, renderer_ = 0;  ///< global references: the engine keeps both
  std::map<int, std::pair<float, float>> last_;
  bool started_ = false;
};

}  // namespace rb::platform::ios
