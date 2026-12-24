#pragma once
// A file with other languages' code in it, a stretch of lines each (a
// note's cells), as those languages' servers see it: every cell of a
// language as one file of its own, which is on no disk. That file has a line
// for each of the real one's, the code where it is and every other line
// empty, so that a place is on the same line in both and only its column can
// differ (by what is in front of the code: a quote's >, a list's indent).
// Pure functions; Lsp::open_cells (lsp.hpp) keeps such files open.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct LspTextEdit;  // (lsp.hpp)

struct LspCell {
    std::string language;  // blit's name for it ("python")
    u32 line = 0;          // its first line of code
    std::vector<u32> cut;  // for each of its lines, the bytes in front of its code (ASCII: as many columns, however they are counted)
    std::vector<u32> held{};  // those of its lines that are no code but stand for some (<<name>>, another block), counted from its first: empty ones in the server's file, which its edits leave alone
    u32 end() const { return line + static_cast<u32>(cut.size()); }
    bool operator==(const LspCell&) const = default;
};
// (Everywhere here: cells in the order of the text, none on another's lines.)

// The cell a line is in (of `language`, unless it is ""); null: none.
const LspCell* cell_at(std::span<const LspCell> cells, u32 line, std::string_view language = {});

// The file a language's server is given.
std::string cells_code(std::string_view text, std::span<const LspCell> cells, std::string_view language);

// What became of that file, as the one change that makes `now` of `was`:
// lines and columns as the server counts, and the bytes of `now` that go
// in. False: they are the same.
struct CodeChange {
    u32 l0 = 0, c0 = 0, l1 = 0, c1 = 0;
    size_t from = 0, to = 0;
};
bool code_change(std::string_view was, std::string_view now, bool utf16, CodeChange* out);

// A range in that file, in the real one. One that starts or ends on no line
// of the language (a problem with the file as a whole, on its first line)
// is put on the cell after it, or at the end of the last.
void cells_range(std::span<const LspCell> cells, std::string_view language, u32* l0, u32* c0, u32* l1, u32* c1);

// An edit to that file, as one to the real file: what is between the cells
// stays as it is, what goes in has what its cell's lines have in front of
// them, and a line put where there is no code (an import, at the top of the
// file) goes to the start of the first cell after it. kNothing: it only
// changed the empty lines between; kOutside: it changes several cells at
// once, which no edit to one place can, or a line that is held. `lines`: how many the real file has;
// `lead`: a line's first bytes.
enum class CellEdit : u8 { kMade, kNothing, kOutside };
CellEdit cells_edit(std::span<const LspCell> cells, std::string_view language, u32 lines,
                    const std::function<std::string(u32 line, u32 bytes)>& lead, LspTextEdit* e);

}  // namespace blit
