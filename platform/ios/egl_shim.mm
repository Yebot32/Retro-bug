// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// EGL on EAGL: see egl_shim.h. One render thread; the shell calls SetLayer() with its CAEAGLLayer before
// any guest code runs, and the guest's eglInitialize/ChooseConfig/CreateContext/MakeCurrent then build an
// EAGLContext and a framebuffer over that layer.

#include "egl_shim.h"

#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>

#import <Foundation/Foundation.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES1/gl.h>
#import <OpenGLES/ES1/glext.h>
#import <QuartzCore/QuartzCore.h>

#include <cstdio>
#include <cstring>
#include <map>

#include "gl_symbols.h"

// ES2's framebuffer entry points have the same names without the OES suffix and different prototypes in no
// way that matters here; ES1/glext.h already declared the OES set, and ES2/gl.h cannot be included in the
// same unit (both headers share a guard), so the core names are declared where they are used.
extern "C" {
void glGenFramebuffers(GLsizei n, GLuint* framebuffers);
void glRenderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
void glBindFramebuffer(GLenum target, GLuint framebuffer);
void glGenRenderbuffers(GLsizei n, GLuint* renderbuffers);
void glBindRenderbuffer(GLenum target, GLuint renderbuffer);
void glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
void glGetRenderbufferParameteriv(GLenum target, GLenum pname, GLint* params);
GLenum glCheckFramebufferStatus(GLenum target);
}

namespace rb::platform::ios {

namespace {

// EGL 1.4 names this shim uses (the numbers are the Khronos values; iOS has no egl.h to take them from).
constexpr std::int32_t kSuccess = 0x3000;
constexpr std::int32_t kNotInitialized = 0x3001;
constexpr std::int32_t kBadAccess = 0x3002;
constexpr std::int32_t kBadAlloc = 0x3003;
constexpr std::int32_t kBadAttribute = 0x3004;
constexpr std::int32_t kBadConfig = 0x3005;
constexpr std::int32_t kBadContext = 0x3006;
constexpr std::int32_t kBadDisplay = 0x3008;
constexpr std::int32_t kBadMatch = 0x3009;
constexpr std::int32_t kBadNativeWindow = 0x300B;
constexpr std::int32_t kBadParameter = 0x300C;
constexpr std::int32_t kBadSurface = 0x300D;

constexpr std::int32_t kAlphaSize = 0x3021;
constexpr std::int32_t kBufferSize = 0x3020;
constexpr std::int32_t kBlueSize = 0x3022;
constexpr std::int32_t kGreenSize = 0x3023;
constexpr std::int32_t kRedSize = 0x3024;
constexpr std::int32_t kDepthSize = 0x3025;
constexpr std::int32_t kStencilSize = 0x3026;
constexpr std::int32_t kConfigCaveat = 0x3027;
constexpr std::int32_t kConfigId = 0x3028;
constexpr std::int32_t kNativeVisualId = 0x302E;
constexpr std::int32_t kNativeVisualType = 0x302F;
constexpr std::int32_t kSamples = 0x3031;
constexpr std::int32_t kSampleBuffers = 0x3032;
constexpr std::int32_t kSurfaceType = 0x3033;
constexpr std::int32_t kNone = 0x3038;
constexpr std::int32_t kRenderableType = 0x3040;
constexpr std::int32_t kConformant = 0x3042;
constexpr std::int32_t kSlowConfig = 0x3050;
constexpr std::int32_t kNonConformantConfig = 0x3051;
constexpr std::int32_t kVendor = 0x3053;
constexpr std::int32_t kVersion = 0x3054;
constexpr std::int32_t kExtensions = 0x3055;
constexpr std::int32_t kHeight = 0x3056;
constexpr std::int32_t kWidth = 0x3057;
constexpr std::int32_t kClientApis = 0x308D;
constexpr std::int32_t kContextClientVersion = 0x3098;
constexpr std::int32_t kContextMinorVersion = 0x30FB;
constexpr std::int32_t kWindowBit = 0x0004;
constexpr std::int32_t kEs1Bit = 0x0001;
constexpr std::int32_t kEs2Bit = 0x0004;
constexpr std::int32_t kEs3Bit = 0x0040;
constexpr std::int32_t kSupportedApis = kEs1Bit | kEs2Bit | kEs3Bit;
constexpr std::uint32_t kOpenGlEsApi = 0x30A0;

// Distinct non-null object identities. The guest only passes them back; nothing dereferences them.
int g_display_marker = 0;
int g_config_marker = 0;
int g_surface_marker = 0;
int g_pbuffer_marker = 0;

std::function<void(const std::string&)>& LogSink() {
  static std::function<void(const std::string&)> sink;
  return sink;
}

void LogLine(const std::string& line) {
  if (LogSink()) LogSink()(line);
}

std::string ContextText(const void* context) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(context)));
  return buf;
}

