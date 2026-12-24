// SPIR-V (gpucode.hpp's adapter): what a Vulkan or OpenCL driver is given,
// whatever GPU it is for, as each shading language's compiler makes it: a
// table of languages (kLanguages), each with the tools that can, the first
// that is there used. Their text is the same, SPIRV-Tools' own.
//
// Which stage a shader is for, and where it starts, are found in its file's
// name and its text; the compiler's options asked for go after those and win.
#include <algorithm>
#include <array>
#include <charconv>
#include <span>

#include "gpucode.hpp"
#include "ir.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

const std::vector<CountShown> kCounts = {
    {"work-group", "{x}\xC3\x97{y}\xC3\x97{z}"},
    {"shared", "{shared:b}", CountShown::kNotZero},
    {"buffers", "{buffers}", CountShown::kNotZero},
    {"images", "{images}", CountShown::kNotZero},
};

i64 number(std::string_view s, i64 none = 0) {
    i64 n = none;
    std::from_chars(s.data(), s.data() + s.size(), n);
    return n;
}

std::string_view base_name(std::string_view p) { return p.substr(p.find_last_of('/') + 1); }
bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// ---------------------------------------------------------------- the languages

// A file with its comments blanked, for what is looked for in it.
std::string without_comments(std::string_view s) {
    std::string out(s);
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        if (out[i] != '/' || (out[i + 1] != '/' && out[i + 1] != '*')) continue;
        const bool line = out[i + 1] == '/';
        const size_t end = std::min(out.find(line ? "\n" : "*/", i + 2), out.size());
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(i), out.begin() + static_cast<std::ptrdiff_t>(std::min(end + (line ? 0 : 2), out.size())), ' ');
        i = end;
    }
    return out;
}

bool has_word(std::string_view s, std::string_view w) {
    for (size_t at = s.find(w); at != std::string_view::npos; at = s.find(w, at + 1))
        if ((at == 0 || !word_char(s[at - 1])) && (at + w.size() >= s.size() || !word_char(s[at + w.size()]))) return true;
    return false;
}

// A stage by glslc's name for it, from the ending glslc and glslang know it by ("blur.comp", "blur.comp.glsl").
constexpr std::pair<std::string_view, std::string_view> kStages[] = {
    {"comp", "compute"}, {"vert", "vertex"}, {"vsh", "vertex"}, {"frag", "fragment"}, {"fsh", "fragment"}, {"geom", "geometry"}, {"tesc", "tesscontrol"}, {"tese", "tesseval"},
    {"mesh", "mesh"}, {"task", "task"}, {"rgen", "rgen"}, {"rint", "rint"}, {"rahit", "rahit"}, {"rchit", "rchit"}, {"rmiss", "rmiss"}, {"rcall", "rcall"},
};
std::string_view glsl_stage(std::string_view file, std::string_view text) {
    std::string_view name = base_name(file);
    if (name.ends_with(".glsl")) name.remove_suffix(5);
    for (const auto& [end, stage] : kStages)
        if (name.size() > end.size() && name.ends_with(end) && name[name.size() - end.size() - 1] == '.') return stage;
    if (text.find("local_size_") != std::string_view::npos) return "compute";
    if (has_word(text, "gl_Position")) return "vertex";
    return "fragment";
}
// (glslang's name for it: the ending itself.)
std::string glslang_stage(std::string_view stage) {
    for (const auto& [end, s] : kStages)
        if (s == stage) return std::string(end);
    return "comp";
}

// An HLSL file's entry point and its stage ("cs", "ps", "vs"; "lib": it says so itself).
struct Entry {
    std::string name = "main", stage = "cs";
};
Entry hlsl_entry(std::string_view text) {
    Entry e;
    // The function whose name is after `from`: the word before the first bracket.
    auto name_after = [&](size_t from) {
        for (size_t at = text.find('(', from); at != std::string_view::npos;) {
            size_t end = at;
            while (end > from && text[end - 1] == ' ') --end;
            size_t begin = end;
            while (begin > from && word_char(text[begin - 1])) --begin;
            if (begin < end) return std::string(text.substr(begin, end - begin));
            at = text.find('(', at + 1);
        }
        return std::string();
    };
    if (text.find("[shader(") != std::string_view::npos) return {"", "lib"};
    if (const size_t at = text.find("[numthreads"); at != std::string_view::npos) {
        if (std::string n = name_after(std::min(text.find(']', at), text.size())); !n.empty()) e.name = n;
        return e;
    }
    // A function given a meaning on its way out: ") : SV_Target", ") : SV_Position", or by its usual name.
    for (const auto& [meaning, stage] : {std::pair<std::string_view, const char*>{"SV_Target", "ps"}, {"SV_TARGET", "ps"}, {"SV_Position", "vs"}, {"SV_POSITION", "vs"}})
        for (size_t at = text.find(meaning); at != std::string_view::npos; at = text.find(meaning, at + 1)) {
            const std::string_view before = trim(text.substr(0, at));
            if (!before.ends_with(':') || !trim(before.substr(0, before.size() - 1)).ends_with(')')) continue;
            const size_t line = text.rfind('\n', at) == std::string_view::npos ? 0 : text.rfind('\n', at);
            if (std::string n = name_after(line); !n.empty()) return {n, stage};
        }
    for (const auto& [name, stage] : {std::pair<const char*, const char*>{"PSMain", "ps"}, {"VSMain", "vs"}, {"CSMain", "cs"}})
        if (has_word(text, name)) return {name, stage};
    // (Structures given back hold the meanings: a target is a pixel shader's.)
    e.stage = text.find("SV_Target") != std::string_view::npos || text.find("SV_TARGET") != std::string_view::npos ? "ps" : "vs";
    return e;
}

