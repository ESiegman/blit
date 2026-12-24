// Shader languages, their entry points and compilers (shaderlang.hpp). The
// text is read by its words and brackets, not parsed: a compiler reads it
// for good right after.
#include "shaderlang.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>

#include "strutil.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

// Comments (and, with `hashes`, the preprocessor's lines) made spaces: every
// place stays where it was.
std::string bare(std::string_view text, bool hashes) {
    std::string out(text);
    bool line_start = true;
    for (size_t i = 0; i < out.size();) {
        const char c = out[i];
        if (c == '\n') {
            line_start = true, ++i;
        } else if (c == '/' && i + 1 < out.size() && out[i + 1] == '/') {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if (c == '/' && i + 1 < out.size() && out[i + 1] == '*') {
            const size_t end = std::min(out.find("*/", i + 2), out.size() - 2) + 2;
            for (; i < end; ++i)
                if (out[i] != '\n') out[i] = ' ';
        } else if (c == '"') {
            for (++i; i < out.size() && out[i] != '"' && out[i] != '\n'; ++i)
                if (out[i] == '\\') ++i;
            i = std::min(i + 1, out.size());
            line_start = false;
        } else if (c == '#' && line_start && hashes) {
            for (; i < out.size() && out[i] != '\n'; ++i) {
                if (out[i] == '\\' && i + 1 < out.size() && out[i + 1] == '\n') ++i;
                else out[i] = ' ';
            }
        } else {
            if (!space(c)) line_start = false;
            ++i;
        }
    }
    return out;
}

size_t find_word(std::string_view s, std::string_view w, size_t from = 0) {
    for (size_t at = s.find(w, from); at != std::string_view::npos; at = s.find(w, at + 1))
        if ((!at || !word_char(s[at - 1])) && (at + w.size() == s.size() || !word_char(s[at + w.size()]))) return at;
    return std::string_view::npos;
}
bool has_word(std::string_view s, std::string_view w) { return find_word(s, w) != std::string_view::npos; }

// The place after the bracket that closes the one at `at`.
size_t closed(std::string_view s, size_t at) {
    int depth = 0;
    for (; at < s.size(); ++at) {
        const char c = s[at];
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if ((c == ')' || c == ']' || c == '}') && --depth == 0) return at + 1;
        else if (c == '"')
            for (++at; at < s.size() && s[at] != '"'; ++at) {}
    }
    return s.size();
}

// A function with a body, or a struct: what is said before its body, and that.
struct Piece {
    std::string_view head, body;
};
// Those at the top of a text (or in a namespace there).
void pieces(std::string_view s, std::vector<Piece>* out) {
    size_t from = 0;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '(' || s[i] == '[') {
            i = closed(s, i);
        } else if (s[i] == ';' || s[i] == '}') {
            from = ++i;
        } else if (s[i] == '{') {
            const size_t end = closed(s, i);
            const std::string_view head = trim(s.substr(from, i - from)), body = s.substr(i + 1, end - i - std::min<size_t>(2, end - i));
            if (head.starts_with("namespace") || head.starts_with("extern")) pieces(body, out);
            else out->push_back({head, body});
            from = i = end;
        } else {
            ++i;
        }
    }
}

struct Function {
    std::string attributes, before, name, params, after;
};
std::optional<Function> function(std::string_view head) {
    Function f;
    while (head.starts_with('[')) {
        const size_t end = closed(head, 0);
        f.attributes += head.substr(0, end);
        head = trim(head.substr(end));
    }
    size_t open = 0;
    while (open < head.size() && head[open] != '(') open = head[open] == '[' ? closed(head, open) : open + 1;
    if (open == head.size()) return std::nullopt;
    const size_t end = closed(head, open);
    size_t name = open;
    while (name && space(head[name - 1])) --name;
    const size_t name_end = name;
    while (name && word_char(head[name - 1])) --name;
    if (name == name_end) return std::nullopt;
    f.before = trim(head.substr(0, name));
    f.name = head.substr(name, name_end - name);
    f.params = head.substr(open + 1, end - open - std::min<size_t>(2, end - open));
    f.after = trim(head.substr(end));
    return f;
}

