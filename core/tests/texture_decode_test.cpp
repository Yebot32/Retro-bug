// Software ETC1 decoding, compared pixel for pixel with the GPU's own decoder.
// SPDX-License-Identifier: Apache-2.0
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "rb/gfx/compressed_upload.h"

namespace {
int failures = 0;
void Check(bool ok, const char* what) {
  if (!ok) { ++failures; std::printf("FAIL %s\n", what); }
}

bool MakeContext() {
  EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (!eglInitialize(display, nullptr, nullptr)) return false;
  const EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig config;
  EGLint count = 0;
  if (!eglChooseConfig(display, attrs, &config, 1, &count) || count < 1) return false;
  const EGLint size[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
  const EGLint client[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  EGLSurface surface = eglCreatePbufferSurface(display, config, size);
  EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, client);
  return eglMakeCurrent(display, surface, surface, context);
}

GLuint Shader(GLenum type, const char* source) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &source, nullptr);
  glCompileShader(s);
  return s;
}

/// Draws the bound 64x64 texture one texel per pixel and reads it back.
std::vector<unsigned char> Draw() {
  static const GLuint program = [] {
    GLuint p = glCreateProgram();
    glAttachShader(p, Shader(GL_VERTEX_SHADER,
                             "attribute vec2 p; varying vec2 t; void main(){t=p*0.5+0.5; gl_Position=vec4(p,0,1);}"));
    glAttachShader(p, Shader(GL_FRAGMENT_SHADER,
                             "precision mediump float; varying vec2 t; uniform sampler2D s; void main(){gl_FragColor=texture2D(s,t);}"));
    glBindAttribLocation(p, 0, "p");
    glLinkProgram(p);
    return p;
  }();
  static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  glUseProgram(program);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
  glEnableVertexAttribArray(0);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glViewport(0, 0, 64, 64);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  std::vector<unsigned char> out(64 * 64 * 4);
  glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
  return out;
}
// The same context as seen by a GPU without ETC1, which is what makes the upload path decode.
const unsigned char* NoEtc1(unsigned name) {
  if (name == GL_EXTENSIONS) return reinterpret_cast<const unsigned char*>("");
  return glGetString(name);
}
void* Resolve(const char* name) {
  if (std::strcmp(name, "glGetString") == 0) return reinterpret_cast<void*>(NoEtc1);
  return reinterpret_cast<void*>(eglGetProcAddress(name));
}
}  // namespace

int main() {
  using rb::gfx::DecodeEtc1;
  std::vector<std::uint8_t> out;

  // Valid ETC1 blocks only: a differential base plus delta outside 0..31 is not ETC1.
  std::srand(1);
  std::vector<std::uint8_t> etc(16 * 16 * 8);
  for (std::size_t at = 0; at < etc.size(); at += 8) {
    for (int k = 0; k < 8; ++k) etc[at + k] = static_cast<std::uint8_t>(std::rand() >> 7);
    if (etc[at + 3] & 2) {
      for (int c = 0; c < 3; ++c) {
        const int base = etc[at + c] >> 3, raw = etc[at + c] & 7, other = base + (raw >= 4 ? raw - 8 : raw);
        if (other < 0 || other > 31) etc[at + c] &= 0xF8;
      }
    }
  }
  Check(DecodeEtc1(etc.data(), etc.size(), 64, 64, out) && out.size() == 64 * 64 * 4, "etc1 decodes");
  Check(!DecodeEtc1(etc.data(), etc.size() - 1, 64, 64, out), "etc1 refuses short data");
  Check(DecodeEtc1(etc.data(), etc.size(), 6, 3, out) && out.size() == 6 * 3 * 4, "etc1 partial blocks");
  if (MakeContext() && std::strstr(reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS)),
                                   "GL_OES_compressed_ETC1_RGB8_texture")) {
    GLuint texture[2];
    glGenTextures(2, texture);
    glBindTexture(GL_TEXTURE_2D, texture[0]);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x8D64, 64, 64, 0, static_cast<GLsizei>(etc.size()), etc.data());
    const auto hardware = Draw();
    DecodeEtc1(etc.data(), etc.size(), 64, 64, out);
    glBindTexture(GL_TEXTURE_2D, texture[1]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    const auto software = Draw();
    std::size_t differing = 0;
    for (std::size_t i = 0; i < hardware.size(); ++i) differing += hardware[i] != software[i];
    std::printf("etc1 vs %s: %zu of %zu bytes differ\n", glGetString(GL_RENDERER), differing, hardware.size());
    Check(differing == 0 && glGetError() == GL_NO_ERROR, "etc1 matches the GPU");

    // glCompressedTex(Sub)Image2D from guest registers and stack, decoding: same pixels as the GPU's ETC1.
    rb::mem::AddressModel model;
    model.kind = rb::mem::AddressModel::kBiased;
    std::string why;
    auto memory = rb::mem::GuestMemory::Create(std::size_t{1} << 20, model, &why);
    constexpr std::uint32_t kStack = 0x20000, kData = 0x30000;
    memory->Map(kStack, 0x1000, rb::mem::kRead | rb::mem::kWrite, &why);
    memory->Map(kData, 0x2000, rb::mem::kRead | rb::mem::kWrite, &why);
    Check(memory->Write(kData, etc.data(), etc.size()), "guest data written");
    for (const bool sub_image : {false, true}) {
      rb::exec::MachineState s{};
      s.r[0] = GL_TEXTURE_2D;
      s.r[2] = sub_image ? 0 : 0x8D64;
      s.r[3] = sub_image ? 0 : 64;
      s.r[13] = kStack;
      const std::uint32_t bytes = static_cast<std::uint32_t>(etc.size());
      const std::uint32_t image[] = {64, 0, bytes, kData}, part[] = {64, 64, 0x8D64, bytes, kData};
      memory->Write(kStack, sub_image ? part : image, sub_image ? sizeof part : sizeof image);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
      Check(rb::gfx::CompressedUpload(sub_image, s, *memory, Resolve, &why), "upload accepted");
      GLint alignment = 0;
      glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
      Check(alignment == 8 && glGetError() == GL_NO_ERROR, "upload leaves GL state alone");
      Check(Draw() == hardware, sub_image ? "decoded sub image matches" : "decoded image matches");
    }
  } else {
    std::printf("no hardware ETC1 here: GPU comparison skipped\n");
  }
  std::printf(failures ? "%d FAILED\n" : "all texture decode checks passed\n", failures);
  return failures != 0;
}