using Words = std::vector<std::string>;

// A tool that makes a file SPIR-V: its program (and its other names), the
// words after it (its own, then where the file goes), and what it writes.
struct Tool {
    const char* program;
    Words (*options)(const GpuAsk& ask, std::string_view text);
    enum : u8 { kText, kBinary, kBitcode } writes = kText;  // the listing, on its standard output; or a file (-o, or named last) for the next program to read
    bool named_last = false;  // (naga: "in out" without -o)
};
struct Language {
    std::vector<std::string_view> files;
    std::vector<Tool> tools;
};

// Vulkan 1.2 where the stage needs more than 1.0 has.
bool newer_stage(std::string_view stage) { return stage.starts_with('r') || stage == "mesh" || stage == "task"; }

Words glslc(std::string_view stage) {
    Words w{"-g", "-fshader-stage=" + std::string(stage)};
    if (newer_stage(stage)) w.push_back(stage.starts_with('r') ? "--target-env=vulkan1.2" : "--target-env=vulkan1.3");
    return w;
}
Words glslang(std::string_view stage) {
    Words w{"-V", "-g", "-S", glslang_stage(stage)};
    if (newer_stage(stage)) w.insert(w.end(), {"--target-env", stage.starts_with('r') ? "vulkan1.2" : "vulkan1.3"});
    return w;
}
std::string_view hlsl_stage(const Entry& e) { return e.stage == "ps" ? "fragment" : e.stage == "vs" ? "vertex" : "compute"; }

const std::vector<Language>& languages() {
    static const std::vector<Language> all = {
        // GLSL.
        {{".comp", ".vert", ".frag", ".geom", ".tesc", ".tese", ".mesh", ".task", ".rgen", ".rint", ".rahit", ".rchit", ".rmiss", ".rcall", ".glsl", ".vsh", ".fsh"},
         {
             {"glslc", [](const GpuAsk& a, std::string_view t) { return glslc(glsl_stage(a.file, t)); }},
             {"glslangValidator", [](const GpuAsk& a, std::string_view t) { return glslang(glsl_stage(a.file, t)); }, Tool::kBinary},
             {"glslang", [](const GpuAsk& a, std::string_view t) { return glslang(glsl_stage(a.file, t)); }, Tool::kBinary},
         }},
        // HLSL.
        {{".hlsl"},
         {
             {"dxc",
              [](const GpuAsk&, std::string_view t) {
                  const Entry e = hlsl_entry(t);
                  Words w{"-spirv", "-fspv-debug=line", "-T", e.stage + (e.stage == "lib" ? "_6_3" : "_6_0")};
                  if (!e.name.empty()) w.insert(w.end(), {"-E", e.name});
                  return w;
              }},
             {"glslc",
              [](const GpuAsk&, std::string_view t) {
                  const Entry e = hlsl_entry(t);
                  Words w = glslc(hlsl_stage(e));
                  w.insert(w.end(), {"-x", "hlsl", "-fentry-point=" + (e.name.empty() ? "main" : e.name)});
                  return w;
              }},
         }},
        // Slang.
        {{".slang"}, {{"slangc", [](const GpuAsk&, std::string_view) { return Words{"-target", "spirv-asm", "-g"}; }}}},
        // WGSL.
        {{".wgsl"},
         {
             {"naga", [](const GpuAsk&, std::string_view) { return Words{"-g"}; }, Tool::kBinary, true},
             {"tint", [](const GpuAsk&, std::string_view) { return Words{"--format=spirv-asm"}; }},
         }},
        // OpenCL C: by way of LLVM's IR, whose translator keeps the lines; Clang's own backend writes none.
        {{".cl"}, {{"clang", [](const GpuAsk& a, std::string_view) {
                        Words w = portable_options(a.argv);
                        std::erase(w, a.file);
                        w.insert(w.begin(), {"--target=spir64", "-g", "-O2"});
                        return w;
                    }, Tool::kBitcode}}},
    };
    return all;
}