std::vector<std::string_view> split_top(std::string_view s, char by) {
    std::vector<std::string_view> out;
    size_t from = 0;
    int angles = 0;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '(' || s[i] == '[' || s[i] == '{') {
            i = closed(s, i);
            continue;
        }
        if (s[i] == '<') ++angles;
        if (s[i] == '>') --angles;
        if (s[i] == by && angles <= 0) out.push_back(trim(s.substr(from, i - from))), from = i + 1;
        ++i;
    }
    if (const std::string_view last = trim(s.substr(std::min(from, s.size()))); !last.empty()) out.push_back(last);
    return out;
}

// Three numbers after a word: "numthreads(8, 8, 1)".
void group_of(std::string_view s, std::string_view word, u32 out[3]) {
    const size_t at = find_word(s, word);
    if (at == std::string_view::npos) return;
    const size_t open = s.find('(', at);
    if (open == std::string_view::npos) return;
    const auto parts = split_top(s.substr(open + 1, closed(s, open) - open - 2), ',');
    u32 got[3] = {1, 1, 1};
    for (size_t i = 0; i < parts.size() && i < 3; ++i) got[i] = static_cast<u32>(std::strtoul(std::string(parts[i]).c_str(), nullptr, 10));
    if (got[0] && got[1] && got[2]) std::copy(got, got + 3, out);  // (a name of a constant's: not known)
}

// GLSL's stage: 'f', 'c', or 0 with what it is instead.
char glsl_stage(std::string_view code, std::string_view path, std::string* why) {
    const std::string ext = str_lower(path.substr(std::min(path.size(), path.rfind('.') + 1)));
    if (ext == "frag" || ext == "fsh" || ext == "fs") return 'f';
    if (ext == "comp") return 'c';
    static constexpr std::pair<const char*, const char*> kOthers[] = {
        {"vert", "a vertex"}, {"vsh", "a vertex"}, {"vs", "a vertex"}, {"geom", "a geometry"}, {"tesc", "a tessellation"}, {"tese", "a tessellation"}, {"mesh", "a mesh"}, {"task", "a task"},
        {"rgen", "a ray tracing"}, {"rint", "a ray tracing"}, {"rahit", "a ray tracing"}, {"rchit", "a ray tracing"}, {"rmiss", "a ray tracing"}, {"rcall", "a ray tracing"}};
    const char* other = nullptr;
    for (const auto& [e, what] : kOthers)
        if (ext == e) other = what;
    if (!other && has_word(code, "local_size_x")) return 'c';
    if (!other && has_word(code, "gl_Position")) other = "a vertex";
    if (!other) return 'f';
    *why = std::string("it is ") + other + " shader: the sandbox runs fragment and compute shaders";
    return 0;
}

struct Version {
    size_t line = 0, end = 0;  // the text's bytes of the line it is on (end 0: none)
    u32 lines = 0;             // the lines before the one after it
    bool kept = false;         // Vulkan's GLSL takes it
};
Version glsl_version(std::string_view text) {
    const std::string code = bare(text, false);
    Version v;
    for (size_t at = 0; at < code.size();) {
        const size_t end = std::min(code.find('\n', at), code.size());
        std::string_view l = trim(std::string_view(code).substr(at, end - at));
        ++v.lines;
        if (l.starts_with('#') && trim(l.substr(1)).starts_with("version")) {
            l = trim(trim(l.substr(1)).substr(7));
            const int n = std::atoi(std::string(l).c_str());
            v.line = at, v.end = std::min(end + 1, text.size());
            v.kept = has_word(l, "es") ? n >= 310 : n >= 140 && n != 300;
            return v;
        }
        if (!l.empty()) break;
        at = end + 1;
    }
    return {};
}

