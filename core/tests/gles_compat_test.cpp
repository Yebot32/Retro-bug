// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
// The driver is deliberately strict about precision and can reject retries.
#include "rb/gfx/program_names.h"
#include "rb/gfx/shader_link.h"
#include <cstdio>
#include <cstring>

namespace {
int failures = 0;
#define EXPECT(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
std::string source[2];
int links, edits, linked, precision;
bool accept_original, reject_retry, fail_compile;

void Link(unsigned) {
  ++links;
  linked = accept_original || (!reject_retry && source[0] == source[1]);
}
void Program(unsigned, unsigned, int* out) { *out = linked; }
void Shader(unsigned id, unsigned prop, int* out) {
  if (prop == 0x8b81) *out = !(fail_compile && edits == 1);
  if (prop == 0x8b4f) *out = id == 1 ? 0x8b30 : 0x8b31;
  if (prop == 0x8b88) *out = static_cast<int>(source[id].size()) + 1;
}
void Attached(unsigned, int, int* n, unsigned* ids) { *n = 2; ids[0] = 0; ids[1] = 1; }
void Get(unsigned id, int, int* n, char* out) {
  *n = static_cast<int>(source[id].size());
  std::memcpy(out, source[id].c_str(), *n + 1);
}
void Set(unsigned id, int, const char* const* data, const int* n) {
  ++edits;
  source[id].assign(*data, *n);
}
void Compile(unsigned) {}
void Precision(unsigned, unsigned, int*, int* out) { *out = precision; }
void* Resolve(std::string_view name) {
  if (name == "glLinkProgram") return reinterpret_cast<void*>(Link);
  if (name == "glGetProgramiv") return reinterpret_cast<void*>(Program);
  if (name == "glGetShaderiv") return reinterpret_cast<void*>(Shader);
  if (name == "glGetAttachedShaders") return reinterpret_cast<void*>(Attached);
  if (name == "glGetShaderSource") return reinterpret_cast<void*>(Get);
  if (name == "glShaderSource") return reinterpret_cast<void*>(Set);
  if (name == "glCompileShader") return reinterpret_cast<void*>(Compile);
  if (name == "glGetShaderPrecisionFormat") return reinterpret_cast<void*>(Precision);
  return nullptr;
}

void RunLink(std::string a, std::string b, int want_links, int want_edits, bool ok) {
  links = edits = linked = 0;
  source[0] = a;
  source[1] = b;
  std::string why;
  EXPECT(rb::gfx::LinkProgram(7, Resolve, &why));
  EXPECT(links == want_links && edits == want_edits);
  EXPECT(bool(linked) == ok);
  EXPECT(source[0] == a && source[1] == b);
}

struct Memory {
  unsigned char data[16384]{};
  bool writable = true;
  std::size_t window_bytes() const { return sizeof data; }
  unsigned ProtAt(unsigned p) const { return writable || p < 8192 ? 3 : 1; }
  bool Read(unsigned p, void* out, std::size_t n) const {
    if (std::uint64_t(p) + n > sizeof data) return false;
    std::memcpy(out, data + p, n);
    return true;
  }
  bool Write(unsigned p, const void* in, std::size_t n) {
    if (std::uint64_t(p) + n > sizeof data) return false;
    std::memcpy(data + p, in, n);
    return true;
  }
};
int calls = 0;
void Indices(unsigned, int n, const char* const* names, unsigned* out) {
  ++calls;
  EXPECT(n == 2 && std::string_view(names[0]) == "one" && std::string_view(names[1]) == "two");
  out[0] = 41;
  out[1] = ~0u;
}
void Feedback(unsigned, int n, const char* const* names, unsigned mode) {
  ++calls;
  EXPECT(n == 2 && std::string_view(names[1]) == "two" && mode == 0x8c8c);
}
void TestNames() {
  Memory m;
  unsigned addresses[] = {4094, 4200};
  m.Write(128, addresses, 8);
  m.Write(4094, "one", 4);
  m.Write(4200, "two", 4);
  std::string why;
  auto indices = [&](unsigned count, unsigned p) {
    return rb::gfx::ProgramNames(m, 7, count, p, 8188, true, reinterpret_cast<void*>(Indices), &why);
  };
  EXPECT(indices(2, 128));
  unsigned out[2]{};
  m.Read(8188, out, 8);
  EXPECT(out[0] == 41 && out[1] == ~0u);
  EXPECT(rb::gfx::ProgramNames(m, 7, 2, 128, 0x8c8c, false, reinterpret_cast<void*>(Feedback), &why));
  m.writable = false;
  EXPECT(!indices(2, 128));
  m.writable = true;
  EXPECT(!indices(~0u, 128));
  EXPECT(!indices(2, 0xfffffffc));
  EXPECT(!indices(2, 0));
  std::memset(m.data + 4094, 'x', 4096);
  EXPECT(!indices(2, 128));
  EXPECT(calls == 2);
}
}  // namespace

int main() {
  const std::string a = "uniform highp float time;";
  const std::string b = "uniform lowp float time;";
  precision = 23;
  accept_original = true;
  RunLink(a, b, 1, 0, true);
  accept_original = false;
  RunLink(a, b, 2, 2, true);
  precision = 0;
  RunLink(a, b, 2, 4, true);
  precision = 23;
  reject_retry = true;
  RunLink(a, b, 3, 2, false);
  reject_retry = false;
  fail_compile = true;
  RunLink(a, b, 1, 2, false);
  fail_compile = false;
  RunLink(a, "// " + b, 1, 0, false);
  RunLink(a, b + b, 1, 0, false);
  RunLink(a, "uniform lowp float time, scale;", 1, 0, false);
  TestNames();
  std::printf("GLES compatibility: %d failures\n", failures);
  return failures ? 1 : 0;
}