const Language* language_of(std::string_view file) {
    for (const Language& l : languages())
        for (const std::string_view end : l.files)
            if (file.ends_with(end)) return &l;
    return nullptr;
}

// The programs that make SPIR-V whatever they are given.
bool spirv_command(const Words& argv) {
    if (argv.empty()) return false;
    const std::string_view n = base_name(argv[0]);
    if (n == "dxc") return std::ranges::find(argv, std::string("-spirv")) != argv.end();
    return n == "glslc" || n == "glslang" || n == "glslangValidator" || n == "naga" || n == "tint" || (n == "slangc" && std::ranges::any_of(argv, [](const std::string& w) { return w.starts_with("spirv"); }));
}

// A build's own command: its options, without its outputs and the file.
Words own_options(const GpuAsk& ask) {
    Words out;
    const Words argv = compile_view_command(ask.argv, AsmKind::kIr);
    for (size_t i = 1; i < argv.size(); ++i) {
        const std::string& w = argv[i];
        if (w == "-Fo" || w == "-Fc" || w == "-Fh" || w == "-target" || w == "--format") {
            ++i;
            continue;
        }
        if (w == "-S" || w == "-mfmt=c" || w.starts_with("-mfmt=") || same_source(w, ask.file) || w.ends_with(".spv")) continue;
        out.push_back(w);
    }
    return out;
}

GpuMake spirv_make(const GpuAsk& ask) {
    GpuMake m;
    // (Errors on the standard output are the compiler's own: glslang writes them there.)
    std::string script = "d=$(mktemp -d) || exit 1\ntrap 'rm -rf \"$d\"' EXIT\n"
                         "dis() { command -v spirv-dis > /dev/null || { echo 'blit-gpu-missing: spirv-dis' >&2; exit 127; }; spirv-dis --no-color \"$1\"; exit; }\n";
    Words argv{"sh", "-c", "", "sh", ask.file};
    if (ask.file.ends_with(".spv")) {
        argv[2] = script + "dis \"$1\"\n";
        m.argv = std::move(argv);
        return m;
    }
    const Language* lang = language_of(ask.file);
    if (!lang) lang = &languages().front();
    const std::string text = without_comments(ask.text);
    const std::string_view own = spirv_command(ask.argv) ? base_name(ask.argv[0]) : std::string_view();
    // Each tool's words in turn, "$@" cut down to its own when it is the one.
    size_t at = 2;
    std::string first;
    for (const Tool& t : lang->tools) {
        if (!own.empty() && own != t.program && std::ranges::any_of(lang->tools, [&](const Tool& o) { return own == o.program; })) continue;
        Words w = t.options(ask, text);
        if (own == t.program) {
            const Words more = own_options(ask);
            w.insert(w.end(), more.begin(), more.end());
        }
        w.insert(w.end(), ask.extra.begin(), ask.extra.end());
        const std::string program = own == t.program ? ask.argv[0] : t.program;
        std::string run = "\"$t\"";
        argv.push_back(program);
        const std::string word = "\"${" + std::to_string(at++) + "}\"";
        for (std::string& o : w) {
            argv.push_back(std::move(o));
            run += " \"${" + std::to_string(at++) + "}\"";
        }
        script += "t=" + word + "\nif command -v \"$t\" > /dev/null; then\n";
        const std::string name = t.program;
        if (t.writes == Tool::kBitcode) {
            script += "  v=; for n in '' -25 -24 -23 -22 -21 -20 -19 -18; do command -v llvm-spirv$n > /dev/null && { v=llvm-spirv$n; break; }; done\n"
                      "  if [ -n \"$v\" ]; then\n"
                      "    " + run + " -c -emit-llvm -o \"$d/k.bc\" \"$1\" || exit $?\n"
                      "    \"$v\" \"$d/k.bc\" -o \"$d/k.spv\" || exit $?\n"
                      "  else\n"
                      "    " + run + " --target=spirv64 -c -o \"$d/k.spv\" \"$1\" || exit $?\n"
                      "  fi\n  dis \"$d/k.spv\"\n";
        } else if (t.writes == Tool::kBinary) {
            script += "  " + run + (t.named_last ? " \"$1\" \"$d/k.spv\"" : " -o \"$d/k.spv\" \"$1\"") + " >&2 || exit $?\n  dis \"$d/k.spv\"\n";
        } else {
            script += "  " + run + (name == "glslc" ? " -S -o -" : "") + " \"$1\"\n  exit\n";
        }
        script += "fi\n";
        if (first.empty()) first = t.program;
    }
    script += "echo 'blit-gpu-missing: " + first + "' >&2\nexit 127\n";
    argv[2] = std::move(script);
    m.argv = std::move(argv);
    return m;
}

