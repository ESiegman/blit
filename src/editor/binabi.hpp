#pragma once
// Two builds of a library compared as the programs built against it see
// them (its ABI): the functions, variables and types that came, went or
// changed, whether each breaks a program already built, and where in the
// source it is. The comparison is a checker's: libabigail
// (binabigail.cpp) or abi-compliance-checker (binabicc.cpp), each a row of
// abi_checkers(), and what they say is read into one report, so that the
// inspector's ABI tab (binabitab.cpp) and the Problems list know neither.
//
// Both work the same way: a file is written down (its "dump": its functions
// and types with their sources, from its debug information), and two dumps
// are compared. A new checker is a row that says how each is run and reads
// what it wrote; the readers are pure, text in and the report out.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

class AddrSource;
struct BinFile;

// What a change does to a program built against the older build: it breaks,
// it breaks some (one that makes the struct itself, one that reads the
// value it did not expect), or it goes on as before.
enum class AbiVerdict : u8 { kBreaks, kMayBreak, kHarmless };
const char* abi_verdict_name(AbiVerdict v);  // "Breaks"

struct AbiPlace {
    std::string file;  // ("": not known; a bare name until abi_check finds where it is)
    u32 line = 0;
};

struct AbiChange {
    enum What : u8 { kFunction, kVariable, kType } what = kFunction;
    enum How : u8 { kRemoved, kChanged, kAdded } how = kChanged;
    AbiVerdict verdict = AbiVerdict::kMayBreak;
    std::string name;    // "int scale(int)", "struct Point"
    std::string symbol;  // the linker's name (a type's: ""; a report may leave it out, abi_check finds it)
    std::vector<std::string> details;  // what changed in it, a line each
    std::vector<std::string> users;    // a type's: the functions that take or give it
    AbiPlace was, now;                 // in the older build's source, in the newer's
};

struct AbiReport {
    std::string checker;             // "libabigail"
    std::vector<AbiChange> changes;  // the worst first, then by kind and name
    std::vector<std::string> notes;  // of the whole library, a line each
    size_t count(AbiVerdict v) const;
};

// Where a build's functions, variables and types are written, as its dump
// says: by the linker's name, and a type's by its name ("geo::Box").
struct AbiPlaces {
    std::unordered_map<std::string, AbiPlace> symbols, types;
    const AbiPlace* of(const AbiChange& c) const;  // (null: it does not say)
    // The linker's name of a function or variable a report has by the name a
    // person writes, "int geo::use(Box&)", with the place it says (of the
    // same name more than one: the one written there). "": not told apart.
    std::string symbol_of(const std::string& name, const AbiPlace& at) const;

private:
    mutable std::unordered_multimap<std::string, const std::string*> named_;  // (made when first asked)
};

struct AbiChecker {
    const char* name;
    std::vector<const char*> programs;  // what it runs, on the PATH
    const char* install;                // how to have them, in words
    bool wants_debug;                   // it reads nothing of a file without debug information
    // A file written down as `out`; two of those compared, the report
    // written as `out` or (says) printed. (In a folder of their own.)
    std::vector<std::string> (*dump)(const std::string& file, const std::string& out);
    std::vector<std::string> (*compare)(const std::string& was, const std::string& now, const std::string& out);
    bool says;
    bool (*worked)(int status);  // the comparison's exit status: it was made
    bool (*read)(std::string_view report, AbiReport* out, std::string* why);
    void (*places)(std::string_view dump, AbiPlaces* out);
};
// Every checker, in the order they are tried.
const std::vector<AbiChecker>& abi_checkers();
// The first of its programs that is not on the PATH ("": it can be run).
std::string abi_missing(const AbiChecker& c);
// Whether a file has what they compare: an ELF library, object or program (a
// plugin is built against the program that loads it, an image against the
// firmware whose functions it calls). An archive's members have no file to
// give them; no checker reads a Mach-O.
bool abi_reads(const BinFile& f);

// One of the two builds.
struct AbiSide {
    std::string path, name;  // the file, and what it is called ("libshape.so at v1.0")
    std::shared_ptr<const BinFile> file;
    std::string root;        // the folder its sources are looked for in
    std::vector<std::string> built_in = {};  // folders its debug information may name that `root` has as they were: a place in one is that file of root's
};
// The comparison made, on a worker, its files in a folder of its own in
// `dir`. Null, and why, when it could not be.
std::shared_ptr<const AbiReport> abi_check(const AbiChecker& c, const AbiSide& was, const AbiSide& now, const std::string& dir, std::stop_token stop, std::string* why);

// "5 break, 2 may break, 3 harmless" ("no difference").
std::string abi_summary(const AbiReport& r);
// The report's breaks as Problems, each at its line: an error for what
// breaks, a warning for what may. (Something removed: where the older
// build's source had it.) `older`: what that build is called.
std::vector<BuildProblem> abi_problems(const AbiReport& r, const std::string& older);

// ---- For the checkers' readers (binabi.cpp).

// "'int x' offset changed from 0 to 64 (in bits)" said in bytes, where both are whole ones.
std::string abi_in_bytes(std::string_view line);
// A type's name without the word before it ("struct geo::Box": "geo::Box").
std::string_view abi_bare_type(std::string_view name);
void abi_sort(AbiReport* r);
// A type's changes and those it was given elsewhere as one, the worst verdict kept.
AbiChange& abi_change_of(AbiReport* r, AbiChange::What what, const std::string& name, const std::string& symbol);

AbiChecker abi_libabigail();
AbiChecker abi_compliance_checker();

// ---- An earlier commit's build (binabicommit.cpp).

// How a commit is built beside the project, to be compared with: in a clone
// of the repository that borrows its objects (the project's own files,
// branches and index are not touched), kept so that the next one builds
// only what differs.
struct AbiCommitBuild {
    std::string top, copy;   // the repository, and its clone
    std::string command;     // what builds it, run in `run_in`, as it is first proposed ("": not known)
    std::string run_in;      // in the clone
    std::string file;        // what it makes: the clone's own of the file compared
    std::string cache, cache_text;  // a CMake cache put in place first: this build's own, for the clone ("": none)
};
// For a file built from `root`, a folder of the repository `top`. `task`:
// the project's build command and `task_dir` its folder, where the file's
// own build folder does not say how it was built.
AbiCommitBuild abi_commit_build(const std::string& top, const std::string& root, const std::string& file, const std::string& task, const std::string& task_dir, const std::string& cache_dir);
// The script that checks a commit out and builds it with `command`.
// (`cache_from`: where cache_text was written.)
std::string abi_commit_script(const AbiCommitBuild& b, const std::string& hash, const std::string& command, const std::string& cache_from);

}  // namespace blit