// The table rb::platform::ios::EglShim::Symbol hands the host-slot layer. Each entry has the EGL prototype
// the guest's import expects.
void* EglGetDisplay(void*) { return EglShim::Instance().GetDisplay(); }
std::uint32_t EglInitialize(void* d, std::int32_t* major, std::int32_t* minor) {
  return EglShim::Instance().Initialize(d, major, minor);
}
std::uint32_t EglTerminate(void* d) { return EglShim::Instance().Terminate(d); }
std::uint32_t EglChooseConfig(void* d, const std::int32_t* a, void** c, std::int32_t n, std::int32_t* num) {
  return EglShim::Instance().ChooseConfig(d, a, c, n, num);
}
std::uint32_t EglGetConfigAttrib(void* d, void* c, std::int32_t a, std::int32_t* v) {
  return EglShim::Instance().GetConfigAttrib(d, c, a, v);
}
void* EglCreateContext(void* d, void* c, void* s, const std::int32_t* a) {
  return EglShim::Instance().CreateContext(d, c, s, a);
}
void* EglCreateWindowSurface(void* d, void* c, void* w, const std::int32_t* a) {
  return EglShim::Instance().CreateWindowSurface(d, c, w, a);
}
void* EglCreatePbufferSurface(void* d, void* c, const std::int32_t* a) {
  (void)d;
  (void)c;
  (void)a;
  return &g_pbuffer_marker;
}
std::uint32_t EglDestroyContext(void* d, void* c) { return EglShim::Instance().DestroyContext(d, c); }
std::uint32_t EglDestroySurface(void* d, void* s) { return EglShim::Instance().DestroySurface(d, s); }
std::uint32_t EglMakeCurrent(void* d, void* draw, void* read, void* c) {
  return EglShim::Instance().MakeCurrent(d, draw, read, c);
}
std::uint32_t EglSwapBuffers(void* d, void* s) { return EglShim::Instance().SwapBuffers(d, s); }
std::uint32_t EglQuerySurface(void* d, void* s, std::int32_t a, std::int32_t* v) {
  return EglShim::Instance().QuerySurface(d, s, a, v);
}
std::int32_t EglGetError() { return EglShim::Instance().GetError(); }
const char* EglQueryString(void* d, std::int32_t n) { return EglShim::Instance().QueryString(d, n); }
std::uint32_t EglSwapInterval(void* d, std::int32_t i) { return EglShim::Instance().SwapInterval(d, i); }
void* EglGetProcAddress(const char* n) { return EglShim::Instance().GetProcAddress(n); }
void* EglGetCurrentContext() { return EglShim::Instance().GetCurrentContext(); }
void* EglGetCurrentSurface(std::int32_t r) { return EglShim::Instance().GetCurrentSurface(r); }
std::uint32_t EglBindApi(std::uint32_t a) { return EglShim::Instance().BindApi(a); }
std::uint32_t EglQueryApi() { return EglShim::Instance().QueryApi(); }
std::uint32_t EglReleaseThread() { return EglShim::Instance().ReleaseThread(); }
std::uint32_t EglWaitClient() { return EglShim::Instance().WaitClient(); }
void* EglGetCurrentDisplay() { return EglShim::Instance().GetCurrentDisplay(); }
std::uint32_t EglGetConfigs(void* d, void** c, std::int32_t n, std::int32_t* num) {
  return EglShim::Instance().GetConfigs(d, c, n, num);
}