// ---------------------------------------------------------------- the text read

// Its instructions one after another, their comments cut off; a text in
// quotes may go on over lines (a source in the debug information).
template <typename F>
void each_instruction(std::string_view s, F f) {
    size_t begin = 0, end = std::string_view::npos;
    bool quoted = false;
    for (size_t i = 0; i <= s.size(); ++i) {
        const char c = i < s.size() ? s[i] : '\n';
        if (quoted && i < s.size()) {
            if (c == '\\') ++i;
            else if (c == '"') quoted = false;
        } else if (c == '"' && end == std::string_view::npos) {
            quoted = true;
        } else if (c == ';' && end == std::string_view::npos) {
            end = i;
        } else if (c == '\n') {
            if (const std::string_view one = trim(s.substr(begin, std::min(end, i) - begin)); !one.empty()) f(one);
            begin = i + 1, end = std::string_view::npos;
        }
    }
}

// An instruction's words, a text in quotes one word without them.
std::vector<std::string_view> words_of(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == ' ' || s[i] == '\t') {
            ++i;
        } else if (s[i] == '"') {
            size_t e = i + 1;
            while (e < s.size() && s[e] != '"') e += s[e] == '\\' ? 2 : 1;
            e = std::min(e, s.size());
            out.push_back(s.substr(i + 1, e - i - 1));
            i = e + 1;
        } else {
            const size_t e = std::min(s.find_first_of(" \t", i), s.size());
            out.push_back(s.substr(i, e - i));
            i = e;
        }
    }
    return out;
}

// A stage in words: "GLCompute" is compute.
std::string stage_said(std::string_view model) {
    if (model == "GLCompute") return "compute";
    if (model == "TessellationControl") return "tessellation control";
    if (model == "TessellationEvaluation") return "tessellation evaluation";
    for (const std::string_view tail : {"KHR", "NV", "EXT"})
        if (model.ends_with(tail)) model.remove_suffix(tail.size());
    std::string s;
    for (const char c : model) {
        if (c >= 'A' && c <= 'Z') s += (s.empty() ? "" : " "), s += static_cast<char>(c - 'A' + 'a');
        else s += c;
    }
    return s;
}

class SpirvReader {
public:
    SpirvReader(std::string_view text, GpuText* out, GpuListing* l) : text_(text), out_(out), l_(l) {}
    void read() {
        each_instruction(text_, [&](std::string_view s) { one(s); });
        for (KernelResources& r : l_->res) {
            const std::string& id = ids_[r.name];
            r.counts["shared"] = shared_.of(id);
            // (The kernel's own and its calls'.)
            std::vector<std::string> all{id};
            for (size_t i = 0; i < all.size(); ++i)
                for (const std::string& n : shared_.names[all[i]])
                    if (std::ranges::find(all, n) == all.end()) all.push_back(n);
            for (const char* what : {"buffers", "images"}) r.counts[what] = 0;
            for (const std::string& n : all)
                if (const auto it = bound_.find(n); it != bound_.end()) ++r.counts[it->second];
        }
    }

private:
    using Args = std::vector<std::string_view>;

