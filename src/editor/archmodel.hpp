#pragma once
// A project's shape, read from its files and its history (apparch.cpp
// shows it): which file depends on which (C and C++ #includes, Python
// imports, MATLAB calls, SystemVerilog instances), what changes together
// in git (ROSE's "who changed this also changed that", Zimmermann et al.,
// ICSE 2004; co-change with no structural link a modularity violation,
// Wong et al., ICSE 2011), the files that change most (churn, Nagappan
// and Ball, ICSE 2005), a dependency structure matrix of folders
// (Sangal et al., OOPSLA 2005), a reflexion model against a sketch of the
// architecture (Murphy, Notkin and Sullivan, FSE 1995), and Markdown's
// code references that no longer resolve (Tan, Wagner and Treude, EMSE
// 2023). Plain counting and reading; knows no window.
#include <functional>
#include <map>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "cxxmodules.hpp"

namespace blit {

// ---- the files and what they depend on

struct ArchFile {
    std::string path;  // relative to the root ("src/main.c")
    std::string text;
    u32 lines = 0;
};
// The project's source files under root (not .git, build folders,
// node_modules, .blit or the like; at most `most` files, each at most
// 1 MB): C, C++, Python, MATLAB, Verilog and SystemVerilog.
// every_language: also the languages arch_deps reads only the imports of
// (Rust, Go, JavaScript and TypeScript, Java, Kotlin, Scala, Ruby, Lua,
// Zig, Haskell, Julia, Dart, PHP), not drawn as the architecture.
// skip: a file or folder (relative) left out, a folder with all under it.
std::vector<ArchFile> arch_files(const std::string& root, size_t most = 20000, bool every_language = false, const std::function<bool(const std::string&)>& skip = {});
// The Python files alone, `most` of them, till `stop` is asked for.
std::vector<ArchFile> arch_python_files(const std::string& root, const std::stop_token& stop, size_t most = 20000);
// The same files' paths alone, each with what tells whether it was written
// since (its time and size).
std::vector<std::pair<std::string, u64>> arch_paths(const std::string& root, size_t most = 20000, const std::function<bool(const std::string&)>& skip = {});
// A shell command run in a project's folder (another machine's, where each
// file read is a round trip): the files of these extensions, in the folders
// arch_files goes into, that have a line of `pattern` (grep -E's), one a line
// ("./src/main.cpp"). It fails only if it could not look.
std::string arch_search_command(const std::vector<std::string_view>& extensions, std::string_view pattern);
// Whether arch_paths would list a file of this name (not the folder it is in).
bool arch_source(std::string_view path);

// Whether a folder of this name is passed over: what a build or a tool made,
// packages, and those whose names start with a dot.
bool arch_skips(const std::string& name);

struct ArchDep {
    std::string from, to;  // files, relative
    u32 line = 0;          // (from 1) where `from` says it
    std::string why;       // that line, trimmed: "#include \"regs.h\"", "import numpy", "u_core core(...)"
};
// Each file's dependencies on the others: an #include that names a file
// of the project (beside it, else the one whose path ends in it), a Python
// import of a module of the project, a MATLAB call of a function whose .m
// is the project's, a Verilog instance of a module another file defines.
std::vector<ArchDep> arch_deps(const std::vector<ArchFile>& files);

// What a file defines that another can name other than by its path.
struct ArchFacts {
    std::vector<std::string> modules;  // Verilog's
    std::string unit;                  // the C++ module it is a unit of
    bool exported = false;             // (its interface)
    bool operator==(const ArchFacts&) const = default;
};
ArchFacts arch_facts(const std::string& path, const std::string& text);

// One file's dependencies at a time, the project's files known (each added
// once, in the order of their paths): what arch_deps asks for each.
class ArchResolver {
public:
    void add(const std::string& path, const ArchFacts& facts);
    std::vector<ArchDep> deps(const std::string& path, const std::string& text) const;

private:
    struct PyPlace {
        std::string under, path;  // the folder the name starts in ("": the root)
    };
    std::string include(const std::string& from, const std::string& said, bool angled) const;
    std::string py_module(const std::string& from, const std::string& name, bool relative) const;
    std::string ends_in(const std::string& tail) const;
    std::string other(const std::string& from, const std::string& said) const;
    std::set<std::string> all_;
    std::map<std::string, std::vector<std::string>> by_name_, by_dir_;
    std::map<std::string, std::vector<PyPlace>> modules_;
    std::map<std::string, std::string> m_funcs_, hdl_mods_;  // a MATLAB function's, a Verilog module's file
    std::vector<CxxUnit> units_;
};
// A file's text with its comments blanked, its lines and columns as they were.
std::string arch_uncommented(const std::string& path, std::string_view text);

// ---- history

// `git log --name-only --format=@@%H` (newest first), as commits: each the
// files it changed (a commit of more than `widest` files, a sweeping
// rename or format, left out).
std::vector<std::vector<std::string>> arch_commits(std::string_view log, size_t widest = 40);

struct ArchCoupling {
    std::string other;
    u32 together = 0;  // commits that changed both
    u32 of = 0;        // commits that changed this one
};
// The files that change with `file`, most often first (at least `least`
// commits together, and in at least a third of the file's).
std::vector<ArchCoupling> arch_coupled(const std::vector<std::vector<std::string>>& commits, const std::string& file, u32 least = 3);
// Every pair that changes together so (a, b with a < b), most often first.
struct ArchPair {
    std::string a, b;
    u32 together = 0, of_a = 0, of_b = 0;
};
std::vector<ArchPair> arch_pairs(const std::vector<std::vector<std::string>>& commits, u32 least = 3);
// Commits that changed each file.
std::map<std::string, u32> arch_churn(const std::vector<std::vector<std::string>>& commits);

// ---- a dependency structure matrix

struct ArchDsm {
    std::vector<std::string> names;          // the modules (folders), in the order shown: what is depended on after what depends on it
    std::vector<std::vector<u32>> cells;     // cells[r][c]: r's dependencies on c
    std::vector<std::vector<ArchDep>> why;   // (r * n + c) the dependencies behind a cell
    std::vector<int> cycle;                  // each module's cycle (-1: in none): modules that depend on each other in a ring
};
// Modules: a file's folder `depth` levels down from the root ("src/hal" at
// depth 2), a file at the top in ".".
std::string arch_module(const std::string& path, int depth);
ArchDsm arch_dsm(const std::vector<ArchDep>& deps, int depth);

// ---- reflexion

struct ArchSketch {
    std::vector<std::string> boxes;                          // as declared or first named
    std::set<std::pair<std::string, std::string>> edges;     // the dependencies allowed
    std::vector<std::pair<std::string, std::string>> map;    // (glob, box), in order: the first that matches a file wins
};
// A Markdown file's sketch: its first ```mermaid flowchart (A --> B, A -->|text| B,
// A[Label]) and a ```map block of "glob -> Box" lines (** any folders, * any name).
bool arch_sketch(std::string_view markdown, ArchSketch* out, std::string* why);
bool arch_glob(std::string_view glob, std::string_view path);

struct ArchReflexion {
    std::set<std::pair<std::string, std::string>> convergent, absent;
    std::map<std::pair<std::string, std::string>, std::vector<ArchDep>> divergent;  // with what makes each
    std::vector<std::string> unmapped;  // files no glob maps (that depend or are depended on)
};
ArchReflexion arch_reflexion(const ArchSketch& s, const std::vector<ArchDep>& deps);
// The sketch drawn again with what the code does: each edge as it was,
// those the code has and the sketch has not in red, those the sketch has
// and the code has not dotted; as Mermaid.
std::string arch_reflexion_mermaid(const ArchSketch& s, const ArchReflexion& r);

// ---- Markdown's code references

struct ArchStale {
    u32 line = 0;  // (from 1) in the Markdown file
    std::string ref, why;
};
// The `backticked` references in a Markdown file that name nothing in the
// project: a path (with a / or a source's extension) that is not a file
// beside it or under the root, a name followed by () or with :: or a
// dotted module's that no source file mentions. `known`: every word the
// sources have.
std::vector<ArchStale> arch_stale_refs(std::string_view markdown, const std::string& md_dir, const std::string& root, const std::set<std::string>& known);
// Every word (a name) the files have.
std::set<std::string> arch_words(const std::vector<ArchFile>& files);

}  // namespace blit
