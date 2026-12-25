#pragma once
// The code in a Markdown file's cells (its fenced blocks), as the code tools
// take it: each cell with its language and what is in front of its lines,
// which is all Lsp::open_cells and "the language at the cursor" need. Pure.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "lspcells.hpp"

namespace blit {

// A file larger than this is taken to have none: its text is read again
// after each edit.
inline constexpr u64 kCellsMost = 2u << 20;

// The cells of a text, in order, but for those with what a cell said
// (```output) and those `language` knows no language for ("": the word
// after the fence, "py", is given to it, and blit's name for it comes back).
std::vector<LspCell> note_code_cells(std::string_view text, const std::function<std::string(const std::string& name)>& language);

// One cell's code, each line without what is in front of it.
std::string cell_code(std::string_view text, const LspCell& cell);

// Code put in place of a cell's, as an edit to the text: the bytes that
// change (what is the same at both ends left alone) and what goes there,
// each new line with what the cell's have in front of them. False: the same.
struct CellChange {
    size_t from = 0, to = 0;
    std::string text;
};
bool cell_replaced(std::string_view text, const LspCell& cell, std::string_view code, CellChange* out);

// For a formatter, which knows no <<name>>: a cell's code with a comment in
// place of each line that is held, and its code back with those lines (each
// as far in as its comment is now). False: one is not there any more.
std::string cell_code_held(std::string_view text, const LspCell& cell);
bool cell_code_unheld(std::string_view text, const LspCell& cell, std::string* code);

}  // namespace blit