    void one(std::string_view s) {
        const Args w = words_of(s);
        std::string_view id;
        size_t op = 0;
        if (w.size() > 2 && w[1] == "=") id = w[0], op = 2;
        if (op >= w.size()) return;
        const std::string_view name = w[op];
        const std::span<const std::string_view> a = std::span(w).subspan(op + 1);
        auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string_view(); };
        if (name == "OpExtInst" && known(id, arg(2), a.size() > 3 ? a.subspan(3) : std::span<const std::string_view>())) return;
        if (name == "OpLine") {
            at_ = {{texts_[std::string(arg(0))], static_cast<u32>(number(arg(1)))}};
            return out_->place(at_);
        }
        if (name == "OpNoLine") return at_.clear(), out_->place({});
        if (!in_.empty()) return body(s, id, name, a);
        if (name == "OpFunction") {
            in_ = id;
            const std::string plain = id.size() > 1 && id[1] >= '0' && id[1] <= '9' ? "function_" + std::string(id.substr(1)) : std::string(id.substr(std::min<size_t>(1, id.size())));
            const auto e = entries_.find(id);
            std::string shown = plain, note;
            if (e != entries_.end()) {
                shown = plain.starts_with("function_") ? e->second.first : plain;
                note = e->second.second;
                KernelResources r;
                r.name = shown, r.shown = &kCounts;
                if (const auto z = sizes_.find(id); z != sizes_.end()) r.counts = {{"x", z->second[0]}, {"y", z->second[1]}, {"z", z->second[2]}};
                l_->res.push_back(std::move(r));
                ids_[shown] = id;
                if (shown != e->second.first) note += ", as \"" + e->second.first + "\"";
            }
            const std::vector<GpuText::Place> was = at_;
            out_->function(shown, note);
            at_ = was, out_->place(at_);  // (the line said before it is its)
            return;
        }
        module(s, id, name, a);
    }

    // What is before the functions: names for what they use, and what is said of the variables.
    void module(std::string_view s, std::string_view id, std::string_view name, std::span<const std::string_view> a) {
        auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string_view(); };
        auto bytes = [&](std::string_view type) {
            const auto it = bytes_.find(type);
            return it == bytes_.end() ? i64{0} : it->second;
        };
        const std::string key(id);
        if (name == "OpString") {
            texts_[key] = arg(0);
        } else if (name == "OpEntryPoint") {
            entries_.emplace(arg(1), std::pair{std::string(arg(2)), stage_said(arg(0))});
        } else if (name.starts_with("OpExecutionMode")) {
            if (arg(1) == "LocalSize") sizes_[std::string(arg(0))] = {number(arg(2)), number(arg(3)), number(arg(4))};
            else if (arg(1) == "LocalSizeId") later_[std::string(arg(0))] = {std::string(arg(2)), std::string(arg(3)), std::string(arg(4))};
        } else if (name == "OpDecorate") {
            if (arg(1) == "Binding" || arg(1) == "DescriptorSet") {
                std::string& n = notes_[std::string(arg(0))];
                if (arg(1) == "Binding") n = "binding " + std::string(arg(2)) + (n.empty() ? "" : ", " + n);
                else n += (n.empty() ? "set " : ", set ") + std::string(arg(2));
            }
        } else if (name == "OpConstant" || name == "OpSpecConstant") {
            const i64 n = number(arg(1), -1);
            numbers_[key] = n;
            for (auto& [f, xyz] : later_)
                for (size_t i = 0; i < 3; ++i)
                    if (xyz[i] == id) sizes_[f][i] = n;
        } else if (name == "OpTypeInt" || name == "OpTypeFloat") {
            bytes_[key] = number(arg(0)) / 8;
        } else if (name == "OpTypeBool") {
            bytes_[key] = 4;
        } else if (name == "OpTypeVector" || name == "OpTypeMatrix") {
            bytes_[key] = bytes(arg(0)) * number(arg(1));
        } else if (name == "OpTypeArray") {
            const auto n = numbers_.find(arg(1));
            bytes_[key] = bytes(arg(0)) * (n == numbers_.end() ? 0 : std::max<i64>(0, n->second));
            if (images_.contains(arg(0))) images_[key] = true;
        } else if (name == "OpTypeStruct") {
            for (const std::string_view f : a) bytes_[key] += bytes(f);
        } else if (name == "OpTypeImage" || name == "OpTypeSampledImage") {
            images_[key] = true;
        } else if (name == "OpTypePointer") {
            bytes_[key] = bytes(arg(1));
            if (images_.contains(arg(1))) images_[key] = true;
        }
        const bool variable = name == "OpVariable" || name == "OpUntypedVariableKHR";
        if (variable && arg(1) == "Workgroup") shared_.bytes[key] = bytes(arg(0));
        if (variable && (arg(1) == "Uniform" || arg(1) == "StorageBuffer")) bound_[key] = "buffers";
        if (variable && arg(1) == "UniformConstant" && images_.contains(arg(0))) bound_[key] = "images";
        // Shown of it: the variables, and what may be set as the pipeline is made.
        if (!variable && !name.starts_with("OpSpecConstant")) return;
        if (!said_) out_->label(".module"), said_ = true;
        out_->place({});
        const auto n = notes_.find(id);
        out_->insn(s, n == notes_.end() ? std::string() : n->second);
    }

    void body(std::string_view s, std::string_view id, std::string_view name, std::span<const std::string_view> a) {
        if (name == "OpFunctionEnd") {
            in_.clear(), at_.clear();
            return;
        }
        if (name == "OpLabel") {
            // (A line holds to the end of its block.)
            out_->label(id);
            at_.clear(), out_->place({});
            return;
        }
        std::vector<std::string>& names = shared_.names[in_];
        for (size_t i = 0; i < a.size(); ++i)
            if ((name == "OpFunctionCall" && i == 1) || shared_.bytes.contains(a[i]) || bound_.contains(a[i])) names.emplace_back(a[i]);
        out_->insn(s);
    }

    // The debug information of NonSemantic.Shader.DebugInfo, its instructions told by their names. True: not shown.
    bool known(std::string_view id, std::string_view what, std::span<const std::string_view> a) {
        if (!what.starts_with("Debug")) return false;
        auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string_view(); };
        auto value = [&](std::string_view v) {
            const auto it = numbers_.find(v);
            return static_cast<u32>(std::max<i64>(0, it != numbers_.end() ? it->second : v.starts_with('%') ? 0 : number(v)));
        };
        const std::string key(id);
        auto file_of = [&](std::string_view scope) {
            const auto it = files_.find(scope);
            return it == files_.end() ? std::string() : it->second;
        };
        if (what == "DebugSource") {
            files_[key] = texts_[std::string(arg(0))];
        } else if (what == "DebugFunction" || what == "DebugTypeComposite") {
            files_[key] = file_of(arg(2));
        } else if (what == "DebugLexicalBlock") {
            files_[key] = file_of(arg(0));
        } else if (what == "DebugInlinedAt") {
            std::vector<GpuText::Place>& chain = calls_[key];
            chain = {{file_of(arg(1)), value(arg(0))}};
            if (const auto out = calls_.find(arg(2)); out != calls_.end()) chain.insert(chain.end(), out->second.begin(), out->second.end());
        } else if (what == "DebugScope") {
            const auto it = calls_.find(arg(1));
            inlined_ = it == calls_.end() ? std::vector<GpuText::Place>() : it->second;
        } else if (what == "DebugNoScope") {
            inlined_.clear();
        } else if (what == "DebugLine") {
            at_ = {{file_of(arg(0)), value(arg(1))}};
            at_.insert(at_.end(), inlined_.begin(), inlined_.end());
            out_->place(at_);
        } else if (what == "DebugNoLine") {
            at_.clear(), out_->place({});
        }
        return true;
    }

    template <typename T>
    using By = std::map<std::string, T, std::less<>>;

    std::string_view text_;
    GpuText* out_;
    GpuListing* l_;
    By<std::string> texts_, notes_, files_, ids_;
    By<std::pair<std::string, std::string>> entries_;  // (its name and its stage)
    By<std::array<i64, 3>> sizes_;
    By<std::array<std::string, 3>> later_;             // (sizes given as constants, which come after)
    By<i64> numbers_, bytes_;
    By<bool> images_;
    By<const char*> bound_;
    By<std::vector<GpuText::Place>> calls_;
    std::vector<GpuText::Place> at_, inlined_;
    GpuShared shared_;
    std::string in_;     // the function it is in
    bool said_ = false;  // ".module:" is
};