const std::map<std::string, void*>& Symbols() {
  static const std::map<std::string, void*> k = {
      {"eglGetDisplay", reinterpret_cast<void*>(&EglGetDisplay)},
      {"eglInitialize", reinterpret_cast<void*>(&EglInitialize)},
      {"eglTerminate", reinterpret_cast<void*>(&EglTerminate)},
      {"eglChooseConfig", reinterpret_cast<void*>(&EglChooseConfig)},
      {"eglGetConfigs", reinterpret_cast<void*>(&EglGetConfigs)},
      {"eglGetConfigAttrib", reinterpret_cast<void*>(&EglGetConfigAttrib)},
      {"eglCreateContext", reinterpret_cast<void*>(&EglCreateContext)},
      {"eglCreateWindowSurface", reinterpret_cast<void*>(&EglCreateWindowSurface)},
      {"eglCreatePbufferSurface", reinterpret_cast<void*>(&EglCreatePbufferSurface)},
      {"eglDestroyContext", reinterpret_cast<void*>(&EglDestroyContext)},
      {"eglDestroySurface", reinterpret_cast<void*>(&EglDestroySurface)},
      {"eglMakeCurrent", reinterpret_cast<void*>(&EglMakeCurrent)},
      {"eglSwapBuffers", reinterpret_cast<void*>(&EglSwapBuffers)},
      {"eglQuerySurface", reinterpret_cast<void*>(&EglQuerySurface)},
      {"eglGetError", reinterpret_cast<void*>(&EglGetError)},
      {"eglQueryString", reinterpret_cast<void*>(&EglQueryString)},
      {"eglSwapInterval", reinterpret_cast<void*>(&EglSwapInterval)},
      {"eglGetProcAddress", reinterpret_cast<void*>(&EglGetProcAddress)},
      {"eglGetCurrentContext", reinterpret_cast<void*>(&EglGetCurrentContext)},
      {"eglGetCurrentSurface", reinterpret_cast<void*>(&EglGetCurrentSurface)},
      {"eglBindAPI", reinterpret_cast<void*>(&EglBindApi)},
      {"eglQueryAPI", reinterpret_cast<void*>(&EglQueryApi)},
      {"eglReleaseThread", reinterpret_cast<void*>(&EglReleaseThread)},
      {"eglWaitClient", reinterpret_cast<void*>(&EglWaitClient)},
      {"eglWaitGL", reinterpret_cast<void*>(&EglWaitClient)},
      {"eglGetCurrentDisplay", reinterpret_cast<void*>(&EglGetCurrentDisplay)},
  };
  return k;
}

}  // namespace

EglShim& EglShim::Instance() {
  static EglShim* shim = new EglShim;
  return *shim;
}

EglShim::EglShim() = default;
thread_local std::int32_t EglShim::error_ = kSuccess;

EglShim::~EglShim() { Detach(); }

void EglShim::SetLog(std::function<void(const std::string&)> log) { LogSink() = std::move(log); }

bool EglShim::Begin(std::string* err) {
  if (context_ == nullptr) {
    if (CreateContext(&g_display_marker, &g_config_marker, nullptr, nullptr) == nullptr) {
      if (err != nullptr) *err = "EAGLContext creation failed";
      return false;
    }
  }
  return EnsureDrawable(err);
}

bool EglShim::Present(std::string* err) {
  if (SwapBuffers(&g_display_marker, &g_surface_marker) != 0) return true;
  if (err != nullptr) *err = "eglSwapBuffers failed";
  return false;
}