// What Shadertoy gives a shader, each a line of its block (or a sampler).
constexpr std::pair<const char*, const char*> kToy[] = {
    {"iResolution", "vec3 iResolution;"}, {"iTime", "float iTime;"}, {"iTimeDelta", "float iTimeDelta;"}, {"iFrameRate", "float iFrameRate;"}, {"iFrame", "int iFrame;"},
    {"iMouse", "vec4 iMouse;"}, {"iDate", "vec4 iDate;"}, {"iSampleRate", "float iSampleRate;"}, {"iChannelTime", "float iChannelTime[4];"}, {"iChannelResolution", "vec3 iChannelResolution[4];"}};
constexpr const char* kToyPictures[] = {"iChannel0", "iChannel1", "iChannel2", "iChannel3"};

std::string glsl_whole(std::string_view text, bool compute) {
    const std::string code = bare(text, true);
    const Version v = glsl_version(text);
    const bool toy = shader_toy(ShaderLang::kGlsl, text);
    std::string out = v.kept ? std::string(text.substr(0, v.end)) : "#version 450\n";
    if (!out.ends_with('\n')) out += '\n';
    out += "#extension GL_GOOGLE_include_directive : enable\n";
    if (!v.kept) out += "#define varying in\n#define texture2D texture\n#define textureCube texture\n";
    if (!compute && (toy || has_word(code, "gl_FragColor"))) out += "layout(location = 0) out vec4 blit_colour;\n#define gl_FragColor blit_colour\n";
    if (toy) {
        // (Those it uses and does not declare itself.)
        const auto wanted = [&](std::string_view name) {
            if (name != "iResolution" && !has_word(code, name)) return false;
            return std::ranges::none_of(split_top(code, ';'), [&](std::string_view d) { return d.starts_with("uniform") && has_word(d, name); });
        };
        std::string block;
        for (const auto& [name, line] : kToy)
            if (wanted(name)) block += std::string("    ") + line + "\n";
        if (!block.empty()) out += "layout(std140) uniform Shadertoy {\n" + block + "};\n";
        for (const char* p : kToyPictures)
            if (wanted(p)) out += std::string("uniform sampler2D ") + p + ";\n";
    }
    out += "#line " + std::to_string(v.kept ? v.lines + 1 : 1) + "\n";
    if (v.kept) {
        out += text.substr(v.end);
    } else {
        // (Its own #version, one Vulkan does not take, made a comment.)
        out += text.substr(0, v.line);
        if (v.end) out += "//";
        out += text.substr(v.line);
    }
    if (toy) out += "\nvoid main() { mainImage(blit_colour, vec2(gl_FragCoord.x, iResolution.y - gl_FragCoord.y)); }\n";
    return out;
}

// A Metal fragment shader's vertex shader: what it takes ([[stage_in]]'s
// struct) given from 0, 0 at the picture's top left to 1, 1.
std::string metal_vertex(std::string_view text, const ShaderEntry& entry) {
    const std::string code = bare(text, true);
    std::vector<Piece> all;
    pieces(code, &all);
    std::string takes;
    for (const Piece& p : all) {
        const auto f = function(p.head);
        if (!f || f->name != entry.name) continue;
        for (const std::string_view param : split_top(f->params, ','))
            if (has_word(param, "stage_in")) {
                std::string_view type = param;
                if (type.starts_with("const ")) type = trim(type.substr(6));
                size_t n = 0;
                while (n < type.size() && (word_char(type[n]) || type[n] == ':')) ++n;
                takes = type.substr(0, n);
            }
    }
    if (const size_t colon = takes.rfind(':'); colon != std::string::npos) takes.erase(0, colon + 1);
    std::string fields, sets;
    for (const Piece& p : all) {
        if (takes.empty() || !p.head.starts_with("struct") || trim(p.head.substr(6)) != takes) continue;
        for (const std::string_view field : split_top(p.body, ';')) {
            static constexpr const char* kGiven[] = {"position", "point_size", "clip_distance", "front_facing", "point_coord", "sample_id", "sample_mask", "primitive_id",
                                                     "render_target_array_index", "viewport_array_index", "barycentric_coord", "thread_index_in_quadgroup", "color"};
            const size_t attribute = field.find("[[");
            const std::string_view attributes = attribute == std::string_view::npos ? std::string_view() : field.substr(attribute);
            if (std::ranges::any_of(kGiven, [&](const char* w) { return has_word(attributes, w); })) continue;
            const std::string_view plain = trim(field.substr(0, attribute));
            const size_t type_end = plain.find_first_of(" \t\n");
            if (type_end == std::string_view::npos) continue;
            const std::string type(plain.substr(0, type_end));
            fields += "    " + std::string(field) + ";\n";
            const char* const last = type.empty() ? "" : &type.back();
            const bool real = type.contains("float") || type.contains("half");
            if (!real) continue;
            const char* const value = *last == '2' ? "(uv)" : *last == '3' ? "(float3(uv, 0))" : *last == '4' ? "(float4(uv, 0, 1))" : "(uv.x)";
            for (const std::string_view name : split_top(plain.substr(type_end), ',')) sets += "    o." + std::string(name) + " = " + type + value + ";\n";
        }
    }
    return "\nstruct blit_vertex_out {\n    metal::float4 blit_position [[position]];\n" + fields +
           "};\nvertex blit_vertex_out blit_vertex(uint blit_id [[vertex_id]]) {\n    using namespace metal;\n    const float2 uv = float2((blit_id << 1) & 2, blit_id & 2);\n    blit_vertex_out o = {};\n"
           "    o.blit_position = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);\n" +
           sets + "    return o;\n}\n";
}