GpuListing spirv_read(const GpuOutput& o) {
    GpuListing l;
    GpuText text(o.source);
    SpirvReader(o.out, &text, &l).read();
    l.code = text.done();
    return l;
}

// ---------------------------------------------------------------- instructions

// By the SPIR-V specification's words for them.
constexpr InsnFamily kFamilies[] = {
    {"OpVariable", "A variable: Workgroup is shared by a work-group, Function the invocation's own, StorageBuffer and Uniform buffers."},
    {"OpLoad", "Loads through a pointer; what memory that is, the pointer's type says (%_ptr_Workgroup_float)."},
    {"OpStore", "Stores through a pointer; what memory that is, the pointer's type says (%_ptr_Workgroup_float)."},
    {"OpAccessChain", "Works out a pointer to a part: a field, or an array's element. Loads nothing."},
    {"OpInBoundsAccessChain", "Works out a pointer to a part that is known to be inside. Loads nothing."},
    {"OpPtrAccessChain", "Works out a pointer some elements on, then to a part of that. Loads nothing."},
    {"OpInBoundsPtrAccessChain", "Works out a pointer some elements on, known to be inside. Loads nothing."},
    {"OpArrayLength", "Asks how many elements a buffer's last array has."},
    {"OpCopyMemory", "Copies from one pointer to another."},
    {"OpCopyObject", "The same value by another name."},
    {"OpFunctionParameter", "One of the function's arguments."},
    {"OpFunctionCall", "Calls a function of the module; the driver decides whether to inline it."},
    {"OpExtInst", "A function of an extended set, by its name: GLSL.std.450's or OpenCL.std's maths."},
    {"OpFAdd", "Adds floats."},
    {"OpFSub", "Subtracts floats."},
    {"OpFMul", "Multiplies floats."},
    {"OpFDiv", "Divides floats."},
    {"OpFRem", "The remainder of a float division, with the first's sign."},
    {"OpFMod", "The remainder of a float division, with the second's sign."},
    {"OpFNegate", "Changes a float's sign."},
    {"OpIAdd", "Adds integers."},
    {"OpISub", "Subtracts integers."},
    {"OpIMul", "Multiplies integers."},
    {"OpSDiv", "Divides signed integers."},
    {"OpUDiv", "Divides unsigned integers."},
    {"OpSRem", "The remainder of a signed division, with the first's sign."},
    {"OpSMod", "The remainder of a signed division, with the second's sign."},
    {"OpUMod", "The remainder of an unsigned division."},
    {"OpSNegate", "Changes an integer's sign."},
    {"OpVectorTimesScalar", "Multiplies each of a vector's values by one."},
    {"OpMatrixTimes", "Multiplies a matrix by a value, a vector or a matrix."},
    {"OpVectorTimesMatrix", "Multiplies a vector by a matrix."},
    {"OpTranspose", "A matrix with its rows as columns."},
    {"OpOuterProduct", "The matrix of two vectors' products."},
    {"OpDot", "Dot product of two vectors."},
    {"OpS", "On signed integers, by its name."},
    {"OpU", "On unsigned integers, by its name."},
    {"OpF", "On floats, by its name."},
    {"OpFOrd", "Compares floats; false if either is a NaN."},
    {"OpFUnord", "Compares floats; true if either is a NaN."},
    {"OpIEqual", "Whether two integers are the same."},
    {"OpINotEqual", "Whether two integers differ."},
    {"OpSLess", "Compares signed integers."},
    {"OpSGreater", "Compares signed integers."},
    {"OpULess", "Compares unsigned integers."},
    {"OpUGreater", "Compares unsigned integers."},
    {"OpLogical", "Logic of two conditions."},
    {"OpAny", "Whether any of a vector's conditions holds."},
    {"OpAll", "Whether all of a vector's conditions hold."},
    {"OpIsNan", "Whether a float is a NaN."},
    {"OpIsInf", "Whether a float is infinite."},
    {"OpSelect", "Picks one of two values by a condition."},
    {"OpBitwise", "Bitwise and, or, exclusive or."},
    {"OpNot", "Every bit the other way."},
    {"OpShiftLeftLogical", "Shifts left."},
    {"OpShiftRightLogical", "Shifts right, zeros coming in."},
    {"OpShiftRightArithmetic", "Shifts right, the sign kept."},
    {"OpBitField", "Takes a range of bits out, or puts one in."},
    {"OpBitReverse", "Reverses the bits."},
    {"OpBitCount", "Counts the bits that are set."},
    {"OpConvert", "Converts between types."},
    {"OpUConvert", "An unsigned integer of another size."},
    {"OpSConvert", "A signed integer of another size."},
    {"OpFConvert", "A float of another size."},
    {"OpBitcast", "The same bits as another type."},
    {"OpCompositeConstruct", "Makes a vector, an array or a struct of its parts."},
    {"OpCompositeExtract", "Takes one part out of a vector, an array or a struct."},
    {"OpCompositeInsert", "Puts one part into a vector, an array or a struct."},
    {"OpVectorShuffle", "Makes a vector of the values of two, in the order given."},
    {"OpVectorExtractDynamic", "Takes the value at an index out of a vector."},
    {"OpVectorInsertDynamic", "Puts a value at an index of a vector."},
    {"OpImageSample", "Reads a texture, filtered by its sampler."},
    {"OpImageFetch", "Reads a texture's own value, unfiltered."},
    {"OpImageGather", "Reads four neighbouring values of a texture."},
    {"OpImageDrefGather", "Compares four neighbouring values of a depth texture."},
    {"OpImageRead", "Reads a storage image."},
    {"OpImageWrite", "Writes a storage image."},
    {"OpImageQuery", "Asks an image's size, levels or format."},
    {"OpImage", "The image of a sampled image."},
    {"OpSampledImage", "Joins an image and a sampler."},
    {"OpImageTexelPointer", "A pointer to an image's value, for an atomic instruction."},
    {"OpAtomic", "Changes a value in memory in one step and gives the old one."},
    {"OpControlBarrier", "Waits for all of the work-group's invocations, and for their loads and stores as it says."},
    {"OpMemoryBarrier", "Orders loads and stores for others."},
    {"OpGroupNonUniform", "Works on the values of the subgroup's invocations."},
    {"OpGroup", "Works on the values of the work-group's invocations."},
    {"OpSubgroup", "Works on the values of the subgroup's invocations."},
    {"OpPhi", "Takes the value for the way it came by."},
    {"OpLoopMerge", "Marks a loop: where it ends, and where it goes round."},
    {"OpSelectionMerge", "Marks where an if's or a switch's ways meet again."},
    {"OpBranch", "Jumps."},
    {"OpBranchConditional", "Jumps to one of two places by a condition."},
    {"OpSwitch", "Jumps to one of several places by a value."},
    {"OpReturn", "Returns; from an entry point, ends the invocation."},
    {"OpReturnValue", "Returns a value."},
    {"OpKill", "Ends the fragment without a result (discard)."},
    {"OpTerminateInvocation", "Ends the fragment without a result (discard)."},
    {"OpDemoteToHelperInvocation", "Goes on without a result (discard), for its neighbours' derivatives."},
    {"OpUnreachable", "Never comes here."},
    {"OpDPdx", "How much a value changes to the next pixel across."},
    {"OpDPdy", "How much a value changes to the next pixel down."},
    {"OpFwidth", "How much a value changes to the next pixels, across and down."},
    {"OpTraceRay", "Sends a ray through the scene."},
    {"OpRayQuery", "Asks what a ray hits, step by step."},
    {"OpSpecConstant", "A constant that can be set as the pipeline is made."},
    {"OpUndef", "Any value: none was given."},
    {"OpLifetime", "Says from where to where a variable is used."},
};

