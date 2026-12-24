#pragma once
// C++ written out plainly: a file's own text with what the compiler makes of
// it in place of what the source leaves unsaid. A lambda becomes the class it
// is short for, a range-based for its iterators, and each implicit conversion
// and temporary object is written where it happens, so that the result is C++
// that compiles again.
//
// Three parts, so that no compiler is known but to its own reader:
//
//   - a CxxReader for each compiler (cxxexpandclang.cpp, cxxexpandgcc.cpp)
//     reads its dump into CxxFacts: what happens at which piece of the source,
//     and with which types. A new one is a new file that ends with
//     BLIT_CXX_READER(...);
//   - CxxExpansion writes the facts into the source's text (cxxexpand.cpp);
//   - what does not compile written out (a type that has no name where it is
//     needed, a private one) is taken back, from the compiler's own errors:
//     compile `text()`, give its errors to `retreat`, again until there are none.
#include <compare>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "syntaxtree.hpp"

namespace blit {

struct CxxSpan {
    u32 from = SourceCode::kNone, to = SourceCode::kNone;  // bytes of the source
    bool known() const { return from != SourceCode::kNone; }
    auto operator<=>(const CxxSpan&) const = default;
};
// A type as code would write it: by the name it has there (u32), and in full
// (unsigned int), for where that name is not known. Both empty: not known.
struct CxxType {
    std::string name, full;
    bool known() const { return !name.empty() || !full.empty(); }
};

// Where two pieces are the same one, `order` says which is around the other: the lower.
struct CxxFacts {
    // A value made into one of another type: static_cast<T>(x), T(x) for a
    // class made of it (T{x, y} of a list), x.operator T() by a class's own.
    enum class How : u8 { kCast, kConstruct, kOperator };
    struct Conversion {
        CxxSpan at;
        CxxType type;
        How how = How::kCast;
        u32 order = 0;
    };
    // c += x, worked out in another type than c's: c = T(U(c) + x).
    struct Compound {
        CxxSpan at, left, right;
        std::string op;       // "+"
        CxxType worked, type;  // what it is worked out in, and c's
        u32 order = 0;
    };
    // An object with no name, which has a destructor to run.
    enum class Life : u8 {
        kStatement,  // to the end of its statement, which can be written as a block with a name for it
        kExtended,   // as long as the reference declared with it: a variable before that
        kInPlace,    // to the end of its expression, but naming it before would change the order things happen in
    };
    struct Temporary {
        CxxSpan at;
        CxxType type;
        bool moved = false;  // it is used as T&&, not as T& or const T&
        Life life = Life::kInPlace;
        u32 order = 0;
    };
    // for (item : range). Its parts' text with % for the range's name.
    struct Loop {
        u32 at = 0;  // its `for`
        CxxType range, begin, end, item;
        std::string begins, ends;  // "%.begin()", "begin(%)", "%", "% + 3"
        CxxType converts;          // what *__begin is made into for the item (not known: nothing)
        How how = How::kCast;
    };
    struct Capture {
        std::string name;  // "this", for this and *this
        CxxType type;      // the member's, a reference where it is one
        bool ref = false;  // by reference (where the type is not known to say so)
    };
    struct Self {
        u32 at = 0;
        bool implied = false;  // x for this->x: `at` is x
    };
    struct Lambda {
        u32 at = 0;  // its [
        std::vector<Capture> captures;
        CxxType result;
        bool is_constexpr = false;
        CxxType pointer;          // it is made into a pointer to a function: that type
        std::vector<Self> self;   // the uses of `this` in its body, not those in a lambda inside it
        u32 order = 0;
    };
    std::vector<Conversion> conversions;
    std::vector<Compound> compounds;
    std::vector<Temporary> temporaries;
    std::vector<Loop> loops;
    std::vector<Lambda> lambdas;
    u32 dependent = 0;  // loops in templates, which are not known until they are used
    std::string note;   // what the reader could not tell, for the text's heading ("": nothing)
};

// A lambda's class, by where its [ is (both from 1).
std::string cxx_lambda_name(u32 line, u32 col);
// A type as a compiler prints it, as code is written: `const char *` as
// const char*, std::string by that name, no (anonymous namespace)::, a
// lambda's by its class. "" for one that has no name.
std::string cxx_type_text(std::string_view type);

class CxxExpansion {
public:
    // `name`: the file's; `by`: the compiler whose facts they are ("Clang").
    CxxExpansion(std::string name, std::string by, std::string source, CxxFacts facts);
    ~CxxExpansion();
    CxxExpansion(const CxxExpansion&) = delete;
    CxxExpansion& operator=(const CxxExpansion&) = delete;