// a/b/../c as a/c.
std::string plain_path(const std::string& path) {
    std::vector<std::string_view> parts;
    for (size_t at = 0; at <= path.size();) {
        const size_t end = std::min(path.find('/', at), path.size());
        const std::string_view p = std::string_view(path).substr(at, end - at);
        if (p == ".." && !parts.empty() && parts.back() != "..") parts.pop_back();
        else if (!p.empty() && p != ".") parts.push_back(p);
        at = end + 1;
    }
    std::string out;
    for (const std::string_view p : parts) out += (out.empty() && !path.starts_with('/') ? "" : "/") + std::string(p);
    return out;
}

// What a line takes in: a file's name ("": nothing), and whether it is an
// #include, which another text can stand in for.
std::string taken_in(ShaderLang lang, std::string_view line, bool* include) {
    line = trim(line);
    *include = line.starts_with('#') && trim(line.substr(1)).starts_with("include");
    const auto quoted = [&]() -> std::string {
        const size_t a = line.find('"'), b = a == std::string_view::npos ? a : line.find('"', a + 1);
        return b == std::string_view::npos ? std::string() : std::string(line.substr(a + 1, b - a - 1));
    };
    if (*include) return quoted();
    if (lang != ShaderLang::kSlang) return {};
    if (line.starts_with("__exported ")) line = trim(line.substr(11));
    for (const std::string_view word : {"import ", "__include ", "implementing "}) {
        if (!line.starts_with(word)) continue;
        if (std::string q = quoted(); !q.empty()) return q.contains('.') ? q : q + ".slang";
        std::string name(trim(line.substr(word.size(), line.find(';') - word.size())));
        if (name.empty() || !std::ranges::all_of(name, [](char c) { return word_char(c) || c == '.'; })) return {};
        std::ranges::replace(name, '.', '/');
        return name + ".slang";
    }
    return {};
}