InsnKind spirv_kind(std::string_view insn) {
    const std::string_view n = insn_name(insn);
    if (n.empty()) return InsnKind::kOther;
    // Which memory, by the type of a pointer or a variable's own class (a load names only its result's).
    auto has = [&](std::string_view what) { return insn.find(what) != std::string_view::npos; };
    auto starts = [&](std::initializer_list<std::string_view> all) { return std::ranges::any_of(all, [&](std::string_view p) { return n.starts_with(p); }); };
    if (starts({"OpAccessChain", "OpInBounds", "OpPtrAccessChain", "OpVariable"})) {
        if (has("_ptr_Workgroup") || has(" Workgroup")) return InsnKind::kLds;
        if (has("_ptr_PushConstant") || has("_ptr_Input") || has("_ptr_UniformConstant")) return InsnKind::kSmem;
        if (has("_ptr_Uniform") || has("_ptr_StorageBuffer") || has("_ptr_CrossWorkgroup") || has("_ptr_PhysicalStorageBuffer")) return InsnKind::kVmem;
        return InsnKind::kOther;
    }
    if (starts({"OpLoad", "OpStore", "OpCopyMemory", "OpAtomic", "OpImage"})) return InsnKind::kVmem;
    if (starts({"OpControlBarrier", "OpMemoryBarrier"})) return InsnKind::kWait;
    if (starts({"OpBranch", "OpSwitch", "OpReturn", "OpKill", "OpFunctionCall", "OpTerminate", "OpDemote", "OpUnreachable", "OpLoopMerge", "OpSelectionMerge"})) return InsnKind::kBranch;
    if (starts({"OpFunctionParameter", "OpSpecConstant", "OpUndef", "OpLifetime"})) return InsnKind::kOther;
    return InsnKind::kValu;
}

}  // namespace

