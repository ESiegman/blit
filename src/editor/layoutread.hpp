#pragma once
// A struct in a project's C and C++ text, and the code that goes through
// arrays of it, read without a compiler: where each field is declared, the
// loops that take the struct's elements one after another (and which fields
// of them each touches, in it and in the functions it gives them to), and
// every place that would have to change if the struct were laid out in
// another way (layoutedit.hpp makes those edits).
//
// What an array of it is, here: a std::vector, std::array or span of it, a
// C array, a pointer that is indexed or stepped, a name for one of those. An
// array of pointers to it is gone through in no order. Not followed: a
// function called through a pointer, a macro's body.
//
// Pure: texts in, places out.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "layoutplan.hpp"
#include "signatures.hpp"

namespace blit {

struct LayoutSource {
    std::string path, text;
};

// ---------------------------------------------------------------- the struct

// `const char *name[4] = {}` in "const char *name[4] = {}, n;": what is
// before and after its name.
struct LayoutDeclarator {
    std::string name, before, after;
    std::string value;   // what it begins as, with its "=" ("": nothing)
};
struct LayoutDecl {      // one field (or a run of bit fields)
    SigRange code;       // from its first word to past its ";"
    SigRange lines;      // with the comments that go with it, whole lines (empty: it shares a line)
    std::string type;    // before the first name: "const char"
    std::vector<LayoutDeclarator> names;
    u32 statement = 0;   // which declaration it is of: `float x, y;` has two fields
    bool bits = false, nameless = false;
    u32 part = 0;
};
struct LayoutText {      // the struct as it is written
    size_t file = ~size_t{0};
    std::string name;    // its last word
    std::vector<std::string> names;  // and what else it is called (typedef)
    u32 line = 0;        // of its name, from 1
    SigRange body;       // between its braces
    u64 end = 0;         // past its ";"
    std::string indent;
    bool c = false;      // only C calls it: `struct S` where C++ says S
    bool templated = false, conditional = false;  // (an #if among its fields)
    bool constructed = false, hidden = false, derived = false, locked = false;  // it has constructors; fields that are private; a base; const fields or references
    std::vector<LayoutDecl> decls;
};

// The struct at a byte of a file's text: the one whose name is there (one
// declared in another of the files too), else the one the place is in. The
// files are looked through in order. `why`: what stops it.
bool layout_text(const std::vector<LayoutSource>& files, size_t front, u64 at, LayoutText* out, std::string* why);

// ---------------------------------------------------------------- the code

// How an array of it is declared.
struct LayoutArray {
    enum Kind : u8 { kVector, kFixed, kPointer, kOther, kPointers } kind = kOther;
    std::string name, holder;  // the class it is a member of ("": none)
    size_t file = 0;
    SigRange type;             // kFixed: from the type to past "]"
    SigRange type_word;        // kFixed: the type alone ("struct S", "S")
    SigRange count;            // kFixed: between the brackets
    SigRange value;            // what it begins as, with its "=" (empty: nothing)
    bool alone = false;        // it is all its declaration declares
    bool plain = true;         // it is that type, or a reference to it, and no more
    bool local = false, parameter = false, away = false;  // (away: extern)
};

// A place where the code uses one of those arrays, or an element it took out of one.
struct LayoutUse {
    enum What : u8 {
        kField,    // ps[i].x
        kElement,  // ps[i], all of it
        kAssigned, // ps[i] = value;
        kCall,     // ps.size()
        kWhole,    // ps
        kOther     // &ps[i], ps[i].update(), ps.begin()
    } what = kOther;
    size_t file = 0;
    size_t array = ~size_t{0};  // of LayoutCode::arrays
    size_t taken = ~size_t{0};  // of LayoutCode::taken: the element is p's
    SigRange all;               // "world.ps[i].x"
    SigRange of;                // "world.ps"
    SigRange index;             // "i" (empty: front(), back(), or none)
    std::string method;         // "size", "back", "at"
    size_t field = 0;           // the declaration's place in the struct
    std::string name;           // the field's name
    SigRange value;             // kAssigned's
    bool written = false;
};
// `for (S& p : ps)`, `S& p = ps[i];`
struct LayoutTaken {
    size_t file = 0, array = ~size_t{0};
    std::string name;
    bool loop = false;
    bool copy = false;          // by value: p is its own
    bool constant = false;
    bool pointer = false;       // S* p = &ps[i];
    SigRange header;            // between the for's parentheses; else the whole statement
    SigRange of, index;
    std::string free_index;     // a name nothing in the function has (a loop's)
    std::string why;            // it cannot be written as an index ("": it can)
};
// `S{1, 2}`, `S p = {.x = 1}`: values by their places.
struct LayoutInit {
    size_t file = 0;
    SigRange braces;
    std::vector<SigRange> values;    // (a designated one's whole: ".x = 1")
    std::vector<std::string> names;  // (theirs; "": by place)
};
struct LayoutPlace {
    size_t file = 0;
    u64 at = 0;
    std::string why;
};
struct LayoutVector {   // "std::vector<S>", wherever it is written
    size_t file = 0;
    SigRange at;
    std::string why;    // what of it is not followed ("": nothing)
};

struct LayoutCode {
    std::vector<LayoutLoop> loops;   // (used, written: places in LayoutText::decls)
    std::vector<LayoutArray> arrays;
    std::vector<LayoutUse> uses;
    std::vector<LayoutTaken> taken;
    std::vector<LayoutInit> inits;
    std::vector<LayoutVector> vectors;
    std::vector<LayoutPlace> order;  // code that depends on the fields' order and is not followed
    std::vector<LayoutPlace> bytes;  // code that takes the struct as bytes (a file, a socket, a cast)
    std::vector<LayoutPlace> others; // another struct of the same name
};
LayoutCode layout_code(const std::vector<LayoutSource>& files, const LayoutText& s);

u32 layout_line_of(std::string_view text, u64 at);  // from 1

}  // namespace blit
