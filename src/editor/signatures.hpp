#pragma once
// The signatures of a C or C++ file's functions, declared or defined, read
// without a compiler or a language server: which declaration goes with which
// definition in the files given, what of the two no longer matches
// (parameters, return type, const and &, noexcept, templates, requires,
// constexpr, where a default argument is), and the edits that carry one
// side's signature to the other, or write the side that is missing. Text in, places and edits
// out: nothing here reads a file or changes one (appsigsync.cpp does).
//
// What cannot be told is left alone rather than guessed at: a macro that
// makes a function, a declarator that returns a pointer to a function, an
// overload that could go with more than one other.
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "refactorplan.hpp"

namespace blit {

// A stretch of the text (empty: there is none).
struct SigRange {
    u64 a = 0, b = 0;
    bool empty() const { return b <= a; }
    bool operator==(const SigRange&) const = default;
};

// A type (or a constraint, a noexcept) as words to compare: names of
// templates' parameters by their number, `int const` as `const int`,
// `struct Foo` as `Foo`, spaces and attributes gone.
using SigWords = std::vector<std::string>;

struct SigParam {
    SigRange all;    // from its first word to its last, its default with it
    SigRange decl;   // without the default
    SigRange name;   // (empty: it has none)
    SigRange value;  // the default's value, past the "="
    std::string called;  // its name
    SigWords type;
};

struct SigTemplate {
    SigRange all;     // "template <...>" and the requires after it
    SigRange inside;  // between the angle brackets
    std::vector<SigParam> params;
    SigRange needs;   // "requires ..."
    SigWords needs_words;
};

struct Signature {
    enum Holder : u8 { kConstexprNone, kConstexpr, kConsteval };
    bool defined = false;   // a definition (else a declaration)
    bool in_class = false;  // written inside its class
    bool own = false;       // the file's own: static, in a namespace with no name, main
    bool no_other = false;  // = default, = delete or = 0 where it is declared; a definition in its class: there is no other side
    bool plain = true;      // (false: a parameter that could not be read; never said to differ, nor carried)
    std::string scope;      // what it is a member of: "ns::Widget" ("" none)
    std::string name;       // "draw", "~Widget", "operator==", "f<int>"
    std::string around;     // the scope it is written in ("ns" for `void Widget::f() {}` in namespace ns)
    SigRange all;           // from its first word (template, a specifier) to its ";" or "}"
    u64 decl_at = 0;        // past its template headers: its first specifier
    std::vector<SigTemplate> outer;  // the class templates' headers of a member defined outside
    std::vector<std::string> outer_names;  // the class templates' parameters, as they are called here
    bool templated = false;
    SigTemplate own_template;
    SigRange constexpr_at;
    Holder constant = kConstexprNone;
    SigRange returns;       // before the name (empty: a constructor, a destructor, a conversion)
    SigRange trailing;      // after "->" (what it returns then)
    SigWords returns_words;
    SigRange named;         // the name, with what qualifies it ("Widget::draw")
    SigRange last_name;     // only its last part
    SigRange inside;        // between the parentheses
    std::vector<SigParam> params;
    SigRange quals;         // const, volatile, & and && after them
    std::string quals_text;
    SigRange noexcept_at;
    SigWords noexcept_words;
    SigRange needs;         // a requires after them
    SigWords needs_words;
    u64 tail = 0;           // where what follows the parameters ends (before "{", ";", ":", override, "=")
    SigRange body;          // from ":" or "{" to past "}" (a definition's)
    u64 brace = 0;          // its "{"
};

// A namespace or a class, where something can be written.
struct SigScope {
    bool is_class = false;
    std::string name;   // whole ("ns::Widget"); one with no name has "" for its part
    bool nameless = false;  // (it, or one around it, has no name)
    SigRange inside;    // between its braces
    std::vector<std::string> params;  // (a class template's)
};

// A name that only stands for another type (using, typedef).
struct SigAlias {
    std::string whole;  // ("Renderer::Result")
    SigWords to;
};

struct SigFile {
    std::vector<Signature> sigs;
    std::vector<SigScope> scopes;  // as they come (a namespace opened twice is there twice)
    std::set<std::string> types;   // the types declared, whole ("ns::Widget::Iter")
    std::multimap<std::string, SigAlias> aliases;  // those of a plain type, by their last name
    std::vector<std::string> used_spaces;     // using namespace X
    std::map<std::string, std::string> used_names;  // using a::b::X: X to a::b
    u64 end = 0;       // where something new goes at the end: before an include guard's #endif
};

SigFile sig_read(std::string_view text);

// A file, to pair and to edit.
struct SigSource {
    std::string path;
    std::string text;
    SigFile file;
};

// What does not match, as bits.
enum SigDiff : u32 {
    kSigParams = 1,
    kSigReturn = 2,
    kSigQuals = 4,
    kSigNoexcept = 8,
    kSigTemplate = 16,
    kSigRequires = 32,
    kSigConstexpr = 64,
    kSigDefault = 128,  // a default argument on the definition: it belongs on the declaration
};
std::string sig_diff_words(u32 diff, const Signature& sig);  // "parameters and const"

// Which signature: its file among those given, its place in it.
struct SigRef {
    size_t file = 0, sig = 0;
    bool operator==(const SigRef&) const = default;
    auto operator<=>(const SigRef&) const = default;
};
struct SigPair {
    SigRef decl, def;
    u32 diff = 0;      // SigDiff
    bool names = false;  // the parameters' names differ (which is allowed: never marked, but carried)
};
// The pairs in these files. An overload goes with the one it matches; of
// those left, with the one it is most like, when only one is.
std::vector<SigPair> sig_pairs(const std::vector<SigSource>& files);

// The names a file defines, or declares, that another file can hold the
// other side of (a hash of each, its class's name with it: to find the
// files worth reading whole).
std::vector<u64> sig_names(const SigFile& f, bool defined);

// The edits that make `to` match `from` (each a pair's side), by file: a
// default argument written on a definition moves to the declaration, one
// the declaration has stays; a parameter renamed is renamed in the body of
// a definition too. What could not be carried is said in `notes`.
struct SigEdits {
    std::map<size_t, std::vector<PlanEdit>> files;  // (by its place in the list of files; in order)
    std::vector<std::string> notes;
    bool empty() const { return files.empty(); }
};
SigEdits sig_carry(const std::vector<SigSource>& files, SigRef from, SigRef to);

// The missing side written: a definition with an empty body for a
// declaration, or the declaration of a definition, in file `into`, beside
// its neighbours' there. `why` says what stops it, when it gives nothing.
SigEdits sig_create(const std::vector<SigSource>& files, const std::vector<SigPair>& pairs, SigRef from, size_t into, std::string* why);
// Whether a declaration's definition has to be where it is declared (a template, constexpr).
bool sig_stays_in_header(const Signature& s);

// A signature in one line, as it is written: "void draw(int x) const".
std::string sig_line(std::string_view text, const Signature& s);

// The signature whose text has this byte in it (its body included), the
// innermost; else the nearest one that begins or ends on its line. ~0: none.
size_t sig_at(const SigFile& f, std::string_view text, u64 off);

// The words of a stretch of a file's text, comments, strings and
// preprocessor lines passed over.
struct SigToken {
    enum Kind : u8 { kName, kNumber, kString, kMark };
    u64 a = 0, b = 0;
    Kind kind = kMark;
};
std::vector<SigToken> sig_tokens(std::string_view text, SigRange in);
// Whether a word is C++'s own, which nothing can be called.
bool sig_keyword(std::string_view word);

// Whether two types (or constraints) are the same as far as can be told:
// `string` is `std::string`, and a name that only stands for another type
// (the files' own `using` and typedef) is that type.
bool sig_words_same(const SigWords& a, const SigWords& b, const std::vector<const SigFile*>& files);

// The endings of C's and C++'s headers and sources (".h", ".cpp"), the most
// usual first: what blit goes by wherever it tells the two apart.
std::span<const std::string_view> c_header_endings();
std::span<const std::string_view> c_source_endings();
// Whether a file of this name is C's or C++'s, and whether it is a header.
bool sig_file(std::string_view path);
bool sig_header(std::string_view path);

}  // namespace blit