std::vector<std::string> glslang_args(const ShaderJob& j) {
    std::vector<std::string> a = {"-V", "-R", "--aml", "--amb", "--error-column", "-S", j.entry.compute ? "comp" : "frag", "-I" + j.dir, "-o", j.out};
    if (j.from == ShaderLang::kHlsl) a.insert(a.end(), {"-D", "-e", j.entry.name, "--stb", "16", "--ssb", "32", "--suavb", "48"});
    a.push_back(j.in);
    return a;
}
std::vector<std::string> glslc_args(const ShaderJob& j) {
    return {std::string("-fshader-stage=") + (j.entry.compute ? "compute" : "fragment"), "-fauto-bind-uniforms", "-fauto-map-locations", "-I", j.dir, "-o", j.out, j.in};
}
std::vector<std::string> dxc_args(const ShaderJob& j) {
    return {"-spirv", "-T", j.entry.compute ? "cs_6_0" : "ps_6_0", "-E", j.entry.name, "-I", j.dir, "-fvk-t-shift", "16", "all", "-fvk-s-shift", "32", "all", "-fvk-u-shift", "48", "all", "-Fo", j.out, j.in};
}
std::vector<std::string> slangc_args(const ShaderJob& j, const char* target) {
    std::vector<std::string> a = {j.in, "-target", target, "-entry", j.entry.name, "-stage", j.entry.compute ? "compute" : "fragment", "-I", j.dir, "-o", j.out};
    // (HLSL's registers count textures, samplers and buffers each from 0; Vulkan's bindings are one count.)
    if (j.from == ShaderLang::kHlsl) a.insert(a.end(), {"-fvk-b-shift", "0", "all", "-fvk-t-shift", "16", "all", "-fvk-s-shift", "32", "all", "-fvk-u-shift", "48", "all"});
    return a;
}
std::vector<std::string> cross_args(const ShaderJob& j) { return {"--msl", "--msl-version", "20300", "--output", j.out, j.in}; }

}  // namespace

ShaderLang shader_lang(std::string_view path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string_view::npos || path.find('/', dot) != std::string_view::npos) return ShaderLang::kNone;
    static constexpr std::pair<const char*, ShaderLang> kEndings[] = {
        {"glsl", ShaderLang::kGlsl}, {"frag", ShaderLang::kGlsl}, {"comp", ShaderLang::kGlsl}, {"vert", ShaderLang::kGlsl}, {"geom", ShaderLang::kGlsl}, {"tesc", ShaderLang::kGlsl},
        {"tese", ShaderLang::kGlsl}, {"mesh", ShaderLang::kGlsl}, {"task", ShaderLang::kGlsl}, {"rgen", ShaderLang::kGlsl}, {"rint", ShaderLang::kGlsl}, {"rahit", ShaderLang::kGlsl},
        {"rchit", ShaderLang::kGlsl}, {"rmiss", ShaderLang::kGlsl}, {"rcall", ShaderLang::kGlsl}, {"vsh", ShaderLang::kGlsl}, {"fsh", ShaderLang::kGlsl}, {"hlsl", ShaderLang::kHlsl},
        {"fx", ShaderLang::kHlsl}, {"slang", ShaderLang::kSlang}, {"metal", ShaderLang::kMetal}};
    const std::string ext = str_lower(path.substr(dot + 1));
    for (const auto& [e, lang] : kEndings)
        if (ext == e) return lang;
    return ShaderLang::kNone;
}

const char* shader_lang_name(ShaderLang lang) {
    switch (lang) {
        case ShaderLang::kGlsl: return "GLSL";
        case ShaderLang::kHlsl: return "HLSL";
        case ShaderLang::kSlang: return "Slang";
        case ShaderLang::kMetal: return "Metal";
        case ShaderLang::kSpirv: return "SPIR-V";
        case ShaderLang::kNone: break;
    }
    return "";
}

bool shader_toy(ShaderLang lang, std::string_view text) {
    if (lang != ShaderLang::kGlsl) return false;
    const std::string code = bare(text, true);
    std::vector<Piece> all;
    pieces(code, &all);
    bool image = false;
    for (const Piece& p : all)
        if (const auto f = function(p.head)) {
            if (f->name == "main") return false;
            image = image || f->name == "mainImage";
        }
    return image;
}

