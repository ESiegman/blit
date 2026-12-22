#pragma once
// A compiler's IR drawn (appirgraph.cpp shows it, in a diagram tab): a
// function's control flow, the same blocks as a tree of which dominates
// which, and which of a file's functions call which. All from what an IR's
// adapter says of its functions (IrText::functions in ir.hpp), so of every
// IR alike.
//
// A graph of more than kIrGraphMost blocks (or functions) is not drawn as
// one, too small to read: it is split into groups, each the blocks under one
// that dominates them all and next to each other in the dominator tree, on
// a diagram of its own; the first diagram has a box for each group, and
// groups of groups where there are that many.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"
#include "ir.hpp"

namespace blit {

constexpr size_t kIrGraphMost = 30;  // boxes on one diagram, besides those that stand for its neighbours

enum class IrGraphKind : u8 { kFlow, kDominators, kCalls };

// For each node of a graph the one that dominates it immediately, where all
// ways in start at `entry` (the entry's own: itself; ~0: there is no way to
// it). By Cooper, Harvey and Kennedy's algorithm.
std::vector<u32> ir_dominators(const std::vector<std::vector<u32>>& to, u32 entry);

// A tree's nodes (`up`: each one's parent; its own number: a root) put in
// groups of at most `most`, each a piece of the tree or several beside each
// other under one node: each node's group, numbered by their first nodes.
std::vector<u32> ir_groups(const std::vector<u32>& up, size_t most);

// Where the IR and what it is of are open.
struct IrGraphPlace {
    u64 tab = 0;              // the IR's tab
    std::string file;         // the IR's own file ("": it is a tab beside its source)
    u64 source_tab = 0;       // the source's tab (0: not open)
    std::string source;       // the source's path ("": not known)
    std::vector<u32> line;    // each of the IR's lines: the source's it is of (from 1; 0: none)
    std::string source_text;  // what a block's first line of it says is shown in its box
    std::string ir;           // the IR's name
};

// A function's flow or its dominator tree (`function` in t.functions), or
// all functions' calls (`function` the one to choose, or ~0); `at`: the
// byte of the text whose block (function) is chosen (~0: none).
DiagramPage ir_graph_page(IrGraphKind kind, const IrText& t, std::string_view text, u32 function, u64 at, const IrGraphPlace& place);

// A function's name as its source has it: demangled, without its parameters.
std::string ir_function_name(const IrFunction& f);
// And with them ("total(Point const*, int)").
std::string ir_function_full(const IrFunction& f);

// The functions of an IR that are the code of a piece of its source, its
// lines `from` to `to` (from 1), a function there called `name` ("": lines
// that are in none): several, where it is a template or has clones; none,
// where all of it was inlined or left out.
std::vector<u32> ir_functions_of(const IrText& t, std::string_view text, const std::vector<u32>& line, u32 from, u32 to, std::string_view name);

}  // namespace blit
