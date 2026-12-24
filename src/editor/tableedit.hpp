#pragma once
// A table in the text edited by its rows and columns ("Move the table's
// column left" and the rest, appcolumns.cpp): the Markdown table at the
// cursor (mdtable.cpp), or the matrix literal it is in (matrixedit.cpp):
// MATLAB's [1 2; 3 4], and nested lists as NumPy, C++ and others write
// them. Pure: the text and the cursor in, the changes out.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

enum class TableOp : u8 { kMove, kInsert, kDelete };

// What to do, to the cursor's column or row: moved or inserted before it
// (left, above) or after it (right, below).
struct TableEdit {
    TableOp op = TableOp::kMove;
    bool column = false;
    bool after = false;
};

struct TableResult {
    bool found = false;               // a table is there
    std::string why;                  // it cannot be done, and why (nothing is changed)
    std::string note;                 // done, but this is for the user to see to
    std::vector<TextChange> changes;  // in the order of the text
    u64 cursor = 0;                   // where the cursor goes, in the text once changed
};

// The Markdown table at the cursor (in a comment too, its lines starting
// alike: "/// | a | b |"). Its columns stay lined up if they were.
TableResult markdown_table_edit(std::string_view text, u64 cursor, const TableEdit& edit);
// The cursor to the end of another cell's text, the table lined up on the
// way: the next cell (past a row's last, the next row's first; past the
// table's last, a new row's), the one before (from the first of all,
// nowhere), or the one under it (under the last row a new one; from a last
// row with nothing in it, that row taken out and the cursor under the table).
enum class TableGo : u8 { kNext, kBefore, kUnder };
TableResult markdown_table_go(std::string_view text, u64 cursor, TableGo go);
// Where the cells of the cursor's column are, the header left out (none: no table there).
std::vector<std::pair<u64, u64>> markdown_table_column(std::string_view text, u64 cursor);

// How a language writes a matrix.
struct MatrixSyntax {
    std::string_view open;          // the brackets a list starts with
    std::string_view line_comment;  // what starts a comment that ends with its line
    bool c_comments = false;        // /* */ as well
    bool blanks_separate = false;   // [1 2; 3 4]: blanks between a row's cells, ; or a line's end between rows
    bool triple_quotes = false;     // Python's
    bool raw_strings = false;       // C++'s R"(...)"
    bool double_brackets = false;   // {{1, 2}} may be the list {1, 2} (std::array's own pair around it)
    bool even_planes = false;       // the matrices of a list of them must all be one size
    enum Sizes : u8 {
        kNoSizes,
        kAfterName,  // int m[2][3] = ..., std::array<std::array<int, 3>, 2>, Matrix<double, 2, 3>
        kInType,     // [[i32; 3]; 2]
    } sizes = kNoSizes;             // how a declaration says how many rows and columns there are
};
// By blit's name for the language; null: its matrices are not known.
const MatrixSyntax* matrix_syntax(std::string_view language);

// The matrix literal the cursor is in. Comments stay, a comment after a row
// goes with its row, and sizes written in the declaration are kept right.
TableResult matrix_edit(std::string_view text, u64 cursor, const MatrixSyntax& syntax, const TableEdit& edit);
std::vector<std::pair<u64, u64>> matrix_column(std::string_view text, u64 cursor, const MatrixSyntax& syntax);

}  // namespace blit