std::vector<ShaderEntry> shader_entries(ShaderLang lang, std::string_view text, std::string_view path, std::string* why) {
    const std::string code = bare(text, true);
    std::vector<ShaderEntry> out;
    if (lang == ShaderLang::kGlsl) {
        const char stage = glsl_stage(code, path, why);
        if (!stage) return {};
        if (!has_word(code, "main") && !shader_toy(lang, text)) return *why = "it has no main (or Shadertoy's mainImage)", out;
        ShaderEntry e{.name = "main", .compute = stage == 'c'};
        if (e.compute) {
            u32 size[3] = {1, 1, 1};
            static constexpr const char* kSides[] = {"local_size_x", "local_size_y", "local_size_z"};
            for (int i = 0; i < 3; ++i)
                if (const size_t at = find_word(code, kSides[i]); at != std::string::npos)
                    if (const size_t eq = code.find('=', at); eq != std::string::npos) size[i] = std::max(1u, static_cast<u32>(std::strtoul(code.c_str() + eq + 1, nullptr, 10)));
            std::copy(size, size + 3, e.group);
        }
        return {e};
    }
    std::vector<Piece> all;
    pieces(code, &all);
    bool vertex = false;
    for (const Piece& p : all) {
        const auto f = function(p.head);
        if (!f) continue;
        ShaderEntry e{.name = f->name};
        bool take = false;
        if (lang == ShaderLang::kMetal) {
            const std::string said = f->attributes + " " + f->before;
            e.compute = has_word(said, "kernel");
            take = e.compute || has_word(said, "fragment");
            vertex = vertex || has_word(said, "vertex");
        } else {
            const std::string attributes = str_lower(f->attributes);
            e.compute = has_word(attributes, "numthreads") || has_word(attributes, "compute");
            take = e.compute || has_word(attributes, "fragment") || has_word(attributes, "pixel");
            const bool stage = has_word(attributes, "shader");
            const std::string back = str_lower(f->after), given = str_lower(f->params);
            const auto colour = [](std::string_view s) { return s.contains("sv_target") || s.starts_with(": color") || s.starts_with(":color"); };
            if (!take && !stage) {
                take = colour(back) || given.contains("sv_target");
                // (or a struct of them given back)
                const std::string_view type = trim(std::string_view(f->before).substr(f->before.find_last_of(" \t\n") + 1));
                for (const Piece& s : all)
                    if (!take && s.head.starts_with("struct") && trim(s.head.substr(6)) == type) take = str_lower(s.body).contains("sv_target");
            }
            vertex = vertex || has_word(attributes, "vertex") || back.contains("sv_position");
            if (e.compute) group_of(f->attributes, "numthreads", e.group);
        }
        if (take) out.push_back(std::move(e));
    }
    if (out.empty())
        *why = vertex ? "it has only a vertex shader: the sandbox runs fragment and compute shaders"
                      : std::string("it has no fragment or compute shader") + (lang == ShaderLang::kMetal ? " (a fragment or kernel function)" : lang == ShaderLang::kHlsl ? " (a function that gives SV_Target, or with [numthreads])" : " ([shader(\"fragment\")] or [shader(\"compute\")])");
    return out;
}

std::string shader_whole(ShaderLang lang, std::string_view text, const ShaderEntry& entry) {
    if (lang == ShaderLang::kGlsl) return glsl_whole(text, entry.compute);
    if (lang == ShaderLang::kMetal && !entry.compute) return std::string(text) + metal_vertex(text, entry);
    return std::string(text);
}

std::vector<std::string> shader_sources(ShaderLang lang, const std::string& path, const std::string& text, const std::function<bool(const std::string&, std::string*)>& read, std::string* joined) {
    std::vector<std::string> found{path};
    const auto one = [&](const auto& self, const std::string& file, const std::string& body, int depth) -> std::string {
        std::string out;
        const std::string code = bare(body, false);
        u32 line = 0;
        for (size_t at = 0; at < body.size();) {
            const size_t end = std::min(body.find('\n', at), body.size());
            ++line;
            bool include = false, put = false;
            const std::string name = taken_in(lang, std::string_view(code).substr(at, end - at), &include);
            if (!name.empty() && depth < 16 && found.size() < 64) {
                const std::string full = plain_path(name[0] == '/' ? name : std::string(path_dir(file)) + "/" + name);
                std::string inside;
                const bool seen = std::ranges::find(found, full) != found.end();
                if (seen ? joined && include && read(full, &inside) : read(full, &inside)) {
                    if (!seen) found.push_back(full);
                    const std::string whole = self(self, full, inside, depth + 1);
                    if (include && joined) out += "#line 1 \"" + full + "\"\n" + whole + (whole.ends_with('\n') ? "" : "\n") + "#line " + std::to_string(line + 1) + " \"" + file + "\"\n", put = true;
                }
            }
            if (!put) out += body.substr(at, end + 1 - at);
            at = end + 1;
        }
        return out;
    };
    std::string whole = one(one, path, text, 0);
    if (joined) *joined = std::move(whole);
    return found;
}

