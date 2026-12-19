// SPDX-License-Identifier: Apache-2.0
// Adapted from Armbat, Copyright 2026 dima-xd, runtime/src/hle/guest_gles.cpp (53563f0).
// RetroBug changes: platform symbol resolver, per-context precision and bounded source reads.
#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rb::gfx {
// ---- uniform precision across the two stages -------------------------------
//
// GLSL ES 1.00 section 4.3.4: uniforms with the same name must match in type and
// precision across the shaders linked into one program. The drivers of the era
// this container exists for did not enforce it, so an archive can ship a pair
// that disagrees: N.O.V.A. 3 declares `uniform highp float WaveTime` in a vertex
// shader and `lowp` in the fragment one, a current Mali compiler refuses the
// link ("L0001 The fragment floating-point variable WaveTime does not match the
// vertex variable WaveTime"), and the effect it drives never renders.
//
// Only a link the driver refused is touched, so a driver that accepts such a
// pair links it exactly as shipped. Sources are read back from the driver,
// which holds them for as long as the shader exists, including one deleted
// while still attached.

// One `uniform <precision> <type> <name>;` the scanner understood, and where the
// precision word sits so it can be replaced in place.
struct UniformDecl {
    std::string name;
    int rank = 0;
    std::size_t precision_at = 0;
    std::size_t precision_len = 0;
};

// lowp < mediump < highp; 0 means no qualifier, which is left alone: its meaning
// depends on the stage's default precision, and changing one is not a local edit.
inline int PrecisionRank(std::string_view word) {
    if (word == "lowp") { return 1; }
    if (word == "mediump") { return 2; }
    if (word == "highp") { return 3; }
    return 0;
}

inline const char* PrecisionName(int rank) {
    return rank == 1 ? "lowp" : rank == 2 ? "mediump" : "highp";
}

inline bool IdentifierChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// The GLSL ES 1.00 whitespace set, section 3.1.
inline bool SpaceChar(char c) {
    return c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r' || c == '\n';
}

// highp is optional in the fragment language (GLSL ES 1.00 section 4.5.4), and
// a driver without it reports the fragment highp float format as precision 0.
// First read after a failed link, so a context is current.
template<class Resolve>
inline int FragmentHighestRank(Resolve resolve) {
    const auto query = reinterpret_cast<void (*)(unsigned, unsigned, int*, int*)>(resolve("glGetShaderPrecisionFormat"));
    int range[2] = {};
    int precision = 0;
    if (query) query(0x8b30, 0x8df2, range, &precision);
    return precision > 0 ? 3 : 2;
}

// Declarations with an explicit precision qualifier and a single name.
// Deliberately narrow: a declaration this does not recognise stays as it was.
inline std::vector<UniformDecl> ScanUniforms(const std::string& source) {
    // Comments are blanked in place, so offsets into `code` address `source`
    // and a commented-out declaration cannot invent a disagreement.
    std::string code = source;
    std::size_t i = 0;
    while (i + 1 < code.size()) {
        std::size_t end = 0;
        if (code[i] == '/' && code[i + 1] == '/') {
            end = std::min(code.find('\n', i), code.size());
        } else if (code[i] == '/' && code[i + 1] == '*') {
            const std::size_t close = code.find("*/", i + 2);
            end = close == std::string::npos ? code.size() : close + 2;
        } else {
            ++i;
            continue;
        }
        for (; i < end; ++i) {
            if (code[i] != '\n') { code[i] = ' '; }
        }
    }

    const auto skip_space = [&code](std::size_t at) {
        while (at < code.size() && SpaceChar(code[at])) { ++at; }
        return at;
    };
    const auto word_at = [&code](std::size_t at) {
        std::size_t end = at;
        while (end < code.size() && IdentifierChar(code[end])) { ++end; }
        return std::string_view(code).substr(at, end - at);
    };
    std::vector<UniformDecl> found;
    std::size_t at = 0;
    while ((at = code.find("uniform", at)) != std::string::npos) {
        const std::size_t keyword = at;
        at += 7;
        if ((keyword > 0 && IdentifierChar(code[keyword - 1])) ||
            (at < code.size() && IdentifierChar(code[at]))) {
            continue;  // part of a longer identifier
        }
        std::size_t next = skip_space(at);
        const std::string_view precision = word_at(next);
        const int rank = PrecisionRank(precision);
        if (rank == 0) {
            continue;
        }
        const std::size_t precision_at = next;
        next = skip_space(next + precision.size());
        const std::string_view type = word_at(next);
        next = skip_space(next + type.size());
        const std::string_view name = word_at(next);
        if (type.empty() || name.empty()) {
            continue;
        }
        // `uniform lowp float a, b;` gives both names one qualifier, so it
        // cannot be rewritten for one of them.
        const std::size_t end = code.find(';', next);
        if (end == std::string::npos || code.find(',', next) < end) {
            continue;
        }
        found.push_back(UniformDecl{std::string(name), rank, precision_at, precision.size()});
    }
    return found;
}

// Gives each named uniform its wanted precision, back to front so the offsets
// the scan took stay valid.
inline std::string MatchPrecision(std::string source, const std::vector<UniformDecl>& decls,
                           const std::unordered_map<std::string, int>& wanted) {
    for (auto it = decls.rbegin(); it != decls.rend(); ++it) {
        const auto found = wanted.find(it->name);
        if (found != wanted.end() && found->second != it->rank) {
            source.replace(it->precision_at, it->precision_len, PrecisionName(found->second));
        }
    }
    return source;
}


