// SPDX-License-Identifier: Apache-2.0
// RetroBug contributors.
//
// GLSL ES 1.00 (4.3.4) requires a uniform shared by the two stages to have the same precision in both. Older
// drivers did not enforce it, so some games ship shaders that current drivers refuse to link. When a link
// fails for that reason, the program is linked again with the precisions made equal.
#pragma once
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace rb::gfx {
namespace link_detail {

struct Word {
  std::string_view text;
  std::size_t at;
};

// Identifiers and single punctuation characters, with comments left out.
inline std::vector<Word> Words(std::string_view source) {
  std::vector<Word> words;
  const auto name_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
  for (std::size_t i = 0; i < source.size();) {
    const std::string_view rest = source.substr(i);
    if (rest.starts_with("//")) {
      i = std::min(source.find('\n', i), source.size());
    } else if (rest.starts_with("/*")) {
      const std::size_t close = source.find("*/", i + 2);
      i = close == std::string_view::npos ? source.size() : close + 2;
    } else if (std::isspace(static_cast<unsigned char>(source[i])) != 0) {
      ++i;
    } else {
      std::size_t end = i + 1;
      if (name_char(source[i])) {
        while (end < source.size() && name_char(source[end])) ++end;
      }
      words.push_back({source.substr(i, end - i), i});
      i = end;
    }
  }
  return words;
}

constexpr std::string_view kLevels[] = {"lowp", "mediump", "highp"};

inline int Level(std::string_view word) {
  for (int i = 0; i < 3; ++i) {
    if (word == kLevels[i]) return i;
  }
  return -1;
}

struct Uniform {
  int level;
  std::size_t at, length;  // the precision word, for rewriting it
};

// `uniform <precision> <type> <name>` followed by ';' or an array size. A list of names shares one precision
// word, and a name declared twice depends on the preprocessor: neither is touched.
inline std::map<std::string, Uniform> Uniforms(std::string_view source) {
  const auto words = Words(source);
  std::map<std::string, Uniform> found;
  std::set<std::string> repeated;
  for (std::size_t i = 0; i + 4 < words.size(); ++i) {
    const int level = Level(words[i + 1].text);
    if (words[i].text != "uniform" || level < 0) continue;
    const std::string_view after = words[i + 4].text;
    if (after != ";" && after != "[") continue;
    const std::string name{words[i + 3].text};
    if (!found.emplace(name, Uniform{level, words[i + 1].at, words[i + 1].text.size()}).second) {
      repeated.insert(name);
    }
  }
  for (const auto& name : repeated) found.erase(name);
  return found;
}

struct Shader {
  unsigned id = 0;
  bool fragment = false;
  std::string source;
  std::string edited;
};

}  // namespace link_detail

// glLinkProgram, then the retry described above. A shader always gets the guest's own source back, and a
// program that still does not link ends with the result and log of the guest's own shaders.
template <class Resolve>
bool LinkProgram(unsigned program, Resolve resolve, std::string* why) {
  using namespace link_detail;
  const auto fn = [&resolve](auto& slot, const char* name) {
    slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(resolve(name));
    return slot != nullptr;
  };
  void (*link)(unsigned) = nullptr;
  if (!fn(link, "glLinkProgram")) {
    *why = "glLinkProgram unavailable";
    return false;
  }
  link(program);

  void (*program_value)(unsigned, unsigned, int*) = nullptr;
  void (*shader_value)(unsigned, unsigned, int*) = nullptr;
  void (*attached)(unsigned, int, int*, unsigned*) = nullptr;
  void (*read_source)(unsigned, int, int*, char*) = nullptr;
  void (*write_source)(unsigned, int, const char* const*, const int*) = nullptr;
  void (*compile)(unsigned) = nullptr;
  if (!fn(program_value, "glGetProgramiv") || !fn(shader_value, "glGetShaderiv") ||
      !fn(attached, "glGetAttachedShaders") || !fn(read_source, "glGetShaderSource") ||
      !fn(write_source, "glShaderSource") || !fn(compile, "glCompileShader")) {
    return true;
  }
  constexpr unsigned kCompileStatus = 0x8b81, kLinkStatus = 0x8b82, kType = 0x8b4f, kSourceLength = 0x8b88;
  constexpr unsigned kFragment = 0x8b30, kHighFloat = 0x8df2;

  int linked = 1;  // stays 1 when the query writes nothing (no context, or not a program)
  program_value(program, kLinkStatus, &linked);
  if (linked != 0) return true;

  unsigned ids[8] = {};
  int count = 0;
  attached(program, 8, &count, ids);
  std::vector<Shader> shaders;
  for (int i = 0; i < std::min(count, 8); ++i) {
    int compiled = 0, type = 0, length = 0;
    shader_value(ids[i], kCompileStatus, &compiled);
    shader_value(ids[i], kType, &type);
    shader_value(ids[i], kSourceLength, &length);  // counts the terminator
    if (compiled == 0 || length <= 1 || length > (8 << 20)) return true;  // some other failure
    std::string source(static_cast<std::size_t>(length), '\0');
    int written = 0;
    read_source(ids[i], length, &written, source.data());
    source.resize(static_cast<std::size_t>(std::clamp(written, 0, length - 1)));
    shaders.push_back({ids[i], static_cast<unsigned>(type) == kFragment, source, source});
  }

  // Highest and lowest level each shared name is declared with.
  struct Range {
    int low = 2, high = 0;
    bool in_fragment = false;
  };
  std::map<std::string, Range> ranges;
  std::vector<std::map<std::string, Uniform>> declared;
  for (const auto& shader : shaders) {
    declared.push_back(Uniforms(shader.source));
    for (const auto& [name, uniform] : declared.back()) {
      Range& range = ranges[name];
      range.low = std::min(range.low, uniform.level);
      range.high = std::max(range.high, uniform.level);
      range.in_fragment = range.in_fragment || shader.fragment;
    }
  }

  // highp is optional in fragment shaders; a driver without it reports precision 0.
  int fragment_top = -1;
  const auto highest_for_fragment = [&] {
    if (fragment_top < 0) {
      void (*format)(unsigned, unsigned, int*, int*) = nullptr;
      int bounds[2] = {}, precision = 0;
      if (fn(format, "glGetShaderPrecisionFormat")) format(kFragment, kHighFloat, bounds, &precision);
      fragment_top = precision > 0 ? 2 : 1;
    }
    return fragment_top;
  };

  for (std::size_t s = 0; s < shaders.size(); ++s) {
    // Back to front, so earlier positions stay valid while later ones are rewritten.
    std::map<std::size_t, std::pair<std::size_t, int>> edits;
    for (const auto& [name, uniform] : declared[s]) {
      const Range& range = ranges[name];
      if (range.low == range.high) continue;
      const int level = range.in_fragment ? std::min(range.high, highest_for_fragment()) : range.high;
      if (level != uniform.level) edits[uniform.at] = {uniform.length, level};
    }
    for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit) {
      shaders[s].edited.replace(edit->first, edit->second.first, kLevels[edit->second.second]);
    }
  }

  const auto build = [&](unsigned id, const std::string& text) {
    const char* data = text.data();
    const int length = static_cast<int>(text.size());
    write_source(id, 1, &data, &length);
    compile(id);
    int compiled = 0;
    shader_value(id, kCompileStatus, &compiled);
    return compiled != 0;
  };
  std::vector<const Shader*> rewritten;
  bool all_compiled = true;
  for (const auto& shader : shaders) {
    if (shader.edited == shader.source) continue;
    rewritten.push_back(&shader);
    all_compiled = build(shader.id, shader.edited);
    if (!all_compiled) break;
  }
  if (rewritten.empty()) return true;
  if (all_compiled) {
    link(program);
    program_value(program, kLinkStatus, &linked);
  }
  // A linked program keeps its executable when its shaders are recompiled.
  for (const Shader* shader : rewritten) build(shader->id, shader->source);
  if (linked == 0 && all_compiled) link(program);
  return true;
}

}  // namespace rb::gfx
