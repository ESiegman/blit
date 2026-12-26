#pragma once
// C and C++ text read and written for the build and the code insight
// (appclang.cpp, apppanel.cpp, buildscan.cpp): nothing here runs a program
// or knows about windows, so each piece is tested on its own
// (tests/cxxtext_test.cpp).
//
//   - a compiler's messages made easier to read: the standard library's
//     types by the names they are written with (std::string for
//     std::__cxx11::basic_string<char, std::char_traits<char>,
//     std::allocator<char> >), and an overload's candidates as rows;
//   - the fixes a compiler writes out (-fdiagnostics-parseable-fixits);
//   - a compile command made into one that only compiles (no object, no
//     dependency file), and into a header's (as clangd makes one);
//   - #include lines, and the folders a command searches;
//   - macros: the definitions -dM prints, a call at a place, one step of
//     expansion;
//   - Clang's record layouts (-fdump-record-layouts), with the holes;
//   - CMake: CMakeCache.txt, generator expressions, a source added to a
//     target's call in CMakeLists.txt;
//   - ccache's and sccache's statistics; nm's symbols; ld's undefined
//     references.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit::json {
class Value;
}

namespace blit {

// ---------------------------------------------------------------- messages

// The standard library's types as code writes them: the inline namespaces
// (libstdc++'s __cxx11, libc++'s __1) left out, the template arguments that
// are the defaults (std::allocator<T>, std::char_traits<C>, std::less<K>,
// std::hash<K>, std::equal_to<K>, std::default_delete<T>) dropped, and
// basic_string<char> and the streams by their own names.
std::string short_type_names(std::string_view text);
// A function's name as a debugger or a profiler lists it, whole: its types as
// above, and no "[abi:ne200100]" either, which only says how its library was
// built ("std::__1::vector<geo::Point, std::__1::allocator<geo::Point>>::
// operator[][abi:ne200100]" is "std::vector<geo::Point>::operator[]").
std::string short_symbol_name(std::string_view name);
std::string without_abi_tags(std::string_view name);  // (that alone)

// A note that is template instantiation context: "required from here",
// "In instantiation of ...", Clang's "in instantiation of ... requested here".
bool instantiation_note(std::string_view message);

// An overload's candidates, from its problem's notes: GCC's "candidate:
// 'void f(int)'" and the notes under it saying why not, Clang's "candidate
// function not viable: ..." (whose signature is its source line: `line_at`
// gives a file's line, from 1, or "").
struct OverloadCandidate {
    std::string signature, path;
    u32 line = 0, col = 0;
    std::string why;
};
std::vector<OverloadCandidate> overload_candidates(const std::vector<BuildNote>& notes, const std::function<std::string(const std::string&, u32)>& line_at = {});

// `fix-it:"path":{l0:c0-l1:c1}:"text"` (the text in C's escapes). False:
// not one.
bool parse_fixit(std::string_view line, BuildFix* out);

// ---------------------------------------------------------------- commands

// The words of a compile_commands.json entry's command: its "arguments", else
// its "command" as a shell splits it (as Windows does, for a folder there).
std::vector<std::string> db_entry_words(const json::Value& entry);
// How many of a command's words, from words[i], only say what the compile
// writes beside its object: 1 or 2 for an option of its dependencies (-MD,
// "-MF x"), 0 for any other word.
u32 dependency_option(const std::vector<std::string>& words, size_t i);
// The same for all that it writes and how: its object too (-o), what it makes
// of the source (-c, -S, -E), and its messages' colors.
u32 output_option(const std::vector<std::string>& words, size_t i);
// A command's words without those.
std::vector<std::string> without_outputs(const std::vector<std::string>& words);
// A compile command's words made into one that compiles the file and keeps
// nothing: its object to /dev/null, no dependency file, `extra` added
// (the problems' fixes written out, a define set).
std::vector<std::string> compile_only_command(std::vector<std::string> words, const std::vector<std::string>& extra = {});
// A command with more flags: at its end, where they win over its own and
// come between no option and its value (the file need not be the last word:
// Make's "-c a.c -o a.o"), or before a "--", after which all are files.
std::vector<std::string> with_flags(std::vector<std::string> words, const std::vector<std::string>& flags);
// A source's command made into a header's, as clangd makes one for a header
// from a file that includes it: the header in the source's place, read as
// a header of its language, nothing written.
std::vector<std::string> header_command(std::vector<std::string> words, const std::string& source, const std::string& header);
// The folders a command searches for #include "..." and <...>, in order
// (-iquote, -I, -isystem, -idirafter; relative ones from `dir`).
std::vector<std::string> include_dirs(const std::vector<std::string>& words, const std::string& dir);
// A command as a shell line, each word quoted where it needs to be.
std::string command_line(const std::vector<std::string>& words);

// ---------------------------------------------------------------- includes

// A line of C, C++, Verilog or VHDL with its /* ... */ comments made blanks,
// as long as it was. `inside`: whether it starts in one, then whether the
// next line does. One written in quotes or after // starts none (vhdl: --
// for //, and no backslash takes the character after it).
void blank_block_comments(std::string* line, bool* inside, bool vhdl = false);

struct IncludeLine {
    std::string name;    // as written between the quotes or brackets
    bool angled = false;
    u32 line = 0;        // from 0
};
std::vector<IncludeLine> include_lines(std::string_view text);

// ---------------------------------------------------------------- macros

struct MacroDef {
    std::string name;
    bool function = false, variadic = false;
    std::vector<std::string> params;
    std::string body;
};
// "#define NAME(a, b) body" lines (as -dM prints them, or a file's own).
std::map<std::string, MacroDef> read_defines(std::string_view text);
// The call of a macro at byte `at` (on its name): its name, and the bytes
// it takes (with its arguments, for a function-like one). False: no
// identifier there.
bool macro_call_at(std::string_view text, size_t at, std::string* name, size_t* begin, size_t* end);
// One step: each macro named in `text` (not one being expanded) replaced
// by its body with its arguments put in (# and ## done), its result not
// looked at again. *changed: whether any was.
std::string expand_once(std::string_view text, const std::map<std::string, MacroDef>& defs, bool* changed);

// ---------------------------------------------------------------- layouts

// A record as Clang lays it out (-Xclang -fdump-record-layouts): each
// field's offset and size (a bit-field's bits), and the holes between them.
struct LayoutRow {
    u64 offset = 0, size = 0;  // bytes (a bit-field: the byte it starts in, size 0)
    u32 depth = 0;             // 0 the record's own fields, 1 a member's, ...
    std::string type, name;
    i32 bit_from = -1, bit_to = -1;  // a bit-field's bits in its byte (-1: not one)
    bool padding = false;      // a hole: no field, `size` bytes
    bool base = false;         // a base class, or the vtable's pointer
};
struct RecordLayout {
    std::string kind, name;    // "struct", "S"
    u64 size = 0, align = 0, dsize = 0;  // (dsize: its size without the padding at its end, which a derived class may use)
    std::vector<LayoutRow> rows;  // in order, the holes among them (and at the end)
    u64 padding() const;       // bytes of holes at depth 0
};
std::vector<RecordLayout> read_record_layouts(std::string_view dump);
// The record whose body byte `at` is in: its name, as the struct, class or
// union before the brace not yet closed gives it ("" none).
std::string enclosing_record(std::string_view text, size_t at);

// ---------------------------------------------------------------- CMake

struct CacheEntry {
    std::string name, type, value, help;
    bool advanced = false, internal = false;
};
std::vector<CacheEntry> read_cmake_cache(std::string_view text);
// A cache's text with one entry's value changed (false: no such entry).
bool cmake_cache_set(std::string* text, std::string_view name, std::string_view value);

// A generator expression worked out where it can be: $<CONFIG>,
// $<CONFIG:cfgs>, $<BOOL:x>, $<IF:c,a,b>, $<AND:...>, $<OR:...>,
// $<NOT:x>, $<STREQUAL:a,b>, $<EQUAL:a,b>, $<0:..>, $<1:..>,
// $<TARGET_PROPERTY:tgt,prop> (through `property`), $<PLATFORM_ID>,
// $<COMPILE_LANGUAGE:..>, $<LOWER_CASE:..>, $<UPPER_CASE:..>, $<COMMA>,
// $<SEMICOLON>, $<ANGLE-R>. One it cannot is left as it is, and *complete
// says so.
struct GenexContext {
    std::string config, platform, language;
    std::function<std::optional<std::string>(std::string_view target, std::string_view prop)> property;
};
std::string eval_genex(std::string_view expr, const GenexContext& c, bool* complete);
// ${NAME} in a CMakeLists.txt line, where `at` is: the variable's name ("" none).
std::string cmake_variable_at(std::string_view line, size_t at);

// The targets sources can be added to at the end of a CMakeLists.txt, as it
// names them ("app", "${CMAKE_PROJECT_NAME}", ESP-IDF's
// "${COMPONENT_LIB}"): what add_executable, then add_library and
// target_sources name, not what a function or a loop makes.
std::vector<std::string> cmake_targets(std::string_view text);
// The first program a CMakeLists.txt makes, by its name as built: the
// variables in it (${PROJECT_NAME}, one set() there) put in, one whose name
// is not known there passed over ("" none). *project: the project's name.
std::string cmake_program(std::string_view text, std::string* project = nullptr);

// A source file added to a target's call in CMakeLists.txt: the
// add_executable or add_library that makes it (or a target_sources of it),
// `rel` (as the file names it) put after its last source, on a line of its
// own where they are one to a line. False with *why: no such call.
bool cmake_add_source(std::string* text, std::string_view target, std::string_view rel, std::string* why);

// ---------------------------------------------------------------- tools' output

// ccache's (-s, --print-stats) or sccache's (--show-stats) counts.
struct CompilerCacheStats {
    bool known = false;
    u64 hits = 0, misses = 0;
};
CompilerCacheStats read_cache_stats(std::string_view text);

// The symbols nm -C defines (not U, not w): name, kind letter, and size
// (with -S, else 0).
struct NmSymbol {
    std::string file;  // nm -A's: the file (an archive's "lib.a:member.o"), "" without it
    std::string name;
    char kind = 0;
    u64 size = 0;
};
std::vector<NmSymbol> read_nm_defined(std::string_view text);
// The symbol an undefined-reference message names ("undefined reference to
// `f(int)'", Apple's "_f", lld's "undefined symbol: f(int)"); "" none.
std::string undefined_symbol(std::string_view message);

}  // namespace blit