// Runs after every link and costs one status query when it succeeded. When the
// driver refused it and the attached shaders declare one uniform at different
// precisions, declares it at the highest of them the fragment stage supports and
// links again. Either way the shaders end with the guest's source, and a program
// that still does not link ends with the guest's own link, so nothing changes
// outside this bug.
template<class Resolve>
void MatchUniformPrecision(unsigned int program, void (*link)(unsigned int), Resolve resolve) {
    static const auto get_program =
        reinterpret_cast<void (*)(unsigned int, unsigned int, int*)>(resolve("glGetProgramiv"));
    static const auto get_shader = reinterpret_cast<void (*)(unsigned int, unsigned int, int*)>(resolve("glGetShaderiv"));
    static const auto get_attached =
        reinterpret_cast<void (*)(unsigned int, int, int*, unsigned int*)>(resolve("glGetAttachedShaders"));
    static const auto get_source =
        reinterpret_cast<void (*)(unsigned int, int, int*, char*)>(resolve("glGetShaderSource"));
    static const auto set_source =
        reinterpret_cast<void (*)(unsigned int, int, const char* const*, const int*)>(resolve("glShaderSource"));
    static const auto compile = reinterpret_cast<void (*)(unsigned int)>(resolve("glCompileShader"));
    if (get_program == nullptr || get_shader == nullptr || get_attached == nullptr ||
        get_source == nullptr || set_source == nullptr || compile == nullptr) {
        return;
    }
    // Stays 1 when the query writes nothing: no current context, or a name that
    // is not a program, which raises the same error the link already raised.
    int linked = 1;
    get_program(program, 0x8b82 /* GL_LINK_STATUS */, &linked);
    if (linked != 0) {
        return;
    }

    struct Stage {
        unsigned int shader = 0;
        bool fragment = false;
        std::string source;
        std::vector<UniformDecl> uniforms;
    };
    unsigned int shaders[8] = {};
    int attached = 0;
    get_attached(program, 8, &attached, shaders);
    std::vector<Stage> stages;
    for (int i = 0; i < std::min(attached, 8); ++i) {
        Stage stage;
        stage.shader = shaders[i];
        int compiled = 0;
        int type = 0;
        int length = 0;
        get_shader(stage.shader, 0x8b81 /* GL_COMPILE_STATUS */, &compiled);
        get_shader(stage.shader, 0x8b4f /* GL_SHADER_TYPE */, &type);
        get_shader(stage.shader, 0x8b88 /* GL_SHADER_SOURCE_LENGTH */, &length);
        if (compiled == 0 || length <= 1 || length > (8 << 20) + 1) {
            return;  // the link failed for another reason, or there is no source to read
        }
        stage.source.resize(static_cast<std::size_t>(length));  // the length counts the terminator
        int written = 0;
        get_source(stage.shader, length, &written, stage.source.data());
        stage.source.resize(static_cast<std::size_t>(std::clamp(written, 0, length - 1)));
        stage.fragment = type == 0x8b30 /* GL_FRAGMENT_SHADER */;
        stage.uniforms = ScanUniforms(stage.source);
        stages.push_back(std::move(stage));
    }

    struct Usage {
        int stages = 0;
        int low = 3;
        int high = 1;
        bool fragment = false;
        bool ambiguous = false;
        std::size_t last_stage = 0;
    };
    std::unordered_map<std::string, Usage> usage;
    for (std::size_t s = 0; s < stages.size(); ++s) {
        for (const UniformDecl& decl : stages[s].uniforms) {
            Usage& use = usage[decl.name];
            if (use.stages > 0 && use.last_stage == s) {
                // Declared twice in one shader: preprocessor branches, and which
                // one the compiler took is not something this can tell.
                use.ambiguous = true;
                continue;
            }
            use.last_stage = s;
            ++use.stages;
            use.low = std::min(use.low, decl.rank);
            use.high = std::max(use.high, decl.rank);
            use.fragment = use.fragment || stages[s].fragment;
        }
    }
    std::unordered_map<std::string, int> wanted;
    for (const auto& [name, use] : usage) {
        if (use.stages > 1 && !use.ambiguous && use.low != use.high) {
            wanted[name] = use.fragment ? std::min(use.high, FragmentHighestRank(resolve)) : use.high;
        }
    }
    if (wanted.empty()) {
        return;
    }

    const auto recompile = [](const Stage& stage, const std::string& text) {
        const char* data = text.c_str();
        const int size = static_cast<int>(text.size());
        set_source(stage.shader, 1, &data, &size);
        compile(stage.shader);
        int compiled = 0;
        get_shader(stage.shader, 0x8b81 /* GL_COMPILE_STATUS */, &compiled);
        return compiled != 0;
    };
    std::vector<const Stage*> changed;
    bool compiled = true;
    for (const Stage& stage : stages) {
        const std::string text = MatchPrecision(stage.source, stage.uniforms, wanted);
        if (text != stage.source) {
            changed.push_back(&stage);
            if (!recompile(stage, text)) {
                compiled = false;
                break;
            }
        }
    }
    if (compiled) {
        link(program);
        get_program(program, 0x8b82 /* GL_LINK_STATUS */, &linked);
    }
    // A shader can be attached to other programs too, so it gets back the source
    // the guest gave it. A program already linked keeps its executable when its
    // shaders are recompiled (GLES 2.0.25 section 2.10.3).
    for (const Stage* stage : changed) {
        recompile(*stage, stage->source);
    }
    if (linked != 0) {
        return;
    }
    if (compiled) link(program);  // Preserve the original failure when the retry fails too.
}

template<class Resolve>
bool LinkProgram(unsigned program, Resolve resolve, std::string* why) {
    static const auto link = reinterpret_cast<void (*)(unsigned)>(resolve("glLinkProgram"));
    if (!link) {
        *why = "glLinkProgram unavailable";
        return false;
    }
    link(program);
    MatchUniformPrecision(program, link, resolve);
    return true;
}
}  // namespace rb::gfx
