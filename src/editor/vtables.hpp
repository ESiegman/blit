#pragma once
// A C++ class's virtual tables, as its compiler laid them out: each word of
// them, with which function a call through it reaches, whose that is (the
// class's own, a base's it has taken over or left as it was), and the class
// that first gave it a place. Read from an object file (binfile.hpp) and its
// debug information, laid out as the Itanium C++ ABI has them (GCC's and
// clang's on every processor).
//
// A compiler only writes a table where the class's first function is, or an
// object of it is made. vtable_probe() is a source file that has it write
// one regardless.
#include <string>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"
#include "objcode.hpp"

namespace blit {

class DebugInfo;

struct VtableWord {
    enum Kind : u8 {
        kDistance,   // how far a virtual base is, or `this` from what a function of one wants
        kTop,        // how far the whole object's start is
        kType,       // its type information
        kOwn,        // one of the class's functions (whose place it is is not known: its bases are not described)
        kNew,        // a function the class gave its place
        kOverride,   // one of its own, in a base's place
        kInherited,  // a base's, as it was
        kPure,       // none yet
        kDeleted,
        kNothing,    // 0: a class never made on its own needs none
    } kind = kNothing;
    u64 at = 0;             // from the table's start
    i64 value = 0;          // kDistance, kTop
    u32 slot = 0;           // a function's number, as a call has it
    std::string name;       // the function ("ns::Circle::area() const"); kDistance: the virtual base ("": a function's)
    std::string first;      // the class that gave it its place
    std::string adjusts;    // what is done to `this` on the way ("": nothing)
    u32 line = 0;           // where it is declared
    std::string path;
    bool function() const { return kind >= kOwn; }
};
const char* vtable_word(VtableWord::Kind k);  // "own", "overrides"

// One table: the class's first, and one more for each base that has its own.
struct VtablePart {
    std::string base;  // whose ("": the class's own, shared with its first base)
    u64 offset = 0;    // where that is in an object of the class
    std::vector<VtableWord> words;
};

struct ClassVtables {
    std::string name;
    u64 size = 0;       // of all of them
    u64 pointers = 0;   // what else it takes to build one with virtual bases (its VTT; 0: none)
    u64 object = 0;     // an object of the class (0: not known)
    u32 vptrs = 0;      // the pointers to tables in it
    std::vector<VtablePart> parts;
};

// A source file that includes `file` and has the tables of `type` written.
std::string vtable_probe(std::string_view file, std::string_view type);
// The flags it is to be compiled with, beside the file's own; those
// `maybe_flags` are for the compilers that take them.
std::vector<std::string> vtable_flags();
std::vector<std::string> vtable_maybe_flags();

// The classes an object has tables of, by name.
std::vector<std::string> vtable_classes(const BinFile& f);
// Those of one (its name as the debug information has it); no parts when the
// object has none of it.
ClassVtables class_vtables(const BinFile& f, const DebugInfo* info, const std::string& name);

}  // namespace blit
