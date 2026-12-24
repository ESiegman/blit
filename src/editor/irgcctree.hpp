#pragma once
// GCC's syntax tree as it writes it (-fdump-tree-original-lineno), read
// into nodes: what the tree's tab (irgcctree.cpp) and the C++ written out
// (cxxexpandgcc.cpp) are both made from.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "syntaxtree.hpp"

namespace blit {

// A place as GCC writes it.
struct GccMark {
    std::string_view file;
    u32 line = 0, col = 0;
};
struct GccNode {
    std::string kind, text;
    std::string name;              // a variable or a label: what it is called (`text` a name's too)
    std::vector<u32> kids;
    std::vector<GccMark> marks;    // (at most one: its place)
    u32 from = SourceCode::kNone, to = SourceCode::kNone;  // its piece of the source
    u32 number = 0, refers = SourceCode::kNone;
    bool dead = false;
    bool captured = false;         // a variable that is a member of a lambda's object
};
// A function with a place in `source` (or, of a dump with no places, one whose name it has).
struct GccFunction {
    std::string name, last;        // "int norm(const Point&)", and its last name, "norm"
    std::vector<GccNode> nodes;    // the first is the function itself, which its statements are the kids of
};
// `shown`: how much of a node's text is kept, in bytes. `placed`: whether the dump has places at all.
std::vector<GccFunction> gcc_tree_read(std::string_view output, std::string_view source, const SourceCode& code, size_t shown, bool* placed);

}  // namespace blit