void EglShim::SamplePixels(std::string* out) {
  out->clear();
  if (!drawable_ready_ || width_ <= 0 || height_ <= 0) return;
  const GLenum target = client_version_ == 3 ? 0x8CA8 : 0x8D40; // GL_READ_FRAMEBUFFER or GL_FRAMEBUFFER
  GLint previous = 0;
  glGetIntegerv(client_version_ == 3 ? 0x8CAA : 0x8CA6, &previous);
  if (client_version_ == 1) {
    glBindFramebufferOES(GL_FRAMEBUFFER_OES, framebuffer_);
  } else {
    glBindFramebuffer(target, framebuffer_);
  }
  char line[384];
  std::size_t used = 0;
  for (int gy = 1; gy <= 3; ++gy) {
    for (int gx = 1; gx <= 3; ++gx) {
      unsigned char rgba[4] = {};
      const int x = (width_ * gx) / 4;
      const int y = (height_ * gy) / 4;
      glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
      const int n = std::snprintf(line + used, sizeof line - used, "%s%d,%d=%02x%02x%02x%02x",
                                  used == 0 ? "" : " ", x, y, rgba[0], rgba[1], rgba[2], rgba[3]);
      if (n > 0 && static_cast<std::size_t>(n) < sizeof line - used) used += static_cast<std::size_t>(n);
    }
  }
  if (client_version_ == 1) glBindFramebufferOES(GL_FRAMEBUFFER_OES, previous);
  else glBindFramebuffer(target, previous);
  out->assign(line, used);
}

void EglShim::Detach() {
  if (drawable_ready_) {
    if (context_ != nullptr) [EAGLContext setCurrentContext:nil];
    drawable_ready_ = false;
  }
  if (context_ != nullptr) {
    CFRelease(static_cast<CFTypeRef>(context_));
    context_ = nullptr;
  }
  if (layer_ != nullptr) {
    CFRelease(static_cast<CFTypeRef>(layer_));
    layer_ = nullptr;
  }
  framebuffer_ = color_buffer_ = depth_buffer_ = 0;
  width_ = height_ = 0;
  logged_config_misses_.clear();
}

void EglShim::SetLayer(void* ca_eagl_layer, int client_version, int max_client_version) {
  error_ = kSuccess;
  max_client_version_ = max_client_version;
  if (layer_ != nullptr && layer_ != ca_eagl_layer) {
    CFRelease(static_cast<CFTypeRef>(layer_));
    layer_ = nullptr;
    drawable_ready_ = false;
  }
  if (ca_eagl_layer != nullptr && layer_ != ca_eagl_layer) {
    layer_ = const_cast<void*>(CFBridgingRetain((__bridge id)ca_eagl_layer));
  }
  // A restart after a resize or a stop keeps the same layer but needs the drawable rebuilt.
  if (ca_eagl_layer != nullptr) drawable_ready_ = false;
  if (client_version >= 1 && client_version <= 3) config_version_ = client_version;
}

void* EglShim::Symbol(const std::string& name) {
  const auto it = Symbols().find(name);
  return it == Symbols().end() ? nullptr : it->second;
}

void* EglShim::GetDisplay() { return &g_display_marker; }

std::uint32_t EglShim::Initialize(void* display, std::int32_t* major, std::int32_t* minor) {
  if (display == nullptr) {
    error_ = kBadDisplay;
    return 0;
  }
  if (major != nullptr) *major = 1;
  if (minor != nullptr) *minor = 4;
  return 1;
}

std::uint32_t EglShim::Terminate(void* display) {
  (void)display;
  return 1;
}

std::uint32_t EglShim::ChooseConfig(void* display, const std::int32_t* attribs, void** configs,
                                    std::int32_t config_size, std::int32_t* num_config) {
  if (display == nullptr) {
    error_ = kBadDisplay;
    return 0;
  }
  if (num_config == nullptr || config_size < 0) {
    error_ = kBadParameter;
    return 0;
  }
  for (int i = 0; attribs != nullptr && attribs[i] != kNone; i += 2) {
    const auto name = attribs[i], requested = attribs[i + 1];
    if (requested == -1) continue;  // EGL_DONT_CARE
    std::int32_t available = 0;
    if (!GetConfigAttrib(display, &g_config_marker, name, &available)) return 0;
    bool matches;
    switch (name) {
      case kRenderableType: case kConformant: case kSurfaceType:
        matches = (available & requested) == requested;
        break;
      case kBufferSize: case kRedSize: case kGreenSize: case kBlueSize: case kAlphaSize:
      case kDepthSize: case kStencilSize: case kSamples: case kSampleBuffers:
        matches = available >= requested;
        break;
      default:
        matches = available == requested;
        break;
    }
    if (!matches) {
      if (logged_config_misses_.emplace(name, requested, available).second) {
        char line[128];
        std::snprintf(line, sizeof line, "egl: no matching config for attribute 0x%x (requested %d, available %d)",
                      static_cast<unsigned>(name), requested, available);
        LogLine(line);
      }
      *num_config = 0;
      return 1;
    }
  }
  return GetConfigs(display, configs, config_size, num_config);
}