BLIT_GPU(spirv, 400, {
    .name = "SPIR-V",
    .forms = {"SPIR-V"},
    .files = [] {
        std::vector<std::string_view> all{".spv"};
        for (const Language& l : languages()) all.insert(all.end(), l.files.begin(), l.files.end());
        return all;
    }(),
    .command = spirv_command,
    .path = "${VULKAN_SDK:+:$VULKAN_SDK/bin}:/opt/homebrew/bin:/usr/local/bin",
    .path_said = "nor in $VULKAN_SDK/bin",
    .maker = "glslc",
    .make = spirv_make,
    .read = spirv_read,
    .program_is = R"sh(case "$(od -An -tx1 -N4 "$p" 2> /dev/null | tr -d ' \n')" in 03022307|07230203) true ;; *) false ;; esac)sh",
    .program = [](size_t) { return std::string("command -v spirv-dis > /dev/null || { echo 'blit-gpu-missing: spirv-dis' >&2; exit 127; }\nspirv-dis --no-color \"$p\"\n"); },
    .program_read = spirv_read,
    .insn = insn_name,
    .doc = [](std::string_view m) { return std::string(insn_family(m, kFamilies, std::size(kFamilies))); },
    .kind = spirv_kind,
    .kinds = "each invocation's work, inputs, buffers and images, shared memory, jumps and waits each its own colour",
    .registers = {{"%"}, false, {}},
})

}  // namespace blit
