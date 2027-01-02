// The toolchains this machine has (toolchains.hpp): PATH's programs and
// their versions, the versions that disagree, and what a search path's
// folders hide of each other.
#include "toolchains.hpp"

#include <dirent.h>
#include <glob.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "paths.hpp"
#include "process.hpp"

namespace blit {

namespace {

bool is_dir(const std::string& p) {
    struct stat st{};
    return !p.empty() && ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string first_line(std::string_view s) {
    while (!s.empty() && (s.front() == '\n' || s.front() == '\r' || s.front() == ' ')) s.remove_prefix(1);
    std::string l(s.substr(0, s.find('\n')));
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
    return l;
}

std::vector<std::string> names_in(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (e->d_name[0] != '.') out.emplace_back(e->d_name);
        ::closedir(d);
    }
    return out;
}

// The leading numbers of a version, `n` of them ("17.0.0", 1 -> "17").
std::string leading(const std::string& v, int n) {
    size_t at = 0;
    for (int i = 0; i < n; ++i) {
        at = v.find('.', i == 0 ? 0 : at + 1);
        if (at == std::string::npos) return v;
    }
    return v.substr(0, at);
}

// Which compiler a program's first line says it is.
std::string family(const std::string& said) {
    if (said.find("Apple clang") != std::string::npos) return "Apple clang";
    if (said.find("clang") != std::string::npos) return "clang";
    return "GCC";
}

const ToolSeen* find_tool(const std::vector<ToolSeen>& tools, std::string_view name) {
    for (const ToolSeen& t : tools)
        if (t.name == name) return &t;
    return nullptr;
}

std::string named(const ToolSeen& t) { return t.name + " " + (t.version.empty() ? std::string("(no version said)") : t.version); }

bool lib_name(const std::string& n) {
    return n.starts_with("lib") && (n.find(".so") != std::string::npos || n.ends_with(".dylib"));
}

}  // namespace

std::string tool_run(const std::string& path, const std::string& arg) {
    ProcessSpec spec;
    spec.argv = {path, arg};
    spec.err = Stdio::kPipe;
    std::string out, err;
    if (process_run(spec, &out, 5000, {}, {}, &err) == kProcessFailed) return {};
    return out.empty() || first_line(out).empty() ? err : out;
}

const std::vector<ToolAsked>& toolchain_tools() {
    static const std::vector<ToolAsked> all = {
        {"cc", "--version"},        {"c++", "--version"},          {"gcc", "--version"},          {"g++", "--version"},
        {"clang", "--version"},     {"clang++", "--version"},      {"clangd", "--version"},       {"clang-tidy", "--version"},
        {"clang-format", "--version"}, {"cmake", "--version"},     {"ninja", "--version"},        {"make", "--version"},
        {"meson", "--version"},     {"gdb", "--version"},          {"lldb", "--version"},         {"python3", "--version"},
        {"pip3", "--version"},      {"node", "--version"},         {"rustc", "--version"},        {"cargo", "--version"},
        {"rust-analyzer", "--version"}, {"go", "version"},         {"java", "-version"},          {"lua", "-v"},
        {"luajit", "-v"},           {"arm-none-eabi-gcc", "--version"}, {"arm-none-eabi-g++", "--version"},
        {"arm-none-eabi-gdb", "--version"}, {"openocd", "--version"}, {"probe-rs", "--version"},  {"verilator", "--version"},
        {"iverilog", "-V"},         {"yosys", "-V"},               {"git", "--version"},
    };
    return all;
}

std::string version_in(std::string_view said) {
    if (const size_t py = said.find("(python "); py != std::string_view::npos && said.starts_with("pip ")) said = said.substr(0, py);  // (pip's own, not its Python's)
    // (A bracket names who built it, or their release: "(Arm GNU Toolchain
    // 12.3.Rel1 (Build arm-12.35)) 12.3.1". Its version only where there is
    // no other.)
    std::string aside;
    int deep = 0;
    for (size_t i = 0; i < said.size(); ++i) {
        const auto digit = [&](size_t k) { return k < said.size() && said[k] >= '0' && said[k] <= '9'; };
        if (said[i] == '(') ++deep;
        else if (said[i] == ')') deep = std::max(0, deep - 1);
        if (!digit(i) || (i > 0 && (digit(i - 1) || said[i - 1] == '.'))) continue;
        size_t e = i;
        while (digit(e)) ++e;
        if (e >= said.size() || said[e] != '.' || !digit(e + 1)) continue;
        while (e < said.size() && said[e] == '.' && digit(e + 1)) {
            ++e;
            while (digit(e)) ++e;
        }
        std::string v(said.substr(i, e - i));
        if (!deep && !said.substr(e).starts_with(".Rel")) return v;
        if (aside.empty()) aside = std::move(v);
        i = e - 1;
    }
    return aside;
}

std::vector<ToolSeen> tools_seen(const std::vector<ToolAsked>& asked, const std::string& path, const ToolRun& run) {
    std::vector<ToolSeen> out;
    for (const ToolAsked& a : asked) {
        ToolSeen t;
        t.name = a.name;
        t.paths = find_on_path(a.name, path);
        if (t.paths.empty()) continue;
        // Its first line that has a version (clang-tidy's is its second,
        // under "LLVM (http://llvm.org/):"), else its first.
        const std::string said = run(t.paths[0], a.arg);
        t.said = first_line(said);
        size_t at = 0;
        for (int i = 0; i < 5 && at < said.size(); ++i) {
            const size_t nl = std::min(said.find('\n', at), said.size());
            if (const std::string line = first_line(std::string_view(said).substr(at, nl - at)); !version_in(line).empty()) {
                t.said = line;
                break;
            }
            at = nl + 1;
        }
        t.version = version_in(t.said);
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<ToolMismatch> tool_mismatches(const std::vector<ToolSeen>& tools, const std::vector<BuildCompilers>& builds) {
    std::vector<ToolMismatch> out;
    // A pair that comes from one install, so says one version.
    const auto same = [&](const char* a, const char* b, int parts, const char* why) {
        const ToolSeen* x = find_tool(tools, a);
        const ToolSeen* y = find_tool(tools, b);
        if (!x || !y || x->version.empty() || y->version.empty()) return;
        if (leading(x->version, parts) != leading(y->version, parts)) out.push_back({named(*x) + " (" + x->paths[0] + "), " + named(*y) + " (" + y->paths[0] + ")", why});
    };
    // gcc that is not GCC (macOS's /usr/bin/gcc is Apple's clang).
    if (const ToolSeen* g = find_tool(tools, "gcc"); g && family(g->said) != "GCC")
        out.push_back({"gcc (" + g->paths[0] + ") is " + family(g->said) + " " + g->version + ", not GCC",
                       "flags and attributes only GCC knows fail or are ignored; Homebrew's GCC is gcc-N (brew install gcc)"});
    if (const ToolSeen *cc = find_tool(tools, "cc"), *cxx = find_tool(tools, "c++"); cc && cxx && (family(cc->said) != family(cxx->said) || cc->version != cxx->version))
        out.push_back({"cc is " + family(cc->said) + " " + cc->version + ", c++ is " + family(cxx->said) + " " + cxx->version,
                       "a project built with the defaults compiles its C and its C++ with different compilers"});
    same("gcc", "g++", 3, "C and C++ compiled by two GCCs: their runtimes and headers differ");
    same("clang", "clang++", 3, "C and C++ compiled by two clangs");
    same("arm-none-eabi-gcc", "arm-none-eabi-g++", 3, "the firmware's C and C++ compiled by two toolchains: their newlib and libstdc++ differ");
    same("rustc", "cargo", 2, "cargo runs another rustc than this one (rustup's toolchain is not the one first on PATH)");
    // clangd and clang's tools read the code with their own LLVM's headers and rules.
    if (const ToolSeen* clang = find_tool(tools, "clang"); clang && !clang->version.empty())
        for (const char* tool : {"clangd", "clang-tidy", "clang-format"}) {
            const ToolSeen* t = find_tool(tools, tool);
            if (!t || t->version.empty()) continue;
            const bool apple = family(clang->said) == "Apple clang" && t->said.find("Apple") == std::string::npos;
            if (!apple && leading(clang->version, 1) == leading(t->version, 1)) continue;
            out.push_back({(apple ? "clang is Apple's " + clang->version + " (its versions are not LLVM's), " : named(*clang) + ", ") + named(*t) + " (" + t->paths[0] + ")",
                           std::string(tool) == "clangd" ? "clangd reads the code with another LLVM's headers and warnings than the compiler builds it with: it can show errors the build has not, or miss ones it has"
                                                         : "it may not know the options and checks the compiler's version has, and formats or warns differently from a teammate's"});
        }
    // pip installs into the Python it says, which may not be python3.
    if (const ToolSeen *py = find_tool(tools, "python3"), *pip = find_tool(tools, "pip3"); py && pip && !py->version.empty())
        if (const size_t at = pip->said.find("(python "); at != std::string::npos) {
            const std::string for_py = version_in(pip->said.substr(at));
            if (!for_py.empty() && leading(py->version, 2) != leading(for_py, 2))
                out.push_back({"python3 " + py->version + " (" + py->paths[0] + "), pip3 installs for Python " + for_py + " (" + pip->paths[0] + ")",
                               "what pip3 installs is not seen by python3: use python3 -m pip"});
        }
    for (const BuildCompilers& b : builds) {
        for (const auto& [lang, path] : {std::pair<const char*, const std::string&>{"C", b.c}, {"C++", b.cxx}})
            if (!path.empty() && path[0] == '/' && !is_program(path))
                out.push_back({b.dir + ": its " + lang + " compiler " + path + " is not there any more", "the build fails until it is configured again (delete its CMakeCache.txt)"});
        if (b.c_said.empty() || b.cxx_said.empty()) continue;
        const std::string fc = family(b.c_said), fx = family(b.cxx_said), vc = version_in(b.c_said), vx = version_in(b.cxx_said);
        if (fc != fx || vc != vx)
            out.push_back({b.dir + ": C is " + fc + " " + vc + " (" + b.c + "), C++ is " + fx + " " + vx + " (" + b.cxx + ")",
                           "its C and C++ objects come from different compilers: they link through the C ABI only, and each brings its own runtime"});
    }
    return out;
}

SearchPathSeen path_seen(const std::string& value) {
    SearchPathSeen s;
    s.var = "PATH";
    s.dirs = search_path_dirs(value);
    std::set<std::string> given, where;
    std::map<std::string, std::vector<std::string>> copies;  // name -> folders it is in
    std::map<std::string, std::set<std::string>> files;      // name -> the files they really are
    for (const std::string& d : s.dirs) {
        if (d.empty()) {
            s.faults.push_back("an empty entry: the current folder, whichever it is, is searched (a program in a repository you open could run in git's place)");
            continue;
        }
        if (d[0] != '/') {
            s.faults.push_back(d + ": relative, so a different folder from each folder a program is started in");
            continue;
        }
        if (!given.insert(d).second) {
            s.faults.push_back(d + ": given twice");
            continue;
        }
        if (!is_dir(d)) {
            // (macOS's path_helper lists its cryptexes' folders on every Mac, there or not.)
            if (!d.starts_with("/var/run/com.apple.security.cryptexd/")) s.faults.push_back(d + ": not there");
            continue;
        }
        if (!where.insert(real_path(d)).second) continue;  // (a link to a folder already searched)
        for (const std::string& n : names_in(d)) {
            const std::string p = d + "/" + n;
            if (!is_program(p)) continue;
            copies[n].push_back(d);
            files[n].insert(real_path(p));
        }
    }
    for (auto& [n, dirs] : copies)
        if (dirs.size() > 1 && files[n].size() > 1) s.shadowed.push_back({n, dirs});
    return s;
}

SearchPathSeen libs_seen(const std::string& var, const std::string& value, const std::vector<std::string>& system_dirs) {
    SearchPathSeen s;
    s.var = var;
    s.dirs = search_path_dirs(value);
    std::map<std::string, std::vector<std::string>> copies;
    std::set<std::string> given;
    for (const std::string& d : s.dirs) {
        if (d.empty()) {
            s.faults.push_back("an empty entry: the current folder is searched for libraries");
            continue;
        }
        if (!given.insert(d).second) {
            s.faults.push_back(d + ": given twice");
            continue;
        }
        if (!is_dir(d)) {
            s.faults.push_back(d + ": not there");
            continue;
        }
        for (const std::string& n : names_in(d))
            if (lib_name(n)) copies[n].push_back(d);
    }
    std::set<std::string> listed(given);
    for (const std::string& d : system_dirs) {
        if (!listed.insert(d).second || !is_dir(d)) continue;
        for (const std::string& n : names_in(d))
            if (auto it = copies.find(n); it != copies.end()) it->second.push_back(d);
    }
    for (auto& [n, dirs] : copies) {
        std::set<std::string> files;
        for (const std::string& d : dirs) files.insert(real_path(d + "/" + n));
        if (dirs.size() > 1 && files.size() > 1) s.shadowed.push_back({n, dirs});
    }
    return s;
}

std::vector<std::string> system_lib_dirs() {
    std::vector<std::string> out;
#if defined(__APPLE__)
    out = {"/usr/local/lib", "/usr/lib"};
#else
    // ld.so.conf's folders and those it includes, then the loader's own.
    std::vector<std::string> confs = {"/etc/ld.so.conf"};
    for (size_t i = 0; i < confs.size() && i < 64; ++i) {
        std::string text;
        if (FILE* f = std::fopen(confs[i].c_str(), "r")) {
            char buf[512];
            while (std::fgets(buf, sizeof buf, f)) text += buf;
            std::fclose(f);
        }
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            std::string l = text.substr(at, nl - at);
            at = nl + 1;
            if (const size_t h = l.find('#'); h != std::string::npos) l.resize(h);
            while (!l.empty() && (l.back() == ' ' || l.back() == '\t' || l.back() == '\r')) l.pop_back();
            while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.erase(0, 1);
            if (l.starts_with("include")) {
                std::string pat = l.substr(7);
                while (!pat.empty() && (pat.front() == ' ' || pat.front() == '\t')) pat.erase(0, 1);
                if (!pat.empty() && pat[0] != '/') pat = "/etc/" + pat;
                glob_t g{};
                if (::glob(pat.c_str(), 0, nullptr, &g) == 0)
                    for (size_t k = 0; k < g.gl_pathc; ++k) confs.emplace_back(g.gl_pathv[k]);
                ::globfree(&g);
            } else if (!l.empty() && l[0] == '/') {
                out.push_back(l);
            }
        }
    }
    for (const char* d : {"/lib", "/usr/lib", "/lib64", "/usr/lib64"}) out.emplace_back(d);
#endif
    return out;
}

void cmake_cache_compilers(std::string_view cache, std::string* c, std::string* cxx) {
    c->clear();
    cxx->clear();
    for (size_t at = 0; at < cache.size();) {
        const size_t nl = std::min(cache.find('\n', at), cache.size());
        std::string_view l = cache.substr(at, nl - at);
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        std::string* to = l.starts_with("CMAKE_C_COMPILER:") ? c : l.starts_with("CMAKE_CXX_COMPILER:") ? cxx : nullptr;
        if (const size_t eq = l.find('='); to && eq != std::string_view::npos) *to = std::string(l.substr(eq + 1));
    }
}

std::vector<BuildCompilers> builds_seen(const std::string& root, const ToolRun& run) {
    std::vector<BuildCompilers> out;
    if (root.empty() || !is_dir(root)) return out;
    std::vector<std::string> dirs = {root};
    std::vector<std::string> kids = names_in(root);
    std::sort(kids.begin(), kids.end());
    for (const std::string& n : kids) dirs.push_back(root + "/" + n);
    for (const std::string& d : dirs) {
        std::string text;
        if (FILE* f = std::fopen((d + "/CMakeCache.txt").c_str(), "r")) {
            char buf[4096];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (8u << 20)) text.append(buf, n);
            std::fclose(f);
        } else {
            continue;
        }
        BuildCompilers b;
        b.dir = d;
        cmake_cache_compilers(text, &b.c, &b.cxx);
        if (!b.c.empty() && is_program(b.c)) b.c_said = first_line(run(b.c, "--version"));
        if (!b.cxx.empty() && is_program(b.cxx)) b.cxx_said = first_line(run(b.cxx, "--version"));
        out.push_back(std::move(b));
        if (out.size() >= 8) break;
    }
    return out;
}

std::vector<ToolAbsent> tools_absent(const std::vector<ToolAsked>& asked, const std::vector<ToolSeen>& seen, const std::function<bool(const std::string& name)>& installs) {
    std::vector<ToolAbsent> out;
    for (const ToolAsked& a : asked)
        if (!find_tool(seen, a.name)) out.push_back({a.name, installs && installs(a.name)});
    return out;
}

ToolchainReport toolchain_report(const std::string& root, const ToolRun& run, const std::function<bool(const std::string& name)>& installs) {
    ToolchainReport r;
    const char* p = std::getenv("PATH");
    const std::string path = p ? p : "";
    r.tools = tools_seen(toolchain_tools(), path, run);
    r.absent = tools_absent(toolchain_tools(), r.tools, installs);
    r.builds = builds_seen(root, run);
    r.mismatches = tool_mismatches(r.tools, r.builds);
    r.paths.push_back(path_seen(path));
    const std::vector<std::string> sys = system_lib_dirs();
#if defined(__APPLE__)
    const char* libvars[] = {"DYLD_LIBRARY_PATH", "DYLD_FALLBACK_LIBRARY_PATH"};
#else
    const char* libvars[] = {"LD_LIBRARY_PATH"};
#endif
    for (const char* v : libvars)
        if (const char* val = std::getenv(v); val && *val) r.paths.push_back(libs_seen(v, val, sys));
    if (const char* pre = std::getenv(
#if defined(__APPLE__)
            "DYLD_INSERT_LIBRARIES"
#else
            "LD_PRELOAD"
#endif
            );
        pre && *pre) {
        SearchPathSeen s;
#if defined(__APPLE__)
        s.var = "DYLD_INSERT_LIBRARIES";
#else
        s.var = "LD_PRELOAD";
#endif
        s.faults.push_back(std::string(pre) + ": loaded into every program started from here");
        r.paths.push_back(std::move(s));
    }
    return r;
}

std::string toolchain_text(const ToolchainReport& r, size_t indent, std::vector<size_t>* absent_at) {
    std::string out;
    const std::string pad(indent, ' ');
    const auto heading = [&](const char* h) {
        std::string s = h;
        s.resize(std::max(indent, s.size() + 1), ' ');
        return s;
    };
    size_t width = 0, vwidth = 1;
    for (const ToolSeen& t : r.tools) width = std::max(width, t.name.size()), vwidth = std::max(vwidth, t.version.size());
    bool first = true;
    for (const ToolSeen& t : r.tools) {
        std::string name = t.name, version = t.version.empty() ? std::string("?") : t.version;
        name.resize(width, ' ');
        version.resize(vwidth, ' ');
        std::string said;  // (what it said instead, when that has no version: "Unable to locate a Java Runtime")
        if (t.version.empty() && !t.said.empty()) said = "  (" + (t.said.size() > 80 ? t.said.substr(0, 77) + "..." : t.said) + ")";
        out += (first ? heading("toolchains") : pad) + name + "  " + version + "  " + t.paths[0] + said + "\n";
        for (size_t i = 1; i < t.paths.size(); ++i) out += pad + std::string(width + 2, ' ') + "hides " + t.paths[i] + "\n";
        first = false;
    }
    if (first) out += heading("toolchains") + "none of the compilers, debuggers and build tools blit knows is on PATH\n";
    width = 0, first = true;
    for (const ToolAbsent& a : r.absent) width = std::max(width, a.name.size());
    if (absent_at) absent_at->clear();
    for (const ToolAbsent& a : r.absent) {
        std::string name = a.name;
        name.resize(width, ' ');
        if (absent_at) absent_at->push_back(static_cast<size_t>(std::ranges::count(out, '\n')));
        out += (first ? heading("absent") : pad) + name + (a.installs ? "  blit can install it\n" : "  not on PATH; blit knows no way to install it here\n");
        first = false;
    }
    for (const BuildCompilers& b : r.builds)
        out += heading("build") + b.dir + ": C " + (b.c.empty() ? std::string("(none)") : b.c) + (b.c_said.empty() ? "" : " (" + b.c_said + ")") + ", C++ " +
               (b.cxx.empty() ? std::string("(none)") : b.cxx) + (b.cxx_said.empty() ? "" : " (" + b.cxx_said + ")") + "\n";
    first = true;
    for (const ToolMismatch& m : r.mismatches) {
        out += (first ? heading("mismatches") : pad) + m.what + "\n" + pad + "  " + m.why + "\n";
        first = false;
    }
    if (first) out += heading("mismatches") + "none found\n";
    for (const SearchPathSeen& s : r.paths) {
        out += heading(s.var.c_str()) + std::to_string(s.dirs.size()) + (s.dirs.size() == 1 ? " folder" : " folders");
        if (s.var == "PATH" || !s.dirs.empty()) {
            const size_t n = s.shadowed.size();
            out += n ? ", " + std::to_string(n) + (s.var == "PATH" ? (n == 1 ? " program" : " programs") : (n == 1 ? " library" : " libraries")) + " in more than one (the first is used)" : ", none hidden";
        }
        out += "\n";
        for (const std::string& f : s.faults) out += pad + "! " + f + "\n";
        constexpr size_t kMost = 40;
        for (size_t i = 0; i < s.shadowed.size() && i < kMost; ++i) {
            const Shadowed& h = s.shadowed[i];
            out += pad + h.name + ": " + h.dirs[0];
            for (size_t k = 1; k < h.dirs.size(); ++k) out += ", hides " + h.dirs[k];
            out += "\n";
        }
        if (s.shadowed.size() > kMost) out += pad + "and " + std::to_string(s.shadowed.size() - kMost) + " more\n";
    }
    return out;
}

}  // namespace blit
