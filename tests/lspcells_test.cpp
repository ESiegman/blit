// A note's cells as their language servers see them (src/lsp/lspcells.hpp):
// each language's as one file with the note's line numbers, what an edit
// changes of it, and a server's ranges and edits put back into the note, in
// cells of a quote and a list too.
#include <cstdio>
#include <string>

#include "lsp.hpp"
#include "lspcells.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Two languages in turn, the last Python cell in a quote.
static const std::string kNote =
    "# A note\n"         // 0
    "```python\n"        // 1
    "import os\n"        // 2
    "x = 1\n"            // 3
    "```\n"              // 4
    "Words.\n"           // 5
    "```cpp\n"           // 6
    "int y;\n"           // 7
    "```\n"              // 8
    "> ```python\n"      // 9
    "> print(x)\n"       // 10
    "> y = 2\n"          // 11
    "> ```\n"            // 12
    "The end.\n";        // 13
static const std::vector<LspCell> kCells = {{"python", 2, {0, 0}}, {"cpp", 7, {0}}, {"python", 10, {2, 2}}};

static size_t offset(const std::string& s, u32 line, u32 col) {
    size_t at = 0;
    for (u32 i = 0; i < line; ++i) {
        const size_t nl = s.find('\n', at);
        if (nl == std::string::npos) return s.size();
        at = nl + 1;
    }
    return at + std::min<size_t>(col, std::min(s.find('\n', at), s.size()) - at);
}

// An edit of the server's file, made in the note.
static std::string edited(const std::string& note, const std::vector<LspCell>& cells, const char* language, LspTextEdit e) {
    auto lead = [&](u32 line, u32 bytes) { return note.substr(offset(note, line, 0), bytes); };
    const u32 lines = static_cast<u32>(std::ranges::count(note, '\n')) + 1;
    switch (cells_edit(cells, language, lines, lead, &e)) {
        case CellEdit::kNothing: return "nothing";
        case CellEdit::kOutside: return "outside";
        case CellEdit::kMade: break;
    }
    const size_t from = offset(note, e.l0, e.c0), to = offset(note, e.l1, e.c1);
    return note.substr(0, from) + e.text + note.substr(to);
}
// kNote with lines [from, to) as `lines`.
static std::string with(u32 from, u32 to, const std::string& lines) { return kNote.substr(0, offset(kNote, from, 0)) + lines + kNote.substr(offset(kNote, to, 0)); }

static std::string range(const char* language, u32 l0, u32 c0, u32 l1, u32 c1) {
    cells_range(kCells, language, &l0, &c0, &l1, &c1);
    auto col = [](u32 c) { return c >= 1u << 20 ? std::string("end") : std::to_string(c); };
    return std::to_string(l0) + ":" + col(c0) + "-" + std::to_string(l1) + ":" + col(c1);
}

static std::string change(const std::string& was, const std::string& now, bool utf16) {
    CodeChange c;
    if (!code_change(was, now, utf16, &c)) return "same";
    return std::to_string(c.l0) + ":" + std::to_string(c.c0) + "-" + std::to_string(c.l1) + ":" + std::to_string(c.c1) + " " + now.substr(c.from, c.to - c.from);
}

