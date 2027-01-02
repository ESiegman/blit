#pragma once
// A project's own architecture rules, layers.toml: its layers, each the
// files it has and the layers it may use, what it shows to the others, what
// may never use what, and whether cycles are allowed. The rules are read,
// the project's dependencies (archmodel.hpp) held against them, and what
// breaks them told apart from what already did when a baseline was saved.
// And the project's modules, its layers or its folders, with their cycles,
// for its dependency structure matrix (Sangal et al., OOPSLA 2005) and its
// sketch.
// Pure: archlive.hpp keeps the dependencies, apparchrules.cpp shows it.
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "archcycles.hpp"
#include "archmodel.hpp"
#include "common.hpp"

namespace blit {

struct ArchLayer {
    std::string name;
    std::vector<std::string> files;   // globs, from the project's folder (Finder::glob)
    std::vector<std::string> uses;    // layers, if said; "*" is any
    bool uses_said = false;           // (not said: every layer after it in the file)
    std::vector<std::string> shows;   // `public`: the files of it the others may use, globs (none: all)
    u32 line = 0;
};
// [[forbid]] and [[allow]]: from and to are layers' names or globs;
// except, those of from it is not of.
struct ArchExcept {
    std::vector<std::string> from, to, except;
    std::string why;
    u32 line = 0;
};
struct ArchRules {
    std::vector<ArchLayer> layers;
    std::vector<ArchExcept> forbid, allow;
    std::vector<std::string> exclude;  // globs of files not looked at
    bool layer_cycles = false, file_cycles = false;  // (no_cycles: these are breaks)
    u8 severity = 1;                   // 1 an error, 2 a warning

    bool excluded(const std::string& path) const;  // a file, or a folder all of which is
};
struct ArchMistake {
    u32 line = 0;
    std::string why;
};
// False: it is no file of rules at all (another tool's layers.toml: it has
// neither a [[layer]] nor a [[forbid]], and could be read).
bool arch_rules_read(std::string_view text, ArchRules* out, std::vector<ArchMistake>* wrong);

struct ArchBreak {
    enum Kind : u8 { kLayer, kPrivate, kForbidden, kLayerCycle, kFileCycle };
    Kind kind = kLayer;
    ArchDep dep;          // the line that breaks it (a cycle's: one to cut)
    std::string from, to; // the layers ("" where a file is in none)
    std::string message;
    u32 rule = 0;         // the line of the rules it breaks (0: none of its own)
    bool known = false;   // the baseline has it
    std::string key;      // as the baseline writes it
};
struct ArchVerdict {
    std::vector<ArchBreak> breaks;      // by file and line
    std::vector<std::string> unlisted;  // files no layer has
    std::vector<std::string> mended;    // the baseline's lines that nothing breaks any more
    std::vector<u32> idle;              // the lines of [[allow]]s that no break needs
    ArchEdges edges;                    // between the layers, whatever the rules say, but for:
    std::vector<ArchDep> excepted;      // those an [[allow]] lets be: they close no cycle
    size_t fresh() const;               // the breaks the baseline has not
};
// Which layer each file is in: the first whose globs match (null: none).
const ArchLayer* arch_layer_of(const ArchRules& r, const std::string& path);
ArchVerdict arch_check(const ArchRules& r, const std::vector<std::string>& files, const std::vector<ArchDep>& deps, const std::set<std::string>& baseline);

// The baseline's file, and its lines read (comments and blank ones left out).
std::string arch_baseline_text(const ArchVerdict& v);
std::set<std::string> arch_baseline(std::string_view text);

// The folder depth whose modules the matrix and the first rules are of: a
// level deeper while the top has fewer than three folders.
int arch_depth(const std::vector<std::string>& files);
// A layers.toml to start from: a layer for each folder, using what it uses
// now, but for the fewest dependencies that make its cycles.
std::string arch_rules_start(const std::vector<std::string>& files, const std::vector<ArchDep>& deps);

// The cycles of a verdict's layers, or of the files, with what to cut: a
// dependency the rules forbid anyway costs a third of another.
std::vector<ArchCycle> arch_layer_cycles(const ArchVerdict& v);
std::vector<ArchCycle> arch_file_cycles(const std::vector<ArchDep>& deps, const ArchVerdict* v);

// The project's modules as its matrix, its sketch and the report of what to
// cut all take them: the layers of its rules, else (no rules, or none that
// name a layer) its folders.
struct ArchModules {
    std::string rules_path;      // "": there are no rules
    ArchRules rules;
    std::vector<ArchDep> deps;   // between the files that are not excluded
    std::vector<ArchDep> held;   // those of them no [[allow]] lets be: what cycles are of
    int depth = 1;               // the folders', with no layers
    ArchVerdict verdict;         // (its edges: between the modules, folders too)
    std::vector<ArchCycle> cycles;  // the modules'

    bool layers() const { return !rules.layers.empty(); }
    const char* word() const { return layers() ? "layers" : "folders"; }
    std::string of(const std::string& path) const;  // "": in no layer
    int cycle_of(const std::string& module) const;  // which of `cycles` it is in (-1: none)
};
ArchModules arch_modules(const ArchRules& rules, const std::vector<std::string>& files, const std::vector<ArchDep>& deps, const std::set<std::string>& baseline = {});

// A dependency structure matrix.
struct ArchDsm {
    std::vector<std::string> names;          // the modules in the order shown: what is depended on before what depends on it
    std::vector<std::vector<u32>> cells;     // cells[r][c]: r's dependencies on c
    std::vector<std::vector<ArchDep>> why;   // (r * n + c) the dependencies behind a cell
    std::vector<int> cycle;                  // which of the modules' cycles each is in (-1: none)
    std::vector<bool> excepted;              // (r * n + c) an [[allow]] lets all of them be
};
ArchDsm arch_dsm(const ArchModules& m);

// The sketch layers.toml is: its layers, and the arrows their `uses` allow.
ArchSketch arch_rules_sketch(const ArchRules& r);
// The code held against it: an arrow is red for what breaks the rules between
// two layers, a [[forbid]]'s and a layer's own files too.
ArchReflexion arch_rules_reflexion(const ArchModules& m, const ArchSketch& s);

}  // namespace blit
