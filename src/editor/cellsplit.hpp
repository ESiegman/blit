#pragma once
// A C or C++ cell's code taken apart into what stands at its top, in order:
// what a file has outside its functions (types, functions, variables,
// #includes), and the statements such a file could not have there, which a
// cell may. It goes by the shape of the code, no compiler's help and no
// types known, so "a * b;" is a declaration, as C's own grammar would have
// it if a were a type. Pure.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// One of the names an item with variables declares: "*p[3] = {x}" of "int
// *p[3] = {x}, n;". Bytes of the code.
struct CellName {
    std::string name;
    u32 from = 0, to = 0;    // the declarator, without what it starts as
    u32 name_from = 0, name_to = 0;
    u32 init = 0, init_to = 0;  // what is after its =, or its {...} or (...) with them (init == init_to: none)
    char how = 0;            // '=', '{' or '('; 0: none
    bool array = false;      // it has [...]
    bool open = false;       // the first of them is empty: []
    u32 dims = 0;
    bool pointer = false;    // it has a *, or is a pointer to a function
};

struct CellItem {
    enum Kind : u8 {
        kDirective,  // #include, #define, a whole #if ... #endif
        kType,       // struct, class, union, enum with its body; typedef; using X = ...
        kFunction,   // with its body
        kPrototype,  // without
        kVariable,
        kBinding,    // auto [a, b] = ...
        kOther,      // template, namespace, using namespace, static_assert, extern "C"
        kStatement,
        kValue,      // an expression with no ; at the end of the cell: to be shown
    } kind = kStatement;
    u32 from = 0, to = 0;  // bytes of the code
    u32 line = 0;          // from 0
    std::vector<std::string> names;   // what it defines
    std::vector<CellName> variables;  // kVariable's
    u32 decl = 0;          // kVariable, kFunction, kBinding: where its first declarator starts (before it: what it is of)
    u32 body = 0;          // kFunction: its {
    std::string start;     // kVariable: what is before its declarators, where that is not the code's (a struct with a body, which is an item before it): "struct P "
    bool include = false;  // kDirective: it has an #include
    bool outside = false;  // it has to stand in no namespace (namespace std, a std:: template specialized)
};

std::vector<CellItem> cell_split(std::string_view code, bool cpp);

// The names (identifiers) in a piece of code, comments and strings left out.
std::vector<std::string> cell_words(std::string_view code);

}  // namespace blit
