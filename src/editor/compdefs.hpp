#pragma once
// Compiler definition files: what a compiler's own generators read, as
// LLVM's TableGen (.td) and GCC's machine descriptions (.md). Their
// definitions, found by name across the files that include one another; the
// names each comes to in the code generated from it, that code found in the
// project's builds and followed back; and what an entry expands to. Nothing
// here knows a compiler: each kind of file is a DefFormat (compdefs_tablegen.cpp,
// compdefs_gccmd.cpp; def_formats lists them), and another is another of them.
#include <map>
#include <memory>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct CompilerDef {
    std::string kind;     // as the file has it: "def", "defm", "define_insn"
    std::string name;     // as written: "ADDI", "add<mode>3" ("": it has none)
    std::string pattern;  // its name as a pattern: kHole for a part only the generator knows, kOwner for the name of what uses the group it is in
    std::string inside;   // the group (a multiclass) it is in, or the class whose field it is
    std::vector<std::string> bases;  // what it is made from: classes, groups
    std::vector<std::pair<std::string, std::string>> values;  // an iterator's (value, "") or an attribute's (value, what it is there)
    bool group = false;   // a group of others (a multiclass): what uses it makes them
    bool part = false;    // a part of another (a field, an argument): found by name, but not listed
    u64 start = 0, end = 0, name_at = 0;  // bytes
    u32 line = 0, last = 0;               // its lines, from 0
};
inline constexpr char kHole = '\x01', kOwner = '\x02';

struct DefFile {
    std::string path, text;
    std::vector<CompilerDef> defs;      // in order
    std::vector<std::string> includes;  // as written
};

// The files that go with one: those beside it, and what they include.
struct DefIndex {
    struct Ref {
        u32 file = 0, def = 0;
        auto operator<=>(const Ref&) const = default;
    };
    std::vector<DefFile> files;
    std::vector<std::string> include_dirs;  // the folders includes were found in
    std::map<std::string, std::vector<Ref>, std::less<>> by_name;
    std::map<std::string, std::vector<Ref>, std::less<>> by_group;  // a group's definitions, by its name
    std::map<std::string, std::vector<Ref>, std::less<>> by_base;   // what is made from a name

    const CompilerDef& at(Ref r) const { return files[r.file].defs[r.def]; }
    void done();  // (once its files are read: the three tables)
    // The definition a line of a file is in (the innermost; null: none).
    const CompilerDef* around(std::string_view path, u32 line) const;
};

// What to look for in generated code: names (some with holes), and the
// definition's own place, which a generator may write beside what it made.
struct GeneratedAsk {
    std::set<std::string, std::less<>> names;
    std::vector<std::string> patterns;  // with kHole in them
    std::string path;                   // the definition's file
    u32 line = 0, last = 0;             // its lines, from 0
};
struct GeneratedHit {
    std::string path;
    u32 line = 0, col = 0, len = 0;  // from 0
    std::string text;                // the line, trimmed and cut short
    bool placed = false;             // the generator says it is from the definition's lines (not found by name alone)
};
// A place a generator wrote in its output ("../../gcc/config/riscv/riscv.md:512").
struct DefPlace {
    std::string path;  // as written
    u32 line = 0;      // from 0
    size_t at = 0;     // where in the text
};

// A generator run to print what it makes of its input, and its output read
// a line at a time (it can be hundreds of megabytes).
struct DefTool {
    std::vector<std::string> names;                           // the program, best first
    std::string install;                                      // what to install for it, in words
    std::vector<std::string> (*args)(const std::string& root, const std::vector<std::string>& include_dirs);
};
// Keeps what belongs to one definition of the tool's output.
class DefRecords {
public:
    virtual ~DefRecords() = default;
    virtual void line(std::string_view text) = 0;
    // The records kept, as text the format's own colours read; how many
    // there were (more than were kept, past `most`).
    virtual std::string text() = 0;
    size_t count = 0;
};

