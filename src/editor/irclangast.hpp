#pragma once
// Clang's syntax tree as it writes it (-Xclang -ast-dump), read into nodes:
// what the tree's tab (irclangast.cpp) and the C++ written out
// (cxxexpandclang.cpp) are both made from.
#include <string_view>
#include <vector>

#include "common.hpp"
#include "syntaxtree.hpp"

namespace blit {

// A node, its texts pieces of the dump. Parents come before their children.
struct ClangNode {
    u32 depth = 0;                       // 0: declared in the file itself, not in anything
    std::string_view kind, before, rest;  // (its line's words before its places, "prev 0x55", and after them)
    std::string_view id;                 // its own address, where it is a node with a place
    // Where it starts, where its last token starts, and a declaration's name
    // (SourceCode::kNone: not said, or in another file, which `away` tells).
    u32 begin = SourceCode::kNone, end = SourceCode::kNone, name = SourceCode::kNone;
    bool away = false;                   // it starts or ends in another file: a macro's text, or a header's
};
// The nodes of what is declared in `source` (the headers' left out).
std::vector<ClangNode> clang_ast_read(std::string_view output, std::string_view source, const SourceCode& code);

}  // namespace blit
