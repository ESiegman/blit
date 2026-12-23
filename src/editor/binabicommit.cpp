// An earlier commit built, to compare a library with (binabi.hpp): what
// builds it is read from the build folder the library is in (CMake's cache,
// Meson's), else it is the project's own build command; it runs in a clone
// kept for the purpose. Pure but for the build folder's files, which it reads.
#include <string>

#include "binabi.hpp"
#include "fsio.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool under(std::string_view path, std::string_view dir) { return path == dir || (path.size() > dir.size() && path.starts_with(dir) && path[dir.size()] == '/'); }

// Every mention of a folder in a text, as another's: "/p/build", not the
// one in "/p/build2".
std::string moved(std::string_view text, const std::string& from, const std::string& to) {
    std::string out;
    out.reserve(text.size());
    size_t at = 0;
    for (size_t i = text.find(from); i != std::string_view::npos; i = text.find(from, i + from.size())) {
        const size_t end = i + from.size();
        const char next = end < text.size() ? text[end] : '\0', before = i ? text[i - 1] : '\0';
        const auto of_name = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; };
        const bool flag = i > 1 && text[i - 2] == '-' && (before == 'I' || before == 'L');  // ("-I/p/include")
        if (of_name(next) || (of_name(before) && !flag) || before == '/') continue;
        out.append(text, at, i - at), out += to;
        at = end;
    }
    return out.append(text, at);
}

// A folder's name for `dir` as a command says it from `from`: "." or "a/b".
std::string from_folder(const std::string& dir, const std::string& from) { return dir == from ? "." : under(dir, from) ? dir.substr(from.size() + 1) : dir; }

std::string cached(std::string_view cache, std::string_view name) {
    for (const std::string_view l : str_split(cache, '\n'))
        if (l.starts_with(name) && l.substr(name.size()).starts_with(':'))
            if (const size_t eq = l.find('='); eq != std::string_view::npos) return std::string(str_trim_right(l.substr(eq + 1)));
    return {};
}

}  // namespace

AbiCommitBuild abi_commit_build(const std::string& top, const std::string& root, const std::string& file, const std::string& task, const std::string& task_dir, const std::string& cache_dir) {
    AbiCommitBuild b;
    b.top = top;
    // (One clone a repository: named for a person, told apart by its whole path.)
    u64 h = 14695981039346656037ull;
    for (const char c : top) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    b.copy = cache_dir + "/abi/" + std::string(path_base(top)) + "-" + hex_u64(h, 16);
    // The build folder the file is in, up to the repository (or anywhere,
    // for one built outside it).
    std::string build, cache;
    bool meson = false;
    for (std::string d = parent_of(file); d.size() > 1 && build.empty(); d = parent_of(d)) {
        if (fs_kind(d + "/CMakeCache.txt") == 1 && fs_read(d + "/CMakeCache.txt", &cache, 16u << 20)) build = d;
        else if (fs_kind(d + "/meson-private") == 2) build = d, meson = true;
        if (d == top) break;
    }
    const std::string outside = b.copy + "-build";  // (what a build folder outside the repository is there)
    const auto there = [&](const std::string& text) {
        std::string t = moved(text, top, b.copy);
        return build.empty() || under(build, top) ? t : moved(t, build, outside);
    };
    b.file = there(file), b.run_in = b.copy;
    if (!build.empty()) {
        const std::string in = sh_word(from_folder(there(build), b.copy));
        if (meson) {
            // The options it was set up with (meson-private/cmd_line.txt: "buildtype = debug" under [options]).
            std::string said, options;
            fs_read(build + "/meson-private/cmd_line.txt", &said, 1u << 20);
            bool on = false;
            for (std::string_view l : str_split(said, '\n')) {
                l = str_trim(l);
                if (l.starts_with('[')) on = l == "[options]";
                else if (const size_t eq = l.find(" = "); on && eq != std::string_view::npos) options += " " + sh_word("-D" + std::string(l.substr(0, eq)) + "=" + there(std::string(l.substr(eq + 3))), "=");
            }
            b.command = "{ [ -d " + in + "/meson-private ] || meson setup " + in + options + "; } && meson compile -C " + in;
        } else {
            std::string source = cached(cache, "CMAKE_HOME_DIRECTORY");
            if (source.empty()) source = root;
            b.cache = there(build) + "/CMakeCache.txt", b.cache_text = there(cache);
            b.command = "cmake -S " + sh_word(from_folder(there(source), b.copy)) + " -B " + in + " && cmake --build " + in + " --parallel";
        }
        return b;
    }
    b.command = there(task);
    if (!task.empty()) b.run_in = there(task_dir.empty() ? root : task_dir);
    return b;
}

std::string abi_commit_script(const AbiCommitBuild& b, const std::string& hash, const std::string& command, const std::string& cache_from) {
    const std::string copy = sh_word(b.copy), top = sh_word(b.top), at = sh_word(hash);
    // (No hook of the project's runs, and no template's.)
    const std::string git = "git -c core.hooksPath=/dev/null -c advice.detachedHead=false";
    std::string s = "set -e\n"
                    "[ -d " + copy + "/.git ] || { mkdir -p " + sh_word(parent_of(b.copy)) + " && " + git + " clone -q --shared --no-checkout " + top + " " + copy + "; }\n"
                    "cd " + copy + "\n"
                    "git cat-file -e " + at + "^{commit} 2>/dev/null || git fetch -q " + top + " " + at + "\n" +
                    git + " checkout -q -f --detach " + at + "\n"
                    // Submodules from the project's own, where it has them.
                    "if [ -f .gitmodules ]; then\n"
                    "  git submodule init -q\n"
                    "  git config -f .gitmodules --get-regexp '^submodule\\..*\\.path$' | while read -r key path; do\n"
                    "    name=${key#submodule.}; name=${name%.path}\n"
                    "    [ ! -e " + top + "/\"$path\"/.git ] || git config \"submodule.$name.url\" " + top + "/\"$path\"\n"
                    "  done\n"
                    "  git -c protocol.file.allow=always submodule update -q -f --recursive\n"
                    "fi\n";
    if (!b.cache.empty()) {
        // The build's own CMake cache, for the clone's paths: again when it has changed.
        const std::string cache = sh_word(b.cache), kept = sh_word(b.copy + ".cache"), from = sh_word(cache_from);
        s += "cmp -s " + from + " " + kept + " && [ -f " + cache + " ] || { mkdir -p " + sh_word(parent_of(b.cache)) + "; rm -rf " + sh_word(parent_of(b.cache) + "/CMakeFiles") + "; cp " + from + " " + cache + "; cp " + from + " " + kept + "; }\n";
    }
    // (A file of the last commit's that this one does not make is not taken for its.)
    s += "rm -f " + sh_word(b.file) + "\n"
         "cd " + sh_word(b.run_in) + "\n" + command + "\n";
    return s;
}

}  // namespace blit