struct DefFormat {
    std::string_view name;      // "TableGen"
    std::string_view language;  // its files' (syntax.hpp)
    std::string_view ending;    // ".td"
    std::string_view comment;   // how a line of comment starts
    // One file read: its definitions and what it includes.
    void (*read)(DefFile* f) = nullptr;
    // The names a definition comes to, at most `most` (kHole where the
    // generator alone knows a part). None: nothing is generated under a name.
    std::vector<std::string> (*made)(const DefIndex& x, DefIndex::Ref r, size_t most) = nullptr;
    // A name as it stands in generated code: before it, "" first
    // ("gen_" of GCC's gen_addsi3); and what before a name says it is
    // another's ("ISD::").
    std::vector<std::string_view> prefixes, not_after;
    // Where includes are looked for besides the file's own folder: these, in
    // each folder above it; and files that go with every one, from its folder.
    std::vector<std::string_view> include_in, always;
    // Generated files: how they are named, what their first lines say, and
    // whether a place is written above what it is of (else on its line).
    std::vector<std::string_view> generated;
    std::string_view mark;
    bool place_above = false;
    // Whether a folder is a build of the project a definition file is in,
    // and, back again, the definition file a generated one was made from
    // ("": not known), or one beside it.
    bool (*build_of)(const std::string& dir, const std::string& source) = nullptr;
    std::string (*source_of)(const std::string& generated, std::string_view text) = nullptr;
    // What an entry expands to: worked out here (*count: how many copies)...
    std::string (*expand)(const DefIndex& x, DefIndex::Ref r, size_t most, size_t* count) = nullptr;
    // ...or by its generator.
    const DefTool* tool = nullptr;
    std::unique_ptr<DefRecords> (*records)(const DefIndex& x, DefIndex::Ref r, size_t most) = nullptr;
};

std::span<const DefFormat* const> def_formats();
const DefFormat* def_format_of(std::string_view language);
extern const DefFormat kTableGenFormat, kGccMdFormat;

// The files that go with `path` read: its folder's, what they include, and
// what goes with each (`open`: text of files open and changed, by path).
DefIndex def_index(const DefFormat& f, const std::string& path, const std::map<std::string, std::string>& open, const std::vector<std::string>& include_dirs, std::stop_token stop = {});
// Definitions by a name in a definition file or in generated code: those so
// named; else those that come to it; else (unless `sure`) those that may.
std::vector<DefIndex::Ref> def_find(const DefFormat& f, const DefIndex& x, std::string_view name, bool sure = false);
// The name at a place in a line, as the format's files have names ("" for none).
std::string def_word(std::string_view line, size_t col);
// A definition in a few words: "defm VADD_V", "define_split (line 12)".
std::string def_title(const CompilerDef& d);
// The files that take in `path`, itself last: the likeliest to be given to
// the generator first (the one named as its folder; one nothing includes).
std::string def_root(const DefIndex& x, const std::string& path);

// The builds of the project `path` is in: `given` (the settings'), and the
// folders beside it and above it that are builds of it.
std::vector<std::string> def_builds(const DefFormat& f, const std::string& path, const std::vector<std::string>& given);
// The generated files of a build (under it), those for the definition's own part of
// the project first; how many those are.
std::vector<std::string> def_generated(const DefFormat& f, const std::string& build, const std::string& path, size_t* own);
// Whether a file is one of the format's generated ones, by its name and its text's start.
const DefFormat* def_generated_by(std::string_view path, std::string_view text);

GeneratedAsk generated_ask(const DefFormat& f, const DefIndex& x, DefIndex::Ref r);
// One generated file's lines that are from it, at most `most` more.
void generated_scan(const DefFormat& f, const GeneratedAsk& ask, const std::string& path, std::string_view text, size_t most, std::vector<GeneratedHit>* out);
// Every place written in some generated text, in order.
std::vector<DefPlace> generated_places(const DefFormat& f, std::string_view text);
// Whether a place written in `from` (a generated file's path, or "") names `path`.
bool def_same_file(std::string_view written, const std::string& from, const std::string& path);
// A name in generated code without what the generator puts before it.
std::string_view generated_name(const DefFormat& f, std::string_view word);

// A path made whole and plain, links and ".." followed where it is there.
std::string def_real(const std::string& path);
// The tool found: in a build of the project's, on the PATH (or a versioned
// one there, the newest), else where Homebrew and Debian put LLVM's.
std::string def_tool_find(const DefTool& t, const std::vector<std::string>& builds);
// It run, each line it prints given to `into`; false, and why.
bool def_tool_run(const std::vector<std::string>& argv, const std::string& cwd, DefRecords* into, std::string* why, std::stop_token stop = {});
// Whether a name with holes fits another.
bool def_fits(std::string_view pattern, std::string_view name);

}  // namespace blit
