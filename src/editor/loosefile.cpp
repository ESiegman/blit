// One source file built and run alone (loosefile.hpp).
#include "loosefile.hpp"

#include <algorithm>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A compiled language: its compiler, as the environment may name another
// (left for sh), what it is given where the folder has no flags of its own,
// and the libraries after the file. (C++20 by name: Apple's clang++ takes
// C++98 where nothing says.)
struct Compiled {
    const char *shell, *name, *standard, *after;
};
constexpr Compiled kC{"${CC:-cc}", "cc", "", " -lm"};
constexpr Compiled kCpp{"${CXX:-c++}", "c++", "-std=gnu++20", ""};

// A kind of file: its extension, and its compiler (none: a Python script).
struct Kind {
    std::string_view extension;
    const Compiled* compiled;
};
constexpr Kind kKinds[] = {{"c", &kC}, {"cpp", &kCpp}, {"cc", &kCpp}, {"cxx", &kCpp}, {"c++", &kCpp}, {"C", &kCpp}, {"py", nullptr}};

const Kind* kind_of(std::string_view path) {
    const std::string_view name = path.substr(path.rfind('/') + 1);
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return nullptr;
    const auto at = std::ranges::find(kKinds, name.substr(dot + 1), &Kind::extension);
    return at == std::end(kKinds) ? nullptr : at;
}

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(str_trim(text.substr(0, nl), " \t\r"));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// Its flags: the folder's (one to a line, as clangd reads the file), else blit's.
std::vector<std::string> flags_of(const Compiled& c, std::string_view text) {
    std::vector<std::string> out;
    each_line(text, [&](std::string_view line) {
        if (!line.empty()) out.emplace_back(line);
    });
    if (!out.empty()) return out;
    if (*c.standard) out.emplace_back(c.standard);
    out.emplace_back("-Wall");
    return out;
}

}  // namespace

bool loose_file(std::string_view path) { return kind_of(path) != nullptr; }

bool script_names_needs(std::string_view head) {
    bool block = false;
    each_line(head, [&](std::string_view line) { block = block || line == "# /// script"; });
    return block;
}

std::string loose_run(const std::string& path, const LooseAround& around) {
    const Kind* const k = kind_of(path);
    if (!k) return {};
    if (!k->compiled) {
        if (script_names_needs(around.head)) return "uv run --script " + sh_word(path);
        return (around.python.empty() ? std::string("python3") : sh_word(around.python)) + " " + sh_word(path);
    }
    const Compiled& c = *k->compiled;
    // (Named for the file, in a folder for its extension: a.c's is not a.cpp's.)
    const std::string name = path.substr(path.rfind('/') + 1);
    const size_t dot = name.rfind('.');
    const std::string dir = around.made_in + "/" + name.substr(dot + 1), program = sh_word(dir + "/" + name.substr(0, dot));
    std::string line = "mkdir -p " + sh_word(dir) + " && " + c.shell;
    for (const std::string& f : flags_of(c, around.flags)) line += " " + sh_word(f, "=+,@%");
    return line + " -g -o " + program + " " + sh_word(path) + c.after + " && " + program;
}

std::vector<std::string> loose_compile(const std::string& path, std::string_view flags) {
    const Kind* const k = kind_of(path);
    if (!k || !k->compiled) return {};
    std::vector<std::string> out{k->compiled->name};
    for (std::string& f : flags_of(*k->compiled, flags)) out.push_back(std::move(f));
    out.insert(out.end(), {"-c", path});
    return out;
}

}  // namespace blit