std::uint32_t EglShim::GetConfigs(void* display, void** configs, std::int32_t config_size,
                                  std::int32_t* num_config) {
  if (display == nullptr) {
    error_ = kBadDisplay;
    return 0;
  }
  if (num_config == nullptr || config_size < 0) {
    error_ = kBadParameter;
    return 0;
  }
  *num_config = configs == nullptr || config_size > 0 ? 1 : 0;
  if (configs != nullptr && config_size > 0) configs[0] = &g_config_marker;
  return 1;
}

std::uint32_t EglShim::GetConfigAttrib(void* display, void* config, std::int32_t attrib, std::int32_t* value) {
  if (display == nullptr || config == nullptr || value == nullptr) {
    error_ = kBadParameter;
    return 0;
  }
  switch (attrib) {
    case kBufferSize: *value = 32; break;
    case kRedSize:
    case kGreenSize:
    case kBlueSize: *value = 8; break;
    case kAlphaSize: *value = 8; break;
    case kDepthSize: *value = client_version_ == 3 || packed_depth_stencil_ ? 24 : 16; break;
    case kStencilSize: *value = client_version_ == 3 || packed_depth_stencil_ ? 8 : 0; break;
    case kSamples:
    case kSampleBuffers: *value = 0; break;
    case 0x3029:  // EGL_LEVEL
    case 0x302A:  // EGL_MAX_PBUFFER_HEIGHT
    case 0x302B:  // EGL_MAX_PBUFFER_PIXELS
    case 0x302C:  // EGL_MAX_PBUFFER_WIDTH
    case 0x302D:  // EGL_NATIVE_RENDERABLE
    case 0x3039:  // EGL_BIND_TO_TEXTURE_RGB
    case 0x303A:  // EGL_BIND_TO_TEXTURE_RGBA
    case 0x303B:  // EGL_MIN_SWAP_INTERVAL
      *value = 0; break;
    case 0x3034: *value = kNone; break;  // EGL_TRANSPARENT_TYPE
    case 0x303C: *value = 1; break;  // EGL_MAX_SWAP_INTERVAL
    case 0x303F: *value = 0x308E; break;  // EGL_COLOR_BUFFER_TYPE, EGL_RGB_BUFFER
    case kSurfaceType: *value = kWindowBit; break;
    case kRenderableType:
    case kConformant: *value = max_client_version_ >= 3 ? kSupportedApis : kEs1Bit | kEs2Bit; break;
    case kConfigCaveat: *value = kNone; break;
    case kConfigId: *value = 1; break;
    case kNativeVisualId:
    case kNativeVisualType: *value = 0; break;
    case kSlowConfig:
    case kNonConformantConfig: *value = 0; break;
    default:
      error_ = kBadAttribute;
      return 0;
  }
  return 1;
}

void* EglShim::CreateContext(void* display, void* config, void* share, const std::int32_t* attribs) {
  (void)share;
  if (display == nullptr) {
    error_ = kBadDisplay;
    return nullptr;
  }
  if (config == nullptr) {
    error_ = kBadConfig;
    return nullptr;
  }
  int version = config_version_;
  for (int i = 0; attribs != nullptr && attribs[i] != kNone; i += 2) {
    if (attribs[i] == kContextClientVersion) version = attribs[i + 1];
    if (attribs[i] == kContextMinorVersion && attribs[i + 1] != 0) {
      error_ = kBadMatch;
      return nullptr;
    }
  }
  if (version < 1 || version > max_client_version_) {
    error_ = kBadMatch;
    return nullptr;
  }
  if (context_ != nullptr && version == client_version_) return context_;
  const EAGLRenderingAPI api = version == 1 ? kEAGLRenderingAPIOpenGLES1
                               : version == 2 ? kEAGLRenderingAPIOpenGLES2 : kEAGLRenderingAPIOpenGLES3;
  EAGLContext* ctx = [[EAGLContext alloc]
      initWithAPI:api];
  if (ctx == nil) {
    error_ = kBadAlloc;
    return nullptr;
  }
  if (context_ != nullptr) {
    [EAGLContext setCurrentContext:nil];
    CFRelease(static_cast<CFTypeRef>(context_));
  }
  drawable_ready_ = false;
  last_made_current_ = nullptr;
  framebuffer_ = color_buffer_ = depth_buffer_ = 0;
  LogLine("egl: createContext -> GLES" + std::to_string(version) + " context created");
  client_version_ = version;
  packed_depth_stencil_ = false;
  context_ = const_cast<void*>(CFBridgingRetain(ctx));
  return context_;
}

