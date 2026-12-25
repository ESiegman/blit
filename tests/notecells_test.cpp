// The code in a note's cells (src/editor/notecells.hpp): which cells are
// code and of what language, their lines without the quote's marks and the
// list's indentation, and new code put in place of a cell's.
#include <cstdio>
#include <string>

#include "notecells.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::vector<LspCell> cells(const std::string& text) {
    return note_code_cells(text, [](const std::string& name) { return name == "py" ? std::string("python") : name == "text" ? std::string() : name; });
}
static std::string said(const std::string& text) {
    std::string out;
    for (const LspCell& c : cells(text)) {
        out += (out.empty() ? "" : " | ") + c.language + " " + std::to_string(c.line) + "-" + std::to_string(c.end()) + " ";
        for (const u32 cut : c.cut) out += std::to_string(cut);
    }
    return out;
}
static std::string replaced(const std::string& text, const std::string& code) {
    CellChange c;
    if (!cell_replaced(text, cells(text).at(0), code, &c)) return "same";
    return text.substr(0, c.from) + "[" + c.text + "]" + text.substr(c.to);
}

int main() {
    check("cells", said("# A\n```py\nx = 1\n\ny = 2\n```\n```cpp run\nint a;\n```\n"), "python 2-5 000 | cpp 7-8 0");
    check("not code", said("```\nx\n```\n```text\nx\n```\n```output\nx\n```\n    indented\n"), "");
    check("an empty one", said("```py\n```\n"), "python 1-1 ");
    check("not closed", said("```py\nx = 1\n"), "python 1-2 0");
    check("not closed, its last line not ended", said("```py\nx = 1"), "python 1-2 0");
    check("in a quote", said("> ```py\n> x = 1\n>\n>     y\n> ```\n"), "python 1-4 212");
    check("in a list", said("- a\n\n  ```py\n  if x:\n      y\n\n  ```\n"), "python 3-6 220");
    check("a tab past the fence's column is code", said("- a\n\n  ```py\n\ty\n  ```\n"), "python 3-4 0");

    check("its code", cell_code("> ```py\n> x = 1\n>\n>     y\n> ```\n", cells("> ```py\n> x = 1\n>\n>     y\n> ```\n").at(0)), "x = 1\n\n    y\n");
    check("its code, the text ending there", cell_code("```py\nx = 1", cells("```py\nx = 1").at(0)), "x = 1");

    check("one line changed", replaced("```py\na = 1\nx=1\nb = 2\n```\n", "a = 1\nx = 1\nb = 2\n"), "```py\na = 1\nx[ = ]1\nb = 2\n```\n");
    check("the same", replaced("```py\nx = 1\n```\n", "x = 1\n"), "same");
    check("with no last line break", replaced("```py\nx = 1\n```\n", "x = 1"), "same");
    check("lines added to a quote", replaced("> ```py\n> x = 1\n> ```\n", "x = 1\n\ny = 2\n"), "> ```py\n> x = 1\n[>\n> y = 2\n]> ```\n");
    check("lines added in a list", replaced("- a\n\n  ```py\n  x = 1\n  ```\n", "x = 1\n\ny = 2\n"), "- a\n\n  ```py\n  x = 1\n[\n  y = 2\n]  ```\n");
    check("a repeated line added", replaced("```py\na\na\n```\n", "a\na\na\n"), "```py\na\na\n[a\n]```\n");
    check("in a cell the text ends in", replaced("```py\nx=1", "x = 1\n"), "```py\nx[ = ]1");

    const std::string held = "> ```cpp\n> f() {\n>   <<body>>\n> @<<no>>\n> }\n> ```\n";
    const LspCell holds = cells(held).at(0);
    check("lines that stand for other blocks", std::to_string(holds.held.size()) + std::to_string(holds.held.at(0)) + std::to_string(holds.held.at(1)), "212");
    std::string out = cell_code_held(held, holds);
    check("comments there, for a formatter", out, "f() {\n  // blit-block-0-\n// blit-block-1-\n}\n");
    out = "f() {\n    // blit-block-0-\n    // blit-block-1-\n}\n";
    check("back as they were, further in", (cell_code_unheld(held, holds, &out) ? "" : "lost ") + out, "f() {\n    <<body>>\n    @<<no>>\n}\n");
    out = "f() {}\n";
    check("one gone", std::to_string(cell_code_unheld(held, holds, &out)) + out, "0f() {}\n");
    check("in a language with other comments", cell_code_held("```py\n<<a>>\n```\n", cells("```py\n<<a>>\n```\n").at(0)), "# blit-block-0-\n");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("notecells: ok\n");
}
