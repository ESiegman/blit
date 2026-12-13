// C and C++ projects' tools around the build:
//
//   - CMake's cache as a table (Enter changes a variable: configured again
//     with it), a ${VARIABLE}'s value at the cursor, a generator
//     expression worked out, the targets with their sources, and the file
//     in front added to a target's sources in CMakeLists.txt.
//   - A compiler cache's hits (ccache, sccache) in a build's summary.
//   - An ELF file's sections, segments, libraries and symbols as a table;
//     two ELF files' sizes, section by section and symbol by symbol.
//   - A linker's undefined reference: which object or library of the
//     build defines it, and the target_link_libraries that would bring it.
//   - The file's assembly from several compilers (or option sets), side by side.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>
#include <map>
#include <set>

#include "app.hpp"
#include "appclang.hpp"
#include "builds.hpp"
#include "strutil.hpp"
#include "asmtab.hpp"
#include "build.hpp"
#include "cmakeproj.hpp"
#include "cxxtext.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "gpukit.hpp"
#include "remote.hpp"
#include "table.hpp"
#include "termtabs.hpp"

namespace blit {

struct CxxToolsUi {
    struct Stats {
        std::string tool;  // "ccache", "sccache"
        CompilerCacheStats before;
        bool ready = false, ended = false;
    };
    std::map<u64, Stats> stats;  // by the run's terminal
    std::string last_said;       // (the tests')
};

namespace {

CxxToolsUi& ui_of(std::shared_ptr<CxxToolsUi>& p) {
    if (!p) p = std::make_shared<CxxToolsUi>();
    return *p;
}

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string cell(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

std::string on_path(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return {};
    std::string_view p(path);
    for (size_t at = 0; at <= p.size();) {
        size_t end = p.find(':', at);
        if (end == std::string_view::npos) end = p.size();
        const std::string full = std::string(p.substr(at, end - at)) + "/" + name;
        if (end > at && fs_kind(full) == 1) return full;
        at = end + 1;
    }
    return {};
}

std::unique_ptr<TableSource> tsv_source(const std::string& tsv, const char* name, std::stop_token stop, std::string* why) {
    return CsvSource::from_bytes(tsv, name, stop, [](u64, u64) {}, why);
}

// The active build folder of a project (its CMake configuration's), else build/.
std::string build_dir_of(const std::string& root) {
    std::string b = cmake_active_build(root);
    if (b.empty() && fs_kind(root + "/build/CMakeCache.txt") == 1) b = root + "/build";
    return b;
}

}  // namespace

// ---------------------------------------------------------------- CMake's cache

void App::cmake_cache_show() {
    const std::string root = build_root();
    const std::string build = build_dir_of(root);
    std::string text;
    if (build.empty() || !fs_read(build + "/CMakeCache.txt", &text, 64u << 20)) return notify("No CMakeCache.txt: configure the project first", 1);
    std::string tsv = "Name\tValue\tType\tAdvanced\tHelp\n";
    size_t n = 0;
    for (const CacheEntry& e : read_cmake_cache(text)) {
        if (e.internal || e.type == "STATIC") continue;
        tsv += cell(e.name) + "\t" + cell(e.value) + "\t" + e.type + "\t" + (e.advanced ? "yes" : "") + "\t" + cell(e.help) + "\n";
        ++n;
    }
    ui_of(cxxtools_).last_said = std::to_string(n) + " variables";
    table_open_source(
        "CMake cache: " + leaf(build),
        [tsv](std::stop_token stop, std::function<void()>, std::string* why) { return tsv_source(tsv, "cache.tsv", stop, why); },
        [this](const std::string& name) { cmake_cache_edit(name); });
    notify("CMake's cache (" + build + "): Enter on a variable changes it, and configures again");
}

// A cache variable given a value: configured again with -D (in the output
// terminal, its problems read), as cmake-gui's Configure does.
void App::cmake_cache_edit(const std::string& name) {
    const std::string root = build_root();
    const std::string build = build_dir_of(root);
    std::string text;
    if (build.empty() || !fs_read(build + "/CMakeCache.txt", &text, 64u << 20)) return notify("No CMakeCache.txt: configure the project first", 1);
    CacheEntry entry;
    for (const CacheEntry& e : read_cmake_cache(text))
        if (e.name == name) entry = e;
    if (entry.name.empty()) return notify(name + " is not in the cache", 1);
    auto go = [this, root, build, entry](const std::string& value) {
        if (value == entry.value) return;
        const std::string cmd = "cmake " + sh_word("-D" + entry.name + ":" + entry.type + "=" + value) + " -S " + sh_word(root) + " -B " + sh_word(build);
        ui_of(cxxtools_).last_said = cmd;
        builds().build_command(root, cmd, "Configure (" + entry.name + ")");
    };
    if (entry.type == "BOOL") {
        const bool on = entry.value == "ON" || entry.value == "TRUE" || entry.value == "1" || entry.value == "YES";
        find_choose_item(entry.name + (entry.help.empty() ? std::string() : " (" + entry.help + ")"), {on ? "\xE2\x97\x8F ON" : "  ON", on ? "  OFF" : "\xE2\x97\x8F OFF"},
                         [go](int i) {
                             if (i == 0) go("ON");
                             else if (i == 1) go("OFF");
                         });
        return;
    }
    find_choose(kFindInput, entry.name + " =", entry.value, go);
}

void App::cmake_variable_show() {
    Doc& d = *pane_->doc;
    const Buffer& b = d.ed.buf;
    const u64 cur = d.ed.cursor(), line = b.line_of(cur), ls = b.line_start(line);
    const std::string text = b.text(ls, d.ed.line_end(line) - ls);
    std::string name = cmake_variable_at(text, static_cast<size_t>(cur - ls));
    if (name.empty()) {  // (a bare name: the word at the cursor, as set() and if() write it)
        size_t a = static_cast<size_t>(cur - ls), z = a;
        auto w = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        while (a > 0 && w(text[a - 1])) --a;
        while (z < text.size() && w(text[z])) ++z;
        name = text.substr(a, z - a);
    }
    if (name.empty()) return notify("No CMake variable at the cursor", 1);
    const std::string build = build_dir_of(build_root());
    std::string cache;
    if (build.empty() || !fs_read(build + "/CMakeCache.txt", &cache, 64u << 20)) return notify("No CMakeCache.txt: configure the project first", 1);
    for (const CacheEntry& e : read_cmake_cache(cache))
        if (e.name == name) {
            std::vector<std::string> lines{e.value.empty() ? "(empty)" : e.value, e.type + (e.advanced ? ", advanced" : "")};
            if (!e.help.empty()) lines.push_back(e.help);
            ui_of(cxxtools_).last_said = name + " = " + e.value;
            return vim_float(name + " (" + leaf(build) + "'s cache)", std::move(lines));
        }
    ui_of(cxxtools_).last_said = name + " not cached";
    notify(name + " is not in the cache (a variable the CMakeLists.txt sets, not cached)");
}

void App::genex_eval_here() {
    Doc& d = *pane_->doc;
    const Buffer& b = d.ed.buf;
    const u64 cur = d.ed.cursor(), line = b.line_of(cur), ls = b.line_start(line);
    const std::string text = b.text(ls, d.ed.line_end(line) - ls);
    const size_t at = static_cast<size_t>(cur - ls);
    // The outermost $<...> around the cursor (or the first on the line).
    size_t from = std::string::npos, to = std::string::npos;
    for (size_t s = text.find("$<"); s != std::string::npos; s = text.find("$<", to == std::string::npos ? s + 2 : to)) {
        int depth = 0;
        size_t e = s;
        for (; e < text.size(); ++e) {
            if (text.compare(e, 2, "$<") == 0) ++depth, ++e;
            else if (text[e] == '>' && --depth == 0) break;
        }
        if (e >= text.size()) break;
        if (from == std::string::npos || (at >= s && at <= e)) from = s, to = e + 1;
        if (at >= s && at <= e) break;
    }
    if (from == std::string::npos) return notify("No generator expression ($<...>) on this line", 1);
    const std::string expr = text.substr(from, to - from);
    const std::string root = build_root(), build = build_dir_of(root);
    std::string cache;
    GenexContext c;
    c.language = "CXX";
#if defined(__APPLE__)
    c.platform = "Darwin";
#elif defined(_WIN32)
    c.platform = "Windows";
#else
    c.platform = "Linux";
#endif
    if (!build.empty() && fs_read(build + "/CMakeCache.txt", &cache, 64u << 20))
        for (const CacheEntry& e : read_cmake_cache(cache))
            if (e.name == "CMAKE_BUILD_TYPE") c.config = e.value;
    bool complete = true;
    const std::string out = eval_genex(expr, c, &complete);
    ui_of(cxxtools_).last_said = out;
    vim_float("Generator expression" + (c.config.empty() ? std::string() : " (" + c.config + ", " + c.platform + ")"),
              {expr, "= " + (out.empty() ? std::string("(empty)") : out), complete ? std::string() : "(what is left as written depends on what blit cannot know here)"});
}

// ---------------------------------------------------------------- CMake's targets

void App::cmake_targets_show() {
    const std::string root = build_root(), build = build_dir_of(root);
    CmakeModel m;
    std::string why;
    if (build.empty() || !cmake_read(build, &m, &why)) return notify(why.empty() ? std::string("No CMake build folder configured: configure the project first") : why, 1);
    std::string tsv = "Source\tTarget\tType\tMakes\n";
    size_t n = 0;
    for (const CmakeTarget& t : m.targets) {
        const std::string makes = t.artifacts.empty() ? std::string() : leaf(t.artifacts[0]);
        if (t.sources.empty()) tsv += "\t" + t.name + "\t" + t.type + "\t" + makes + "\n";
        for (const std::string& s : t.sources) {
            tsv += cell(s.starts_with(root + "/") ? s.substr(root.size() + 1) : s) + "\t" + t.name + "\t" + t.type + "\t" + makes + "\n";
            ++n;
        }
    }
    ui_of(cxxtools_).last_said = std::to_string(m.targets.size()) + " targets, " + std::to_string(n) + " sources";
    table_open_source(
        "CMake targets",
        [tsv](std::stop_token stop, std::function<void()>, std::string* no) { return tsv_source(tsv, "targets.tsv", stop, no); },
        [this, root](const std::string& source) {
            if (source.empty()) return;
            const std::string path = source.starts_with('/') ? source : root + "/" + source;
            open_path(path.c_str());
        });
}

void App::cmake_add_to_target() {
    Doc& d = *pane_->doc;
    if (d.ed.path.empty() || is_remote(d.ed.path)) return notify("Add a file to a target: a saved file of a CMake project on this machine", 1);
    const std::string path = full_path(d.ed.path), root = build_root(), build = build_dir_of(root);
    CmakeModel m;
    std::string why;
    std::vector<std::string> names;
    if (!build.empty() && cmake_read(build, &m, &why))
        for (const CmakeTarget& t : m.targets)
            if (t.type != "UTILITY" && t.type != "INTERFACE_LIBRARY") names.push_back(t.name);
    // (Not configured: the targets the CMakeLists.txt files make.)
    std::vector<std::string> lists = files_under(root, {"CMakeLists.txt"}, 6, 400);
    if (names.empty())
        for (const std::string& f : lists) {
            std::string text;
            if (!fs_read(f, &text, 4u << 20)) continue;
            for (const char* call : {"add_executable(", "add_library("})
                for (size_t at = text.find(call); at != std::string::npos; at = text.find(call, at + 1)) {
                    size_t a = at + std::strlen(call);
                    while (a < text.size() && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
                    size_t z = a;
                    while (z < text.size() && !std::isspace(static_cast<unsigned char>(text[z])) && text[z] != ')') ++z;
                    if (z > a) names.push_back(text.substr(a, z - a));
                }
        }
    if (names.empty()) return notify("No targets found in the project's CMakeLists.txt", 1);
    std::ranges::sort(names);
    names.erase(std::unique(names.begin(), names.end()), names.end());
    find_choose_item("Add " + leaf(path) + " to the target", names, [this, names, lists, path](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        const std::string target = names[static_cast<size_t>(i)];
        // The CMakeLists.txt that makes it (nearest the file first), the
        // file named from that one's folder.
        std::vector<std::string> order = lists;
        std::ranges::sort(order, [&](const std::string& a, const std::string& b) {
            const bool ia = path.starts_with(parent_of(a) + "/"), ib = path.starts_with(parent_of(b) + "/");
            if (ia != ib) return ia;
            return a.size() > b.size();
        });
        std::string first_why;
        for (const std::string& f : order) {
            std::string text, no;
            if (!fs_read(f, &text, 4u << 20)) continue;
            const std::string dir = parent_of(f);
            std::string rel = path.starts_with(dir + "/") ? path.substr(dir.size() + 1) : path;
            if (!path.starts_with(dir + "/")) rel = "${PROJECT_SOURCE_DIR}/" + (path.starts_with(build_root() + "/") ? path.substr(build_root().size() + 1) : path);
            if (!cmake_add_source(&text, target, rel, &no)) {
                if (first_why.empty() && no.find("no add_") == std::string::npos && no.find("No ") == std::string::npos) first_why = no;
                continue;
            }
            // (Open: as one change of its text, which undo takes back; else written.)
            Doc* open = nullptr;
            for (const std::unique_ptr<Pane>& p : panes_)
                for (const std::shared_ptr<Doc>& x : p->docs)
                    if (!x->ed.path.empty() && full_path(x->ed.path) == f) open = x.get();
            if (open) {
                open->ed.begin_group();
                open->ed.replace(0, open->ed.buf.size(), text);
                open->ed.end_group();
                Pane* const keep = pane_;
                for (const std::unique_ptr<Pane>& p : panes_)
                    for (const std::shared_ptr<Doc>& x : p->docs)
                        if (x.get() == open) pane_ = p.get();
                save();
                pane_ = keep;
            } else {
                std::string err;
                if (!fs_write(f, text, &err)) return notify("Cannot write " + f + ": " + err, 2);
            }
            ui_of(cxxtools_).last_said = "added " + rel + " to " + target + " in " + leaf(parent_of(f)) + "/CMakeLists.txt";
            return notify("Added " + rel + " to " + target + " (" + f + ")");
        }
        notify(first_why.empty() ? "No add_executable, add_library or target_sources of " + target + " in a CMakeLists.txt here" : first_why, 1);
    });
}

void App::conan_install() {
    const std::string root = build_root();
    if (fs_kind(root + "/conanfile.txt") != 1 && fs_kind(root + "/conanfile.py") != 1) return notify("No conanfile.txt or conanfile.py in " + root, 1);
    if (!builds().build_run_named("Conan install", false)) notify("No \"Conan install\" task here", 1);
}

// ---------------------------------------------------------------- a compiler cache's hits

// The run's start: if its build goes through ccache or sccache (a launcher
// in its CMake cache, or named in its command), the cache's counts now.
void App::cache_stats_start(u64 doc, const std::string& dir, const std::string& cmd) {
    if (is_remote(dir)) return;
    std::string tool;
    for (const char* t : {"sccache", "ccache"})
        if (cmd.find(t) != std::string::npos) tool = t;
    if (tool.empty()) {
        const std::string root = build_root();
        std::string cache;
        const std::string build = root.empty() ? std::string() : build_dir_of(root);
        if (!build.empty() && fs_read(build + "/CMakeCache.txt", &cache, 64u << 20))
            for (const CacheEntry& e : read_cmake_cache(cache))
                if (e.name.ends_with("_COMPILER_LAUNCHER") || e.name == "CMAKE_C_COMPILER" || e.name == "CMAKE_CXX_COMPILER")
                    for (const char* t : {"sccache", "ccache"})
                        if (leaf(e.value).starts_with(t)) tool = t;
    }
    if (tool.empty() || on_path(tool).empty()) return;
    CxxToolsUi& u = ui_of(cxxtools_);
    u.stats[doc] = {tool, {}, false, false};
    script_run({tool, tool == "ccache" ? "--print-stats" : "--show-stats"}, dir, [this, doc](int, const std::string& out, const std::string&) {
        CxxToolsUi& x = ui_of(cxxtools_);
        const auto it = x.stats.find(doc);
        if (it == x.stats.end()) return;
        it->second.before = read_cache_stats(out);
        it->second.ready = true;
        if (it->second.ended) cache_stats_end(doc);  // (a run quicker than the question)
    });
}

void App::cache_stats_end(u64 doc) {
    if (!cxxtools_) return;
    CxxToolsUi& u = *cxxtools_;
    const auto it = u.stats.find(doc);
    if (it == u.stats.end()) return;
    if (!it->second.ready) {
        it->second.ended = true;
        return;
    }
    const CxxToolsUi::Stats was = it->second;
    u.stats.erase(it);
    if (!was.before.known) return;
    script_run({was.tool, was.tool == "ccache" ? "--print-stats" : "--show-stats"}, build_root(), [this, doc, was](int, const std::string& out, const std::string&) {
        const CompilerCacheStats now = read_cache_stats(out);
        if (!now.known || now.hits < was.before.hits || now.misses < was.before.misses) return;
        const u64 hits = now.hits - was.before.hits, misses = now.misses - was.before.misses;
        if (hits + misses == 0) return;
        const std::string words = was.tool + " " + std::to_string(hits) + "/" + std::to_string(hits + misses) + " hits (" + std::to_string(hits * 100 / (hits + misses)) + "%)";
        ui_of(cxxtools_).last_said = words;
        builds().build_results(doc, words);
    });
}

// ---------------------------------------------------------------- ELF files

namespace {

// The libraries a dynamic ELF file needs (DT_NEEDED), from .dynamic and .dynstr.
std::vector<std::string> needed_of(const Elf& e) {
    std::vector<std::string> out;
    const ElfSection* dyn = e.section(".dynamic");
    const std::string_view str = e.data(".dynstr");
    if (!dyn || str.empty()) return out;
    const std::string_view d = e.data(*dyn);
    const size_t w = e.wide() ? 8 : 4;
    auto get = [&](size_t at) {
        u64 v = 0;
        for (size_t i = 0; i < w; ++i) {
            const u64 b = static_cast<unsigned char>(d[at + i]);
            v |= e.little() ? b << (8 * i) : b << (8 * (w - 1 - i));
        }
        return v;
    };
    for (size_t at = 0; at + 2 * w <= d.size(); at += 2 * w) {
        const u64 tag = get(at), val = get(at + w);
        if (tag == 0) break;
        if (tag == 1 && val < str.size()) out.emplace_back(str.substr(val, str.find('\0', val) - val));
    }
    return out;
}

const char* section_type(u32 t) {
    switch (t) {
        case 0: return "NULL";
        case 1: return "PROGBITS";
        case 2: return "SYMTAB";
        case 3: return "STRTAB";
        case 4: return "RELA";
        case 6: return "DYNAMIC";
        case 7: return "NOTE";
        case 8: return "NOBITS";
        case 9: return "REL";
        case 11: return "DYNSYM";
        case 14: return "INIT_ARRAY";
        case 15: return "FINI_ARRAY";
        default: return "";
    }
}

std::string section_flags(u64 f) {
    std::string s;
    if (f & 2) s += 'A';
    if (f & 1) s += 'W';
    if (f & 4) s += 'X';
    return s;
}

// An ELF file's sizes by name: its sections' (allocated ones), and its
// functions' and objects' (by name; the same name twice, added).
std::map<std::string, u64> sizes_of(const Elf& e, bool sections) {
    std::map<std::string, u64> out;
    if (sections) {
        for (const ElfSection& s : e.sections())
            if ((s.flags & 2) && s.size) out[std::string(s.name)] += s.size;
        return out;
    }
    for (const ElfSymbol& s : e.symbols())
        if ((s.type == 1 || s.type == 2) && s.size && !s.name.empty()) out[std::string(s.name)] += s.size;
    return out;
}

}  // namespace

void App::elf_inspect(const std::string& given) {
    std::string path = given;
    if (path.empty() && pane_->doc && !pane_->doc->ed.path.empty() && !is_remote(pane_->doc->ed.path)) {  // (the file in front, if it is one)
        std::string head;
        if (fs_read(full_path(pane_->doc->ed.path), &head, 1u << 30) && head.starts_with("\x7f" "ELF")) path = full_path(pane_->doc->ed.path);
    }
    if (path.empty() || is_remote(path)) {
        return find_choose(kFindOpen, "Inspect the ELF file", build_dir_of(build_root()) + "/", [this](const std::string& p) {
            if (!p.empty()) elf_inspect(full_path(p));
        });
    }
    cpp_job([path](std::stop_token) -> std::function<void(App&)> {
        std::string why;
        std::shared_ptr<const Elf> e = Elf::read_file(path, &why);
        if (!e) return [path, why](App& app) { app.notify(leaf(path) + ": not an ELF file (" + why + ")", 1); };
        std::string tsv = "Kind\tName\tAddress\tSize\tType\tFlags\n";
        for (const ElfSection& s : e->sections())
            if (!s.name.empty()) tsv += "section\t" + cell(std::string(s.name)) + "\t" + hex(s.addr) + "\t" + std::to_string(s.size) + "\t" + section_type(s.type) + "\t" + section_flags(s.flags) + "\n";
        for (const ElfSegment& s : e->segments()) {
            const char* t = s.type == 1 ? "LOAD" : s.type == 2 ? "DYNAMIC" : s.type == 3 ? "INTERP" : s.type == 4 ? "NOTE" : s.type == 6 ? "PHDR" : s.type == 7 ? "TLS" : "";
            std::string fl;
            fl += (s.flags & 4) ? 'R' : '-';
            fl += (s.flags & 2) ? 'W' : '-';
            fl += (s.flags & 1) ? 'X' : '-';
            tsv += "segment\t" + std::string(*t ? t : "other") + "\t" + hex(s.vaddr) + "\t" + std::to_string(s.memsz) + "\t" + "file " + std::to_string(s.filesz) + "\t" + fl + "\n";
        }
        for (const std::string& n : needed_of(*e)) tsv += "needs\t" + cell(n) + "\t\t\t\t\n";
        std::vector<const ElfSymbol*> syms;
        for (const ElfSymbol& s : e->symbols())
            if ((s.type == 1 || s.type == 2) && !s.name.empty()) syms.push_back(&s);
        std::ranges::stable_sort(syms, [](const ElfSymbol* a, const ElfSymbol* b) { return a->size > b->size; });
        if (syms.size() > 20000) syms.resize(20000);
        for (const ElfSymbol* s : syms)
            tsv += std::string("symbol\t") + cell(std::string(s->name)) + "\t" + hex(s->value) + "\t" + std::to_string(s->size) + "\t" + (s->type == 2 ? "FUNC" : "OBJECT") + "\t" +
                   (s->bind == 0 ? "local" : s->bind == 2 ? "weak" : "global") + "\n";
        const std::string head = e->machine_name() + (e->wide() ? ", 64-bit" : ", 32-bit") + (e->type() == 1 ? ", object" : e->type() == 3 ? ", shared or PIE" : e->type() == 2 ? ", executable" : "");
        return [path, tsv, head](App& app) {
            ui_of(app.cxxtools_).last_said = head;
            app.table_open_source("ELF: " + leaf(path), [tsv](std::stop_token stop, std::function<void()>, std::string* no) { return tsv_source(tsv, "elf.tsv", stop, no); });
            app.notify(leaf(path) + ": " + head);
        };
    });
}

void App::elf_compare(const std::string& a, const std::string& b) {
    if (a.empty()) {
        std::string here = pane_->doc && !pane_->doc->ed.path.empty() ? full_path(pane_->doc->ed.path) : build_dir_of(build_root()) + "/";
        return find_choose(kFindOpen, "Compare the sizes of (the older build)", here, [this](const std::string& p) {
            if (!p.empty()) elf_compare(full_path(p), {});
        });
    }
    if (b.empty()) {
        return find_choose(kFindOpen, "with (the newer build)", parent_of(a) + "/", [this, a](const std::string& p) {
            if (!p.empty()) elf_compare(a, full_path(p));
        });
    }
    cpp_job([a, b](std::stop_token) -> std::function<void(App&)> {
        std::string why;
        std::shared_ptr<const Elf> x = Elf::read_file(a, &why), y = x ? Elf::read_file(b, &why) : nullptr;
        if (!x || !y) return [why](App& app) { app.notify("Not an ELF file: " + why, 1); };
        std::string tsv = "Kind\tName\tBefore\tAfter\tChange\n";
        i64 total = 0;
        for (const bool sections : {true, false}) {
            const auto was = sizes_of(*x, sections), now = sizes_of(*y, sections);
            std::vector<std::tuple<i64, std::string, u64, u64>> rows;
            std::set<std::string> names;
            for (const auto& [n, _] : was) names.insert(n);
            for (const auto& [n, _] : now) names.insert(n);
            for (const std::string& n : names) {
                const u64 p = was.contains(n) ? was.at(n) : 0, q = now.contains(n) ? now.at(n) : 0;
                if (p == q) continue;
                rows.emplace_back(static_cast<i64>(q) - static_cast<i64>(p), n, p, q);
                if (sections) total += static_cast<i64>(q) - static_cast<i64>(p);
            }
            std::ranges::sort(rows, [](const auto& l, const auto& r) { return std::abs(std::get<0>(l)) > std::abs(std::get<0>(r)); });
            if (!sections && rows.size() > 20000) rows.resize(20000);
            for (const auto& [d, n, p, q] : rows)
                tsv += std::string(sections ? "section" : "symbol") + "\t" + cell(n) + "\t" + (p ? std::to_string(p) : "-") + "\t" + (q ? std::to_string(q) : "-") + "\t" + (d > 0 ? "+" : "") + std::to_string(d) + "\n";
        }
        return [a, b, tsv, total](App& app) {
            const std::string said = leaf(b) + " vs " + leaf(a) + ": " + (total > 0 ? "+" : "") + std::to_string(total) + " bytes allocated";
            ui_of(app.cxxtools_).last_said = said;
            app.table_open_source("Sizes: " + leaf(a) + " \xE2\x86\x92 " + leaf(b), [tsv](std::stop_token stop, std::function<void()>, std::string* no) { return tsv_source(tsv, "sizes.tsv", stop, no); });
            app.notify(said);
        };
    });
}

// ---------------------------------------------------------------- undefined references

void App::link_symbol_find() {
    std::string symbol;
    std::string from;  // the file whose link failed (its target is the one to link the library to)
    if (const i64 i = clang_tools().build_problem_here(); i >= 0) {
        const BuildProblem& p = builds().build_problems()[static_cast<size_t>(i)];
        symbol = undefined_symbol(p.message);
        from = p.path;
    }
    if (symbol.empty())
        for (const BuildProblem& p : builds().build_problems())
            if (!(symbol = undefined_symbol(p.message)).empty()) {
                from = p.path;
                break;
            }
    if (symbol.empty()) {  // (the linker's line, in the output of a run that failed: GCC's collect2 says only that ld failed)
        std::set<u64> runs;
        for (size_t i = 0; i < builds().build_problems().size(); ++i)
            if (const u64 id = builds().build_problem_doc(i)) runs.insert(id);
        for (const u64 id : runs) {
            Doc* d = find_doc(id);
            TermLines tl;
            if (!d || !d->term || !term_lines(*d, &tl)) continue;
            for (size_t at = 0; at < tl.text.size() && symbol.empty();) {
                size_t nl = tl.text.find('\n', at);
                if (nl == std::string::npos) nl = tl.text.size();
                const std::string line = tl.text.substr(at, nl - at);
                symbol = undefined_symbol(line);
                if (!symbol.empty() && line.find(":(") != std::string::npos) from = full_path(build_root() + "/" + line.substr(0, line.find(":(")));
                at = nl + 1;
            }
            if (!symbol.empty()) break;
        }
    }
    if (symbol.empty()) return notify("No undefined reference among the build's problems", 1);
    const std::string root = build_root(), build = build_dir_of(root);
    if (build.empty()) return notify("No build folder to look for " + symbol + " in", 1);
    if (on_path("nm").empty()) return notify("nm is not installed", 1);
    notify("Looking for " + symbol + " in the build's objects and libraries\xE2\x80\xA6");
    const std::string script = "find . \\( -name '*.o' -o -name '*.obj' -o -name '*.a' -o -name '*.so' -o -name '*.so.*' -o -name '*.dylib' \\) -type f -print0 | xargs -0 nm -A -C --defined-only 2>/dev/null";
    script_run({"sh", "-c", script}, build, [this, symbol, from, root, build](int, const std::string& out, const std::string&) {
        const std::string bare = symbol.substr(0, symbol.find('('));
        std::vector<NmSymbol> hits;
        for (NmSymbol& s : read_nm_defined(out))
            if (s.name == symbol || s.name == bare || s.name.substr(0, s.name.find('(')) == bare) hits.push_back(std::move(s));
        if (hits.empty()) {
            ui_of(cxxtools_).last_said = "not defined";
            return notify(symbol + " is defined in none of the build's objects or libraries: a library from outside the project (find_package), or a definition not written yet", 1);
        }
        // Each file to a target: a library it makes, or the target whose objects folder it is in.
        CmakeModel m;
        std::string why;
        const bool model = cmake_read(build, &m, &why);
        auto target_of_file = [&](const std::string& file) -> std::string {
            std::string f = file.substr(0, file.find(':'));  // (an archive's member after its name)
            if (f.starts_with("./")) f = f.substr(2);
            const std::string full = build + "/" + f;
            if (model)
                for (const CmakeTarget& t : m.targets)
                    for (const std::string& a : t.artifacts)
                        if (a == full || leaf(a) == leaf(f)) return t.name;
            if (const size_t at = f.find("CMakeFiles/"); at != std::string::npos) {
                const size_t dot = f.find(".dir/", at);
                if (dot != std::string::npos) return f.substr(at + 11, dot - at - 11);
            }
            return {};
        };
        std::string consumer;
        if (model && !from.empty())
            for (const CmakeTarget& t : m.targets)
                if (std::ranges::find(t.sources, from) != t.sources.end()) consumer = t.name;
        std::vector<std::string> items, lines;
        std::set<std::string> seen;
        for (const NmSymbol& s : hits) {
            const std::string t = target_of_file(s.file);
            const std::string line = t.empty() ? std::string() : "target_link_libraries(" + (consumer.empty() ? std::string("<your target>") : consumer) + " PRIVATE " + t + ")";
            if (!seen.insert(s.file + line).second) continue;
            items.push_back(s.file.substr(0, s.file.find(':')) + (t.empty() ? std::string() : "  \xC2\xB7 " + line));
            lines.push_back(line);
            if (items.size() >= 40) break;
        }
        ui_of(cxxtools_).last_said = items.front();
        find_choose_item(symbol + " is defined in (Enter copies the line)", items, [this, lines](int i) {
            if (i < 0 || static_cast<size_t>(i) >= lines.size() || lines[static_cast<size_t>(i)].empty()) return;
            SDL_SetClipboardText(lines[static_cast<size_t>(i)].c_str());
            notify("Copied: " + lines[static_cast<size_t>(i)]);
        });
    });
}

// ---------------------------------------------------------------- compilers compared

// The C and C++ compilers on the PATH, versioned ones too (g++-14, clang++-18).
std::vector<std::string> App::compilers_found() {
    std::vector<std::string> found;
    for (const char* base : {"g++", "clang++", "gcc", "clang", "c++", "cc"}) {
        if (!on_path(base).empty()) found.emplace_back(base);
        for (int v = 30; v >= 9; --v)
            if (!on_path(std::string(base) + "-" + std::to_string(v)).empty()) found.push_back(std::string(base) + "-" + std::to_string(v));
    }
    return found;
}

// "Compare compilers' assembly…": two to start with; "Add a compiler to the
// comparison…" adds a column (another compiler, or one already there with
// other options: g++ -O0 beside g++ -O3), "Remove the compiler from the
// comparison" takes one out, and "Change the compiler's options…" in a
// column changes its options. Each column is an assembly tab of the file
// (appasm.cpp), made from its text as it is, again when it is saved, and
// linked to it and to the other columns line by line as that tab is.
void App::compilers_compare() {
    Doc& d = *pane_->doc;
    if (d.term || d.read_only || d.asmv) return notify("Compare compilers: in a C or C++ file (or a scratch buffer)", 1);
    const std::vector<std::string> found = compilers_found();
    if (found.size() < 2) return notify("Fewer than two compilers on the PATH (one compiler with two sets of options: Add a compiler to the comparison\xE2\x80\xA6)", 1);
    find_choose_item("The first compiler", found, [this, found](int i) {
        if (i < 0) return;
        const std::string first = found[static_cast<size_t>(i)];
        std::vector<std::string> rest;
        for (const std::string& c : found)
            if (c != first) rest.push_back(c);
        find_choose_item("Beside " + first + ", the compiler", rest, [this, first, rest](int k) {
            if (k < 0) return;
            compilers_compare_with({first, rest[static_cast<size_t>(k)]});
        });
    });
}

// One column more for the file: an assembly tab with the compiler (and
// these options of its own), in a split to the right of `left`.
Doc* App::compilers_column(Doc& src, const std::string& cc, const std::vector<std::string>& extra, Pane* left) {
    const std::string& path = src.ed.path;
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of('/');
    const std::string ext = path.empty() || dot == std::string::npos || (slash != std::string::npos && dot < slash) ? std::string(".cpp") : path.substr(dot);
    const std::string dir = cache_dir() + "/compilers";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return notify("Cannot make " + dir + ": " + err, 2), nullptr;
    Pane* const editing = pane_;
    Pane* into = split_pane(left, kEdgeRight);
    if (!into) into = left;
    pane_ = into;
    Doc* tab = add_doc(pane_->tab + 1);
    tab->title = cc;
    tab->read_only = true;
    tab->asmv = std::make_shared<AsmTab>();
    AsmTab& t = *tab->asmv;
    t.source = src.id;
    t.cc = cc;
    t.extra = extra;
    t.of = path.empty() || is_remote(path) ? std::string() : full_path(path);
    t.path = dir + "/" + std::to_string(src.id) + "-" + std::to_string(tab->id) + ext;  // (the file's text, written there each time it is made)
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == tab) tab_show(i);
    pane_ = editing;
    asm_ask(*tab);
    return tab;
}

// The file in front (as it is, saved or not) made into assembly by each
// compiler, side by side, each in a split to the right of the one before.
void App::compilers_compare_with(const std::vector<std::string>& compilers) {
    Doc& d = *pane_->doc;
    if (d.term || d.asmv) return notify("Compare compilers: in a C or C++ file (or a scratch buffer)", 1);
    if (is_remote(d.ed.path)) return notify("Compare compilers: a file on this machine (its compilers are this machine's)", 1);
    Pane* const editing = pane_;
    Pane* left = editing;
    for (const std::string& cc : compilers) {
        Doc* tab = compilers_column(d, cc, {}, left);
        if (!tab) break;
        if (Pane* p = nullptr; find_doc(tab->id, &p)) left = p;
    }
    focus_pane(editing);
    pane_ = editing;
    std::string names;
    for (size_t i = 0; i < compilers.size(); ++i) names += (i == 0 ? "" : i + 1 == compilers.size() ? " and " : ", ") + compilers[i];
    notify("The assembly of " + names + ", side by side (made again when the file is saved; Add a compiler to the comparison\xE2\x80\xA6 for more)");
}

// A column more: a compiler (one already there too, for other options),
// then its options besides the file's own (-O3, -march=native, -DNDEBUG).
// The file in front, or the one whose column is in front.
void App::compilers_add(const std::string& cc, const std::string& options) {
    Doc* src = pane_->doc->asmv ? find_doc(pane_->doc->asmv->source) : pane_->doc;
    if (!src || src->term || src->asmv) return notify("Add a compiler to the comparison: in a C or C++ file, or one of its columns", 1);
    if (is_remote(src->ed.path)) return notify("Compare compilers: a file on this machine (its compilers are this machine's)", 1);
    if (cc.empty()) {
        const std::vector<std::string> found = compilers_found();
        if (found.empty()) return notify("No C or C++ compiler on the PATH", 1);
        return find_choose_item("The compiler to add", found, [this, found, id = src->id](int i) {
            if (i < 0) return;
            const std::string pick = found[static_cast<size_t>(i)];
            find_choose(kFindInput, pick + "'s options (besides the file's own; none: as they are)", {}, [this, pick, id](const std::string& typed) {
                Doc* s = find_doc(id);
                if (!s) return;
                Pane* p = nullptr;
                if (find_doc(id, &p)) focus_pane(p);
                compilers_add(pick, typed);
            });
        });
    }
    std::vector<std::string> extra = command_words(options);
    // (To the right of the file's last column, else of the file.)
    Pane* left = nullptr;
    Pane* home = nullptr;
    find_doc(src->id, &home);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->asmv && x->asmv->source == src->id && !x->asmv->cc.empty()) left = p.get();
    Pane* const editing = pane_;
    Doc* tab = compilers_column(*src, cc, extra, left ? left : home ? home : pane_);
    focus_pane(editing);
    pane_ = editing;
    if (tab) notify("Added " + tab->title + " to the comparison");
}

// The column in front taken out (its tab closed, and its split if it was
// the only tab there); with the file in front, one of its columns chosen.
void App::compilers_remove() {
    Doc& d = *pane_->doc;
    auto close = [this](u64 id) {
        Pane* p = nullptr;
        size_t at = 0;
        if (!find_doc(id, &p, &at)) return;
        Pane* const keep = pane_;
        pane_ = p;
        const std::string title = p->docs[at]->title;
        tab_close(at, true);
        bool still = false;
        for (const std::unique_ptr<Pane>& q : panes_) still |= q.get() == keep;
        if (still && keep != p) pane_ = keep;
        notify("Took " + title + " out of the comparison");
    };
    if (d.asmv && !d.asmv->cc.empty()) return close(d.id);
    std::vector<u64> ids;
    std::vector<std::string> names;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->asmv && x->asmv->source == d.id && !x->asmv->cc.empty()) ids.push_back(x->id), names.push_back(x->title);
    if (ids.empty()) return notify("No compilers compared for this file (Compare compilers' assembly\xE2\x80\xA6)", 1);
    if (ids.size() == 1) return close(ids[0]);
    find_choose_item("Take out of the comparison", names, [ids, close](int i) {
        if (i >= 0) close(ids[static_cast<size_t>(i)]);
    });
}

std::string App::cxxtools_dump() { return cxxtools_ ? cxxtools_->last_said : std::string(); }

}  // namespace blit