std::string shader_own_name(std::string_view name, std::string_view text) {
    std::string out;
    for (size_t at = 0; at < name.size();) {
        size_t end = at;
        while (end < name.size() && word_char(name[end])) ++end;
        std::string_view w = name.substr(at, end - at);
        if (!w.empty() && !std::isdigit(static_cast<unsigned char>(w[0])) && !has_word(text, w)) {
            std::string_view s = w;
            while (!s.empty() && std::isdigit(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            if (s.size() > 1 && s.size() < w.size() && s.back() == '_' && has_word(text, s.substr(0, s.size() - 1))) w = s.substr(0, s.size() - 1);
            else if (s = w.substr(0, w.size() - 1); w.back() == '0' && has_word(text, s)) w = s;
        }
        out += w;
        if (end == at) out += name[end++];
        at = end;
    }
    return out;
}

std::span<const ShaderTool> shader_tools() {
    using enum ShaderLang;
    static const std::vector<ShaderTool> tools = {
        {"glslang", {"glslangValidator", "glslang"}, {kGlsl}, kSpirv, "glslangValidator", true, glslang_args},
        {"glslc", {"glslc"}, {kGlsl}, kSpirv, "glslc", true, glslc_args},
        {"DXC", {"dxc"}, {kHlsl}, kSpirv, "dxc", false, dxc_args},
        {"slangc", {"slangc"}, {kSlang, kHlsl}, kSpirv, "slangc", false, [](const ShaderJob& j) { return slangc_args(j, "spirv"); }},
        {"slangc", {"slangc"}, {kSlang, kHlsl}, kMetal, "slangc", false, [](const ShaderJob& j) { return slangc_args(j, "metal"); }},
        {"glslang", {"glslangValidator", "glslang"}, {kHlsl}, kSpirv, "glslangValidator", true, glslang_args},
        {"SPIRV-Cross", {"spirv-cross"}, {kSpirv}, kMetal, "spirv-cross", true, cross_args},
    };
    return tools;
}

std::vector<const ShaderTool*> shader_way(ShaderLang lang, ShaderLang want, const std::function<bool(const ShaderTool&)>& have, const ShaderTool** missing, bool* ready) {
    *missing = nullptr;
    if (*ready = lang == want; *ready) return {};
    std::vector<std::vector<const ShaderTool*>> ways;
    const auto reads = [](const ShaderTool& t, ShaderLang l) { return std::ranges::find(t.reads, l) != t.reads.end(); };
    for (const ShaderTool& t : shader_tools())
        if (reads(t, lang) && t.makes == want) ways.push_back({&t});
    for (const ShaderTool& t : shader_tools())
        for (const ShaderTool& u : shader_tools())
            if (reads(t, lang) && t.makes != want && reads(u, t.makes) && u.makes == want) ways.push_back({&t, &u});
    for (const auto& w : ways)
        if (std::ranges::all_of(w, [&](const ShaderTool* t) { return have(*t); })) return w;
    // (The best that can be installed from the usual packages, else the best.)
    const auto easy = std::ranges::find_if(ways, [&](const auto& w) { return std::ranges::all_of(w, [&](const ShaderTool* t) { return t->packaged || have(*t); }); });
    if (!ways.empty())
        for (const ShaderTool* t : easy != ways.end() ? *easy : ways.front())
            if (!*missing && !have(*t)) *missing = t;
    return {};
}

}  // namespace blit
