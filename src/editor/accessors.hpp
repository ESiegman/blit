#pragma once
// Getters and setters for a C++ class's fields, read and written without a
// compiler: which fields the class at a place has, which of them lack
// one, what each would be called (as the class names its functions) and
// take, and the text that adds those chosen among its public functions.
// Text in, an edit out: nothing here reads a file or changes one
// (appsigsync.cpp does).
//
// A field that no plain getter goes with is left out: an array, a pointer
// to a function, a mutex, an atomic.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "refactorplan.hpp"
#include "signatures.hpp"

namespace blit {

struct Accessor {
    std::string field;     // "name_"
    SigRange all;          // where it is declared
    std::string get, set;  // what would be written of each, whole ("" : there is one, or none can be)
};

struct AccessorClass {
    std::string name;              // whole ("shop::Cart")
    std::vector<Accessor> fields;  // those that lack one or both
    size_t had = 0;                // the fields that lack neither, or can have none
    u64 at = 0, end = 0;           // where they go, in place of the spaces up to `end`
    std::string before, after;     // what goes around them there
    std::string indent;            // before each
};

// The class a place is in (the innermost, its first line counted); false: in none.
// `unit`: a level of indentation, where the class has nothing to go by.
bool accessors_read(std::string_view text, u64 off, std::string_view unit, AccessorClass* out);

// The field declared at a place, or on its line (~0: none).
size_t accessors_at(const AccessorClass& c, std::string_view text, u64 off);

// Those chosen (a field by its place in the list, whether its getter, whether its setter) written.
struct AccessorPick {
    size_t field = 0;
    bool get = true, set = true;
};
PlanEdit accessors_write(const AccessorClass& c, const std::vector<AccessorPick>& picks, std::string_view newline);

}  // namespace blit