int main() {
    // One file for each language: as many lines, the code where it is.
    check("python's file", cells_code(kNote, kCells, "python"), "\n\nimport os\nx = 1\n\n\n\n\n\n\nprint(x)\ny = 2\n\n\n");
    check("c++'s file", cells_code(kNote, kCells, "cpp"), "\n\n\n\n\n\n\nint y;\n\n\n\n\n\n\n");
    check("a language with no cell", cells_code(kNote, kCells, "rust"), std::string(14, '\n'));
    check("no line at the end", cells_code("```c\nint a;", std::vector<LspCell>{{"c", 1, {0}}}, "c"), "\nint a;");
    check("a line shorter than what is cut", cells_code("> ```c\n>\n> a\n", std::vector<LspCell>{{"c", 1, {2, 2}}}, "c"), "\n\na\n");

    auto at = [](u32 line, const char* language = "") {
        const LspCell* c = cell_at(kCells, line, language);
        return c ? c->language + std::to_string(c->line) : "none";
    };
    check("in a cell", at(3), "python2");
    check("on its fence", at(4), "none");
    check("above them all", at(0), "none");
    check("the last one", at(11), "python10");
    check("another language's", at(7, "python"), "none");

    // What changed, as the server counts.
    check("nothing changed", change("abc", "abc", true), "same");
    check("a letter typed", change("ab\ncd\n", "ab\ncxd\n", true), "1:1-1:1 x");
    check("one more of the same letter", change("aa", "aaa", true), "0:2-0:2 a");
    check("a line gone", change("a\nb\nc\n", "a\nc\n", true), "1:0-2:0 ");
    check("everything", change("abc", "", true), "0:0-0:3 ");
    check("columns in UTF-16", change("é😀a", "é😀b", true), "0:3-0:4 b");
    check("columns in bytes", change("é😀a", "é😀b", false), "0:6-0:7 b");
    // é is C3 A9 and è C3 A8: the byte they share is not a change's end.
    check("a character is whole", change("aéb", "aèb", true), "0:1-0:2 è");
    // ĩ is C4 A9: here it is the last byte that is the same.
    check("whole at its end too", change("aéb", "aĩb", false), "0:1-0:3 ĩ");

    // Ranges: the same line, the column after what is cut.
    check("in a plain cell", range("python", 3, 0, 3, 1), "3:0-3:1");
    check("in a quote", range("python", 10, 6, 10, 7), "10:8-10:9");
    check("over two lines of it", range("python", 10, 0, 11, 1), "10:2-11:3");
    check("to the line after the cell", range("python", 3, 0, 4, 0), "3:0-3:end");
    check("over two cells", range("python", 3, 0, 10, 2), "3:0-10:4");
    check("the whole file", range("python", 0, 0, 13, 0), "2:0-2:end");
    check("on the first line, where no code is", range("python", 0, 0, 0, 0), "2:0-2:0");
    check("on the first line, wide", range("cpp", 0, 0, 0, 1), "7:0-7:end");
    check("after them all", range("python", 13, 0, 13, 0), "11:end-11:end");

    // Edits.
    check("a name changed", edited(kNote, kCells, "python", {3, 0, 3, 1, "long"}), with(3, 4, "long = 1\n"));
    check("in the quote", edited(kNote, kCells, "python", {10, 6, 10, 7, "long"}), with(10, 11, "> print(long)\n"));
    check("a line after one", edited(kNote, kCells, "python", {2, 9, 2, 9, "\nimport re"}), with(3, 3, "import re\n"));
    check("a line in the quote", edited(kNote, kCells, "python", {11, 0, 11, 0, "z = 3\n"}), with(11, 11, "> z = 3\n"));
    check("a line at the end of the quote's", edited(kNote, kCells, "python", {11, 5, 11, 5, "\nz = 3"}), with(12, 12, "> z = 3\n"));
    check("on the quote's closing line", edited(kNote, kCells, "python", {12, 0, 12, 0, "z = 3\n"}), with(12, 12, "> z = 3\n"));
    check("an import at the top of the file", edited(kNote, kCells, "python", {0, 0, 0, 0, "import re\n"}), with(2, 2, "import re\n"));
    check("an include there", edited(kNote, kCells, "cpp", {0, 0, 0, 0, "#include <map>\n\n"}), with(7, 7, "#include <map>\n\n"));
    check("on the fence after a cell", edited(kNote, kCells, "python", {4, 0, 4, 0, "z = 3\n"}), with(4, 4, "z = 3\n"));
    check("between two cells", edited(kNote, kCells, "python", {6, 0, 6, 0, "\n\nz = 3"}), with(10, 10, "> z = 3\n"));
    check("after them all", edited(kNote, kCells, "python", {13, 0, 13, 0, "\nz = 3\n"}), with(12, 12, "> z = 3\n"));
    check("a line taken out", edited(kNote, kCells, "python", {2, 0, 3, 0, ""}), with(2, 3, ""));
    check("the last one", edited(kNote, kCells, "python", {3, 0, 4, 0, ""}), with(3, 4, ""));
    check("the quote's last one", edited(kNote, kCells, "python", {11, 0, 12, 0, ""}), with(11, 12, ""));
    check("the quote's first one", edited(kNote, kCells, "python", {10, 0, 11, 0, ""}), with(10, 11, ""));
    check("the line break at the end of one", edited(kNote, kCells, "python", {3, 5, 4, 0, ""}), kNote);
    check("a cell written anew", edited(kNote, kCells, "python", {2, 0, 4, 0, "import re\ny = 2\n"}), with(2, 4, "import re\ny = 2\n"));
    check("the only cell, by one edit of the whole file", edited(kNote, kCells, "cpp", {0, 0, 14, 0, "\n\n\nint  z;\n\n\n\n"}), with(7, 8, "int  z;\n"));
    check("the only cell, down to the last line's end", edited(kNote, kCells, "cpp", {0, 0, 13, 0, "int z;"}), with(7, 8, "int z;\n"));
    check("two cells at once", edited(kNote, kCells, "python", {3, 0, 11, 0, "\n"}), "outside");
    check("empty lines between them", edited(kNote, kCells, "python", {4, 0, 9, 0, "\n"}), "nothing");
    check("empty lines after them", edited(kNote, kCells, "cpp", {8, 0, 13, 0, ""}), "nothing");
    check("up to where the next one starts", edited(kNote, kCells, "python", {3, 5, 10, 0, "\n\n"}), kNote);
    check("no cell of it", edited(kNote, kCells, "rust", {0, 0, 0, 0, "x"}), "nothing");

    // A cell with a line that stands for another block.
    const std::string held = "```c\nint a;\n  <<more>>\nint  b;\n```\n";
    const std::vector<LspCell> holds = {{"c", 1, {0, 0, 0}, {1}}};
    check("a held line, for the server", cells_code(held, holds, "c"), "\nint a;\n\nint  b;\n\n");
    check("after it", edited(held, holds, "c", {3, 3, 3, 5, " "}), "```c\nint a;\n  <<more>>\nint b;\n```\n");
    check("a line in front of it", edited(held, holds, "c", {2, 0, 2, 0, "int c;\n"}), "```c\nint a;\nint c;\n  <<more>>\nint  b;\n```\n");
    check("the line taken out", edited(held, holds, "c", {2, 0, 3, 0, ""}), "outside");
    check("in one of several", edited(held, holds, "c", {1, 0, 4, 0, "int a;\nint b;\n"}), "outside");
    check("joined to the one before", edited(held, holds, "c", {1, 6, 2, 0, " "}), "outside");
    // A cell in a list: its lines indented, an empty one not.
    const std::string list = "- a\n  ```c\n  int a;\n  int b;\n  ```\n";
    const std::vector<LspCell> in_list = {{"c", 2, {2, 2}}};
    check("lines in a list", edited(list, in_list, "c", {2, 6, 2, 6, "\n\nint c;"}), "- a\n  ```c\n  int a;\n\n  int c;\n  int b;\n  ```\n");
    // A fence that is not closed, on the text's last line.
    const std::vector<LspCell> open = {{"c", 1, {0}}};
    check("after a cell that the text ends in", edited("```c\nint a;", open, "c", {2, 0, 2, 0, "int b;\n"}), "```c\nint a;\nint b;");
    check("in it", edited("```c\nint a;", open, "c", {1, 4, 1, 5, "b"}), "```c\nint b;");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("lspcells: ok\n");
}