void* EglShim::CreateWindowSurface(void* display, void* config, void* native_window, const std::int32_t* attribs) {
  (void)native_window;  // the shell's layer is the drawable; see SetLayer
  (void)attribs;
  if (display == nullptr) {
    error_ = kBadDisplay;
    return nullptr;
  }
  if (config == nullptr) {
    error_ = kBadConfig;
    return nullptr;
  }
  return &g_surface_marker;
}

std::uint32_t EglShim::DestroyContext(void* display, void* context) {
  (void)display;
  if (context != nullptr && context == context_) {
    [EAGLContext setCurrentContext:nil];
    CFRelease(static_cast<CFTypeRef>(context_));
    context_ = nullptr;
    drawable_ready_ = false;
    framebuffer_ = color_buffer_ = depth_buffer_ = 0;
  }
  return 1;
}

std::uint32_t EglShim::DestroySurface(void* display, void* surface) {
  (void)display;
  (void)surface;
  return 1;
}

bool EglShim::EnsureDrawable(std::string* err) {
  if (layer_ == nullptr) {
    if (err != nullptr) *err = "no CAEAGLLayer was set (EglShim::SetLayer)";
    error_ = kBadNativeWindow;
    return false;
  }
  if (context_ == nullptr) {
    if (CreateContext(&g_display_marker, &g_config_marker, nullptr, nullptr) == nullptr) {
      if (err != nullptr) *err = "EAGLContext creation failed";
      return false;
    }
  }
  CAEAGLLayer* layer = (__bridge CAEAGLLayer*)layer_;
  EAGLContext* ctx = (__bridge EAGLContext*)context_;
  if ([EAGLContext currentContext] != ctx && ![EAGLContext setCurrentContext:ctx]) {
    if (err != nullptr) *err = "EAGLContext could not be made current";
    error_ = kBadAccess;
    return false;
  }
  if (!drawable_ready_) {
    if (client_version_ == 1) {
      if (framebuffer_ == 0) glGenFramebuffersOES(1, &framebuffer_);
      glBindFramebufferOES(GL_FRAMEBUFFER_OES, framebuffer_);
      if (color_buffer_ == 0) glGenRenderbuffersOES(1, &color_buffer_);
      glBindRenderbufferOES(GL_RENDERBUFFER_OES, color_buffer_);
      if (![ctx renderbufferStorage:GL_RENDERBUFFER_OES fromDrawable:layer]) {
        if (err != nullptr) *err = "renderbufferStorage from the layer failed";
        error_ = kBadAlloc;
        return false;
      }
      glFramebufferRenderbufferOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_RENDERBUFFER_OES, color_buffer_);
      glGetRenderbufferParameterivOES(GL_RENDERBUFFER_OES, GL_RENDERBUFFER_WIDTH_OES, &width_);
      glGetRenderbufferParameterivOES(GL_RENDERBUFFER_OES, GL_RENDERBUFFER_HEIGHT_OES, &height_);
      // The config promises a 16-bit depth buffer (eglGetConfigAttrib); without one the game's depth test
      // is undefined. Then bind the colour buffer back: presentRenderbuffer presents the bound one.
      if (depth_buffer_ == 0) glGenRenderbuffersOES(1, &depth_buffer_);
      glBindRenderbufferOES(GL_RENDERBUFFER_OES, depth_buffer_);
      glRenderbufferStorageOES(GL_RENDERBUFFER_OES, GL_DEPTH_COMPONENT16_OES, width_, height_);
      glFramebufferRenderbufferOES(GL_FRAMEBUFFER_OES, GL_DEPTH_ATTACHMENT_OES, GL_RENDERBUFFER_OES, depth_buffer_);
      // Bind the colour buffer back: presentRenderbuffer presents the bound one.
      glBindRenderbufferOES(GL_RENDERBUFFER_OES, color_buffer_);
      if (glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES) != GL_FRAMEBUFFER_COMPLETE_OES) {
        if (err != nullptr) *err = "the EAGL framebuffer is incomplete";
        error_ = kBadSurface;
        return false;
      }
    } else {
      if (framebuffer_ == 0) glGenFramebuffers(1, &framebuffer_);
      glBindFramebuffer(0x8D40, framebuffer_);  // GL_FRAMEBUFFER
      if (color_buffer_ == 0) glGenRenderbuffers(1, &color_buffer_);
      glBindRenderbuffer(0x8D41, color_buffer_);  // GL_RENDERBUFFER
      if (![ctx renderbufferStorage:0x8D41 fromDrawable:layer]) {
        if (err != nullptr) *err = "renderbufferStorage from the layer failed";
        error_ = kBadAlloc;
        return false;
      }
      glFramebufferRenderbuffer(0x8D40, 0x8CE0, 0x8D41, color_buffer_);  // FRAMEBUFFER, COLOR_ATTACHMENT0
      glGetRenderbufferParameteriv(0x8D41, 0x8D42, &width_);             // RENDERBUFFER_WIDTH
      glGetRenderbufferParameteriv(0x8D41, 0x8D43, &height_);            // RENDERBUFFER_HEIGHT
      if (depth_buffer_ == 0) glGenRenderbuffers(1, &depth_buffer_);
      glBindRenderbuffer(0x8D41, depth_buffer_);
      if (client_version_ == 2) {
        const auto* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        packed_depth_stencil_ = extensions && std::strstr(extensions, "GL_OES_packed_depth_stencil");
      }
      const bool packed = client_version_ == 3 || packed_depth_stencil_;
      glRenderbufferStorage(0x8D41, packed ? 0x88F0 : 0x81A5, width_, height_);
      glFramebufferRenderbuffer(0x8D40, 0x8D00, 0x8D41, depth_buffer_);
      if (packed) glFramebufferRenderbuffer(0x8D40, 0x8D20, 0x8D41, depth_buffer_);
      glBindRenderbuffer(0x8D41, color_buffer_);
      if (glCheckFramebufferStatus(0x8D40) != 0x8CD5) {                  // GL_FRAMEBUFFER_COMPLETE
        if (err != nullptr) *err = "the EAGL framebuffer is incomplete";
        error_ = kBadSurface;
        return false;
      }
    }
    drawable_ready_ = true;
  }
  return true;
}