    const std::string& text() const { return text_; }
    const std::vector<u32>& lines() const { return lines_; }  // for each of its lines, the source's (from 1; 0: none)
    // The places in text() that the compiler's errors named, line and column
    // from 1. What was written there is taken back (first its types' names,
    // then all of it), and the text made again. False: there is
    // nothing left to take back.
    bool retreat(const std::vector<std::pair<u32, u32>>& errors);
    void compiled(bool yes);  // for the heading: it did, or no compiler could be asked
    // "2 lambdas, 1 range loop, 14 conversions, 3 temporaries" ("": nothing was written out).
    std::string counts() const;
    u32 left() const { return left_; }  // how many were taken back

private:
    struct Source;
    struct Out;
    struct Writer;
    enum Kind : u8 { kLambda, kLoop, kConversion, kCompound, kTemporary };
    struct Thing {
        Kind kind = kLambda;
        u32 index = 0;
        auto operator<=>(const Thing&) const = default;
    };
    void make();
    void heading();
    std::string name_, by_;
    std::unique_ptr<const Source> source_;
    CxxFacts facts_;
    enum State : u8 { kNames, kFull, kUnnamed, kLeft };  // (with its types by name, in full, by `auto`; as it was in the source)
    std::map<Thing, u8> state_;
    std::vector<Thing> things_;  // those written
    std::string body_, text_;    // (without its heading, and with it)
    std::vector<u32> body_lines_, lines_;
    std::vector<u32> whose_;     // for each byte of body_, which of things_ it was written for, from 1 (0: none)
    std::vector<u32> place_;     // and its byte of the source
    u32 counts_[5] = {};
    u32 left_ = 0, rounds_ = 0;
    int compiled_ = -1;
};

// Whether naming the temporaries of an expression before it leaves the order
// things happen in as it was, for the readers: the expression's nodes, parents
// before their kids, the kids in order.
struct CxxStep {
    u32 parent = ~0u;
    u32 nth = 0;             // which of its parent's kids it is, from 0
    bool acts = false;       // it does something that could be noticed: a call, an assignment
    bool temporary = false;  // one that is to be named
    // How its kids are ordered: a call's first before the rest, the rest in
    // any order; all from left to right; the right before the left (=);
    // in any order; the first, and then perhaps another (&&, ?:, a lambda's body).
    enum Order : u8 { kCall, kLeftFirst, kRightFirst, kAny, kPerhaps } order = kAny;
};
bool cxx_can_name(const std::vector<CxxStep>& steps);

// ---------------------------------------------------------------- the compilers

struct CxxReader {
    std::string name;  // "Clang"
    std::string ir;    // the adapter whose compilers it asks (ir.hpp), by its id
    // A compile command (as IrAdapter::command takes) made into one that
    // writes the dump to its standard output, and into one that only says
    // every error of `file`, a text of the same command's file.
    std::vector<std::string> (*command)(std::vector<std::string> compile);
    std::vector<std::string> errors;  // its options for that
    CxxFacts (*read)(std::string_view output, std::string_view source, const SourceCode& code);  // (`source`: the file, as the command named it)
};
const std::vector<const CxxReader*>& cxx_readers();  // in the order of their BLIT_CXX_READER
// The command that checks a text: the file's (`path`, in full) with `file` in its place, compiled for its errors alone.
std::vector<std::string> cxx_check_command(const CxxReader& by, std::vector<std::string> compile, const std::string& path, const std::string& file);

// What that says: where in `file` each error is, by line and column (0, 0: in another file).
std::vector<std::pair<u32, u32>> cxx_error_places(std::string_view output, std::string_view file);

struct CxxReaderAdded {
    CxxReaderAdded(int order, CxxReader r);
};
#define BLIT_CXX_READER(name, order, ...)         \
    extern const CxxReaderAdded name##_cxx_reader; \
    const CxxReaderAdded name##_cxx_reader{order, __VA_ARGS__};

}  // namespace blit