bool EglShim::BindDrawable(std::string* err, std::uint32_t target) {
  std::string why;
  if (!EnsureDrawable(&why)) {
    if (err != nullptr) *err = why;
    return false;
  }
  if (client_version_ == 1) {
    glBindFramebufferOES(target, framebuffer_);
  } else {
    glBindFramebuffer(target, framebuffer_);
  }
  return true;
}

std::uint32_t EglShim::MakeCurrent(void* display, void* draw, void* read, void* context) {
  (void)read;
  if (display == nullptr) {
    error_ = kBadDisplay;
    return 0;
  }
  if (context == nullptr && draw == nullptr) {  // the guest is releasing the current context
    [EAGLContext setCurrentContext:nil];
    if (last_made_current_ != nullptr) {
      last_made_current_ = nullptr;
      LogLine("egl: makeCurrent -> released");
    }
    return 1;
  }
  if (context == nullptr || draw == nullptr) {
    [EAGLContext setCurrentContext:nil];
    error_ = kBadContext;
    return 0;
  }
  if (context != context_) {
    error_ = kBadContext;
    return 0;
  }
  std::string err;
  if (!EnsureDrawable(&err)) return 0;
  // Logged when it changes, not per frame: the interesting event is a second context becoming current.
  if (last_made_current_ != context_) {
    last_made_current_ = context_;
    LogLine("egl: makeCurrent -> GLES" + std::to_string(client_version_) + " context " + ContextText(context_));
  }
  return 1;
}

std::uint32_t EglShim::SwapBuffers(void* display, void* surface) {
  if (display == nullptr || surface == nullptr) {
    error_ = kBadSurface;
    return 0;
  }
  std::string err;
  if (!EnsureDrawable(&err)) return 0;
  EAGLContext* ctx = (__bridge EAGLContext*)context_;
  // A few early frames and one every half minute: enough to tell a game that draws black from one whose
  // picture never reaches the window.
  const std::uint64_t n = presents_.load(std::memory_order_relaxed) + 1;
  if (n == 60 || n == 300 || n % 900 == 0) {
    std::string pixels;
    SamplePixels(&pixels);
    LogLine("egl: present " + std::to_string(n) + " pixels: " + pixels);
  }
  GLint previous = 0;
  glGetIntegerv(0x8CA7, &previous);  // GL_RENDERBUFFER_BINDING
  if (client_version_ == 1) {
    glBindRenderbufferOES(GL_RENDERBUFFER_OES, color_buffer_);
  } else {
    glBindRenderbuffer(0x8D41, color_buffer_);
  }
  const bool presented = [ctx presentRenderbuffer:0x8D41];
  if (client_version_ == 1) glBindRenderbufferOES(GL_RENDERBUFFER_OES, previous);
  else glBindRenderbuffer(0x8D41, previous);
  if (!presented) {
    error_ = kBadSurface;
    return 0;
  }
  presents_.fetch_add(1, std::memory_order_relaxed);
  return 1;
}

std::uint32_t EglShim::QuerySurface(void* display, void* surface, std::int32_t attrib, std::int32_t* value) {
  if (display == nullptr || surface == nullptr || value == nullptr) {
    error_ = kBadParameter;
    return 0;
  }
  switch (attrib) {
    case kWidth: *value = width_; return 1;
    case kHeight: *value = height_; return 1;
    default: error_ = kBadAttribute; return 0;
  }
}

std::int32_t EglShim::GetError() {
  const std::int32_t e = error_;
  error_ = kSuccess;
  return e;
}

const char* EglShim::QueryString(void* display, std::int32_t name) {
  (void)display;
  switch (name) {
    case kVendor: return "RetroBug";
    case kVersion: return "1.4 RetroBug-EAGL";
    case kExtensions: return "";
    case kClientApis: return "OpenGL_ES";
    default:
      error_ = kBadParameter;
      return nullptr;
  }
}

std::uint32_t EglShim::SwapInterval(void* display, std::int32_t interval) {
  (void)display;
  swap_interval_ = interval;
  return 1;
}

void* EglShim::GetProcAddress(const char* name) {
  if (name == nullptr) {
    error_ = kBadParameter;
    return nullptr;
  }
  if (void* egl = Symbol(name)) return egl;
  return GlSymbol(name);
}

void* EglShim::GetCurrentContext() {
  EAGLContext* current = [EAGLContext currentContext];
  if (current == nil || context_ == nullptr) return nullptr;
  return (__bridge void*)current == context_ ? context_ : nullptr;
}

void* EglShim::GetCurrentSurface(std::int32_t read_draw) {
  (void)read_draw;
  return GetCurrentContext() != nullptr ? &g_surface_marker : nullptr;
}

std::uint32_t EglShim::BindApi(std::uint32_t api) {
  if (api != kOpenGlEsApi) {
    error_ = kBadParameter;
    return 0;
  }
  return 1;
}

std::uint32_t EglShim::QueryApi() { return kOpenGlEsApi; }

std::uint32_t EglShim::ReleaseThread() {
  [EAGLContext setCurrentContext:nil];
  return 1;
}

std::uint32_t EglShim::WaitClient() {
  glFinish();
  return 1;
}

void* EglShim::GetCurrentDisplay() { return GetCurrentContext() != nullptr ? &g_display_marker : nullptr; }

}  // namespace rb::platform::ios
