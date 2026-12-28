// Lines aligned, number sequences and columns of numbers, and tables and
// matrices edited by rows and columns (src/editor/aligntext.hpp,
// numbercol.hpp, tableedit.hpp).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "aligntext.hpp"
#include "numbercol.hpp"
#include "tableedit.hpp"

using namespace blit;

namespace {

int failed = 0;

void same(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED: %s\n--- got\n%s\n--- want\n%s\n---\n", what.c_str(), got.c_str(), want.c_str());
}

std::string align(const std::string& text, const std::string& sign, bool every = false) {
    std::vector<AlignLine> lines;
    for (size_t i = 0; i <= text.size();) {
        const size_t e = std::min(text.find('\n', i), text.size());
        lines.push_back({text.substr(i, e - i), {}});
        lines.back().marks = align_marks(lines.back().text, sign);
        i = e + 1;
    }
    std::string out;
    for (const std::string& l : align_lines(lines, every, sign == "," || sign == ":" || sign == ";", 4)) out += (out.empty() ? "" : "\n") + l;
    return out;
}

std::string seq(const std::string& typed, size_t n) {
    std::vector<std::string> v;
    std::string why, out;
    if (!number_sequence(typed, n, &v, &why)) return "! " + why;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

// Every number of a text changed, the rest of it left.
std::string changed(const std::string& text, bool multiply, const std::string& by, bool c = true) {
    const std::vector<ColumnNumber> n = numbers_in(text, 0, text.size(), c);
    std::vector<std::string> v;
    std::string why;
    if (!numbers_changed(n, multiply, by, &v, &why)) return "! " + why;
    std::vector<TextChange> edits;
    for (size_t i = 0; i < n.size(); ++i) edits.push_back({n[i].start, n[i].end, v[i]});
    return apply_changes(text, edits);
}

std::string sum(const std::string& text) {
    std::vector<std::string> rows;
    std::string why, out;
    if (!numbers_sum(numbers_in(text, 0, text.size(), true), &rows, &why)) return "! " + why;
    for (const std::string& r : rows) out += (out.empty() ? "" : " ") + r;
    return out;
}

const TableEdit kLeft{TableOp::kMove, true, false}, kRight{TableOp::kMove, true, true}, kUp{TableOp::kMove, false, false}, kDown{TableOp::kMove, false, true};
const TableEdit kColBefore{TableOp::kInsert, true, false}, kColAfter{TableOp::kInsert, true, true}, kAbove{TableOp::kInsert, false, false}, kBelow{TableOp::kInsert, false, true};
const TableEdit kDelCol{TableOp::kDelete, true, false}, kDelRow{TableOp::kDelete, false, false};

// A table edited, the cursor where the text has a @, and where it goes shown so.
std::string edited(std::string text, const char* language, const TableEdit& e) {
    const size_t at = text.find('@');
    text.erase(at, 1);
    const TableResult r = language ? matrix_edit(text, at, *matrix_syntax(language), e) : markdown_table_edit(text, at, e);
    if (!r.found) return "none";
    if (!r.why.empty()) return "! " + r.why;
    std::string out = apply_changes(text, r.changes);
    out.insert(static_cast<size_t>(r.cursor), "@");
    return out + (r.note.empty() ? "" : "\n! " + r.note);
}

void alignment() {
    same("on =, the operators whole", align("a = 1;\nlong += 2;\n\nb == c", "="), "a     = 1;\nlong += 2;\n\nb    == c");
    same("blanks taken out as well", align("a      = 1\nbc   = 2", "="), "a  = 1\nbc = 2");
    same("none before any: none put", align("a=1\nbcd=2", "="), "a  =1\nbcd=2");
    same("the first only", align("a = b = 1\nccc = d = 2", "="), "a   = b = 1\nccc = d = 2");
    same("every one", align("a | bbb | c\naaa | b | c", "|", true), "a   | bbb | c\naaa | b   | c");
    same("a comma stays against its word", align("f(1, 200, 3)\nf(100, 2, 3)", ",", true), "f(1,   200, 3)\nf(100, 2,   3)");
    same("a colon too", align("a: 1\nlong: 2", ":"), "a:    1\nlong: 2");
    same("a colon with blanks before it", align("u8 a : 3;\nu32 bcd : 4;", ":"), "u8 a    : 3;\nu32 bcd : 4;");
    same("an indentation is kept", align("    // one\n  x // two", "/"), "    // one\n  x // two");
    same("wide characters and tabs count their columns", align("\xE6\xBC\xA2 = 1\n\tx = 2", "="), "\xE6\xBC\xA2    = 1\n\tx = 2");
    same("aligned twice: the same", align(align("a = 1\nlong = 2", "="), "="), "a    = 1\nlong = 2");
}

void sequences() {
    same("a start alone", seq("1", 4), "1 2 3 4");
    same("a step, commas", seq("10, -5", 4), "10 5 0 -5");
    same("hexadecimal by the way it is written", seq("0x0C 4", 4), "0x0C 0x10 0x14 0x18");
    same("hexadecimal, small letters", seq("0x8 1", 3), "0x8 0x9 0xa");
    same("base and width", seq("0 5 hex 4", 4), "0000 0005 000a 000f");
    same("capitals", seq("10 1 HEX", 2), "A B");
    same("a prefix as the base", seq("0 1 0b 3", 4), "0b000 0b001 0b010 0b011");
    same("out of hexadecimal", seq("0x10 1 10", 2), "16 17");
    same("base 36", seq("35 1 36", 2), "z 10");
    same("zeros in front: not octal", seq("007", 3), "007 008 009");
    same("Verilog", seq("8'h0F", 2), "8'h0F 8'h10");
    same("Verilog, past its size", seq("4'd14", 3), "! 16 does not fit in 4 bits");
    same("fractions", seq("0 0.25", 5), "0.00 0.25 0.50 0.75 1.00");
    same("C's suffix", seq("0xFFu", 2), "0xFFu 0x100u");
    same("all 64 bits", seq("0xFFFFFFFFFFFFFFFE", 2), "0xFFFFFFFFFFFFFFFE 0xFFFFFFFFFFFFFFFF");
    same("past them", seq("0xFFFFFFFFFFFFFFFE", 3), "! a result is larger than 64 bits");
    same("not a number", seq("abc", 2), "! \"abc\" is not a number");
    same("not a base", seq("1 1 77", 2), "! \"77\" is not a base: 2 to 36, hex, dec, oct, bin, 0x, 0b or 0o");
}

void arithmetic() {
    same("decimal", changed("a 1, b 20, c -3", false, "5"), "a 6, b 25, c 2");
    same("hexadecimal, an amount in it", changed("0x10 0xff", false, "0x10"), "0x20 0x10f");
    same("its capitals and its width", changed("0x0F 0x10 0x1A", false, "-1"), "0x0E 0x0F 0x19");
    same("both bases in one column", changed("{0x10, 16}", true, "2"), "{0x20, 32}");
    same("not a name's digits", changed("x86 r2 v1.2.3 7", false, "1"), "x86 r2 v1.2.3 8");
    same("a minus between is no sign", changed("3-5 a - 5 (-5)", false, "1"), "4-6 a - 6 (-4)");
    // (A number with no digit before its point, not at the line's start: this never ended.)
    same("a point first, further on", changed("x = .5; y = .25f", false, "1"), "x = 1.5; y = 1.25f");
    same("a printf's precision is left", changed("\"%.2e\\n\", 7", false, "1"), "\"%.2e\\n\", 8");
    same("fractions keep their digits", changed("1.50 2.25", false, "0.5"), "2.00 2.75");
    same("and get those they need", changed("1.5 3", true, "0.25"), "0.375 0.75");
    same("0.1 + 0.2", changed("0.1f", false, "0.2"), "0.3f");
    same("a point with nothing before it, or after", changed(".5 1.", false, "1"), "1.5 2.");
    same("separators", changed("1'000 0xffff_0000", false, "1"), "1'001 0xffff_0001");
    same("a separator more", changed("999'999", false, "1"), "1'000'000");
    same("octal in C", changed("017", false, "1"), "020");
    same("not elsewhere", changed("017", false, "1", false), "018");
    same("binary", changed("0b0101 0b1", false, "1"), "0b0110 0b10");
    same("Verilog, its size kept to", changed("8'hFE", false, "1"), "8'hFF");
    same("Verilog, past it", changed("8'hFF", false, "1"), "! 256 does not fit in 8 bits");
    same("hexadecimal by a fraction, whole", changed("0x10", true, "0.5"), "0x8");
    same("and not", changed("0x11", true, "0.5"), "! a result is not a whole number, and only a decimal one can have a fraction");
    same("an expression", changed("1", false, "1 << 4"), "17");
    same("sum: decimal first", sum("1 2 0x10"), "19 0x13 0b10011");
    same("sum: hexadecimal first", sum("0x0F, 0x01"), "0x10 16 0b10000");
    same("sum: fractions", sum("0.1 0.2 1"), "1.3");
    same("sum: none", sum("abc"), "! no numbers there");
}

void markdown() {
    const std::string t = "text\n\n| Name | N |\n|:-----|--:|\n| a@b   | 1 |\n| long | 22 |\n\nafter";
    const std::string u = "| Name | N   |\n|:-----|----:|\n| a@b   |   1 |\n| long |  22 |";
    same("not lined up: written as it was", edited(t, nullptr, kRight), "text\n\n| N | Name |\n|--:|:-----|\n| 1 | a@b   |\n| 22 | long |\n\nafter");
    same("lined up: kept so", edited(u, nullptr, kRight), "|   N | Name |\n|----:|:-----|\n|   1 | a@b   |\n|  22 | long |");
    same("left of the first", edited(u, nullptr, kLeft), "! It is the first column");
    same("a column after", edited("| a@ | b |\n|---|---|\n| 1 | 2 |", nullptr, kColAfter), "| a | @  | b |\n|---|---|---|\n| 1 |   | 2 |");
    same("a column before, lined up", edited("| a@   | b   |\n| --- | --- |\n| 1   | 2   |", nullptr, kColBefore), "| @    | a   | b   |\n| --- | --- | --- |\n|     | 1   | 2   |");
    same("a column out", edited(u, nullptr, kDelCol), "|   N |\n|----:|\n|   @1 |\n|  22 |");
    same("a row down", edited(u, nullptr, kDown), "| Name |   N |\n|:-----|----:|\n| long |  22 |\n| a@b   |   1 |");
    same("a row above the first", edited(u, nullptr, kUp), "! The header stays the table's first row");
    same("a row under the header", edited("| a@ | b |\n|---|---|\n| 1 | 2 |", nullptr, kBelow), "| a | b |\n|---|---|\n| @  |   |\n| 1 | 2 |");
    same("a row out", edited("| a | b |\n|---|---|\n| 1 | 2 |\n| 3 | 4@ |", nullptr, kDelRow), "| a | b |\n|---|---|\n| 1 | @2 |");
    same("the only row out", edited("| a | b |\n|---|---|\n| 1 | 2@ |", nullptr, kDelRow), "| a | @b |\n|---|---|");
    same("a bar that is text", edited("| a \\| b@ | c |\n|---|---|\n| 1 | 2 |", nullptr, kRight), "| c | a \\| b@ |\n|---|---|\n| 2 | 1 |");
    same("no bars at the edges", edited("a@ | b\n--- | ---\n1 | 2", nullptr, kRight), "| b | a@ |\n| --- | --- |\n| 2 | 1 |");
    same("a short row", edited("| a | b@ |\n|---|---|\n| 1 |", nullptr, kLeft), "| b@ | a |\n|---|---|\n|  | 1 |");
    same("in a comment", edited("/// | a@ | b |\n/// |---|---|\n/// | 1 | 2 |", nullptr, kBelow), "/// | a | b |\n/// |---|---|\n/// | @  |   |\n/// | 1 | 2 |");
    same("CRLF", edited("| a | b |\r\n|---|---|\r\n| 1 | 2@ |\r\n", nullptr, kBelow), "| a | b |\r\n|---|---|\r\n| 1 | 2 |\r\n|   | @  |\r\n");
    same("not a table", edited("a | b@\nc | d", nullptr, kRight), "none");
}

void matrices() {
    // MATLAB.
    same("MATLAB: a column right", edited("A = [1@ 2; 3 4];", "matlab", kRight), "A = [2 1@; 4 3];");
    same("MATLAB: a column in", edited("A = [1@ 2; 3 4];", "matlab", kColAfter), "A = [1 @0 2; 3 0 4];");
    same("MATLAB: a column in, commas", edited("A = [1, 2@; 3, 4];", "matlab", kColAfter), "A = [1, 2, @0; 3, 4, 0];");
    same("MATLAB: a row in", edited("A = [1@ 2; 3 4];", "matlab", kBelow), "A = [1 2; @0 0; 3 4];");
    same("MATLAB: a row in at the end", edited("A = [1 2; 3@ 4];", "matlab", kBelow), "A = [1 2; 3 4; @0 0];");
    same("MATLAB: a vector gets a row", edited("v = [1 2@ 3];", "matlab", kBelow), "v = [1 2 3; 0 @0 0];");
    same("MATLAB: a row out", edited("A = [1 2; 3@ 4];", "matlab", kDelRow), "A = [@1 2];");
    same("MATLAB: a column out", edited("A = [1 2@; 3 4];", "matlab", kDelCol), "A = [@1; 3];");
    same("MATLAB: what a blank is in", edited("A = [a' -b@ (1 + 2) x - 1 f(1, 2)];", "matlab", kLeft), "A = [-b@ a' (1 + 2) x - 1 f(1, 2)];");
    same("MATLAB: strings, a cell array", edited("c = {'a b', 'it''s'@; 'x;', 'y'};", "matlab", kLeft), "c = {'it''s'@, 'a b'; 'y', 'x;'};");
    same("MATLAB: strings in", edited("c = {'a', 'b'@};", "matlab", kColAfter), "c = {'a', 'b', @''};");
    const std::string lines = "A = [ 1  20 % one\n     30@  4 % two\n    ];";
    same("MATLAB: rows by lines, up, their comments with them", edited(lines, "matlab", kUp), "A = [30@  4 % two\n      1  20 % one\n    ];");
    same("MATLAB: rows by lines, one in", edited(lines, "matlab", kBelow), "A = [ 1  20 % one\n     30  4 % two\n     @0  0\n    ];");
    same("MATLAB: a row that goes on", edited("A = [1 2 ...\n     3@; 4 5 6];", "matlab", kLeft), "A = [1 3@ ...\n     2; 4 6 5];");
    same("MATLAB: rows of blocks", edited("A = [B; 1@ 2];", "matlab", kColAfter), "! Its rows are not all as long: 2 and 1 cells");

    // NumPy.
    same("NumPy: a column right", edited("a = np.array([[1@, 2], [3, 4]])", "python", kRight), "a = np.array([[2, 1@], [4, 3]])");
    same("NumPy: a column in at the start", edited("a = np.array([[1@, 2], [3, 4]])", "python", kColBefore), "a = np.array([[@0, 1, 2], [0, 3, 4]])");
    same("NumPy: a row in", edited("a = np.array([[1@, 2], [3, 4]], dtype=float)", "python", kAbove), "a = np.array([[@0, 0], [1, 2], [3, 4]], dtype=float)");
    const std::string np = "a = np.array([\n    [ 1,  20],  # one\n    [30@,  40],  # two, [x\n])\n";
    same("NumPy: a row up, its comment with it", edited(np, "python", kUp), "a = np.array([\n    [30@,  40],  # two, [x\n    [ 1,  20],  # one\n])\n");
    same("NumPy: a row in at the end", edited(np, "python", kBelow), "a = np.array([\n    [ 1,  20],  # one\n    [30,  40],  # two, [x\n    [ @0,   0],\n])\n");
    same("NumPy: a column lined up", edited(np, "python", kRight), "a = np.array([\n    [20,   1],  # one\n    [40,  30@],  # two, [x\n])\n");
    same("NumPy: the last row out, no comma after it", edited("a = [[1, 2],  # one\n     [3, 4@]]", "python", kDelRow), "a = [[1, @2]  # one\n     ]");
    same("NumPy: the first row out", edited("a = np.array([\n    [@ 1,  20],  # one\n    [30,  40],  # two, [x\n])\n", "python", kDelRow), "a = np.array([\n    [@30,  40],  # two, [x\n])\n");
    same("NumPy: a row in after one with a comment and no comma", edited("a = [[1, 2],\n     [3, 4@]  # two\n     ]", "python", kBelow), "a = [[1, 2],\n     [3, 4],  # two\n     [0, @0]\n     ]");
    same("NumPy: a plain list", edited("v = [1, 2@, 3]", "python", kDelCol), "v = [1, @3]");
    same("NumPy: a plain list has no rows", edited("v = [1, 2@, 3]", "python", kBelow), "! A plain list has no rows to edit");
    same("NumPy: three deep, the inner matrix", edited("[[[1, 2], [3, 4]], [[5, 6@], [7, 8]]]", "python", kUp), "! It is the first row");
    same("NumPy: three deep, a plane moved in", edited("[[[1, 2], [3, 4]], [[5, 6@], [7, 8]]]", "python", kLeft), "[[[1, 2], [3, 4]], [[6@, 5], [8, 7]]]");
    same("NumPy: three deep, no plane of another size", edited("[[[1, 2]], [[5, 6@]]]", "python", kColAfter), "! This is one plane of a larger array: the others would no longer be its size");
    same("NumPy: the only column stays", edited("[[1@], [2]]", "python", kDelCol), "! It is the matrix's only column");
    same("NumPy: calls in cells", edited("[[f(1, 2)@, 3], [4, 5]]", "python", kRight), "[[3, f(1, 2)@], [5, 4]]");

    // C and C++.
    same("C++: a column in, its size with it", edited("int m[2][3] = {{1, 2, 3@}, {4, 5, 6}};", "cpp", kColAfter), "int m[2][4] = {{1, 2, 3, @0}, {4, 5, 6, 0}};");
    same("C++: a row out", edited("int m[2][3] = {{1, 2, 3}, {4@, 5, 6}};", "cpp", kDelRow), "int m[1][3] = {{@1, 2, 3}};");
    same("C++: a row in, no size given", edited("int m[][2] = {\n    {1, 2@},\n};", "cpp", kBelow), "int m[][2] = {\n    {1, 2},\n    {0, @0},\n};");
    same("C++: a size with a name", edited("int m[R][C] = {{1, 2@}, {3, 4}};", "cpp", kColAfter), "int m[R][C] = {{1, 2, @0}, {3, 4, 0}};\n! The number of columns is declared as C: change it there too");
    same("C++: std::array", edited("std::array<std::array<int, 2>, 2> m = {{{1, 2@}, {3, 4}}};", "cpp", kBelow), "std::array<std::array<int, 2>, 3> m = {{{1, 2}, {0, @0}, {3, 4}}};");
    same("C++: std::array, all its brackets", edited("std::array<std::array<int, 2>, 2> m = {{ {{1, 2@}}, {{3, 4}} }};", "cpp", kColBefore), "std::array<std::array<int, 3>, 2> m = {{ {{1, @0, 2}}, {{3, 0, 4}} }};");
    same("C++: std::array, a row", edited("std::array<std::array<int, 2>, 2> m{{ {{1, 2@}}, {{3, 4}} }};", "cpp", kBelow), "std::array<std::array<int, 2>, 3> m{{ {{1, 2}}, {{0, @0}}, {{3, 4}} }};");
    same("C++: Eigen's", edited("Eigen::Matrix<double, 2, 2> m{{1.0, 2.0@}, {3.0, 4.0}};", "cpp", kColAfter), "Eigen::Matrix<double, 2, 3> m{{1.0, 2.0, @0}, {3.0, 4.0, 0}};");
    same("C++: one list", edited("int v[3] = {1, 2@, 3};", "cpp", kColAfter), "int v[4] = {1, 2, @0, 3};");
    same("C++: comments", edited("int m[2][2] = {\n    {1, 2}, // a, {b\n    {3, /* , */ 4@} /* c */\n};", "cpp", kLeft), "int m[2][2] = {\n    {2, 1}, // a, {b\n    {4@, /* , */ 3} /* c */\n};");
    same("C++: characters and strings", edited("char m[2][2] = {{'{', 'a'@}, {',', '\\''}};", "cpp", kColAfter), "char m[2][3] = {{'{', 'a', @'\\0'}, {',', '\\'', '\\0'}};");
    same("C++: separators in numbers", edited("int m[1][2] = {{1'000, 2@}};", "cpp", kLeft), "int m[1][2] = {{2@, 1'000}};");
    same("C++: a macro's lines", edited("#define M { \\\n    {1, 2@}, \\\n    {3, 4} }\n", "cpp", kBelow), "#define M { \\\n    {1, 2}, \\\n    {0, @0}, \\\n    {3, 4} }\n");
    same("C++: in a function", edited("void f() {\n    int m[2][2] = {{1, 2}, {3@, 4}};\n    g();\n}", "cpp", kUp), "void f() {\n    int m[2][2] = {{3@, 4}, {1, 2}};\n    g();\n}");
    same("C++: code is no matrix", edited("void f() { g(1, @2); }", "cpp", kLeft), "none");
    same("C++: three deep: the plane's size grows", edited("int m[2][1][2] = {{{1, 2@}}, {{3, 4}}};", "cpp", kColAfter), "int m[2][1][3] = {{{1, 2, @0}}, {{3, 4, 0}}};");

    // Two more ways to write one.
    same("Rust: its type's sizes", edited("let m: [[i32; 2]; 2] = [[1, 2@], [3, 4]];", "rust", kColAfter), "let m: [[i32; 3]; 2] = [[1, 2, @0], [3, 4, 0]];");
    same("Lua", edited("m = {{1, 2@}, {3, 4}} -- {", "lua", kDelCol), "m = {{@1}, {3}} -- {");
}

// Every edit at every cell of matrices of many sizes, written in many ways:
// the numbers left, in the order of the text, are those of the same edit
// made to a plain grid, and the comments are all still there.
void every_way() {
    using Grid = std::vector<std::vector<int>>;
    struct Way {
        const char* language;
        const char *open, *row_open, *sep, *row_close, *between, *last, *close;
    };
    const Way ways[] = {
        {"python", "a = [", "[", ", ", "]", ", ", "", "]\n"},
        {"python", "a = [\n  ", "[ ", ",", " ]", ",  # x\n  ", ",  # x\n", "]\n"},
        {"python", "a = [", "[", " , ", "]", ",\n     ", "", "]"},
        {"python", "a = [", "[\n    ", ",\n    ", "\n  ]", ", ", "", "]"},
        {"cpp", "int m[][9] = {", "{", ", ", "}", ", // x\n", " // x\n", "};"},
        {"cpp", "auto m = X{{\n", "{{", ",", "}}", "\n  /* x */ ,", "", "}};"},
        {"cpp", "#define M {\\\n", "{", ", ", "}", ", \\\n  ", " \\\n", "}\n"},
        {"matlab", "A = [", "", " ", "", "; ", "", "];"},
        {"matlab", "A = [", "", ", ", "", " % x\n     ", " % x\n", "];"},
        {"matlab", "A = [ ...\n", "  ", "  ", "", ";\n", ";\n", "];"},
        {"rust", "let m = [", "[", ", ", "]", ",\n", ",", "];"},
    };
    const TableEdit edits[] = {kLeft, kRight, kUp, kDown, kColBefore, kColAfter, kAbove, kBelow, kDelCol, kDelRow};
    int made = 0;
    for (const Way& w : ways)
        for (size_t rows = 1; rows <= 4; ++rows)
            for (size_t cols = 1; cols <= 4; ++cols)
                for (size_t row = 0; row < rows; ++row)
                    for (size_t col = 0; col < cols; ++col)
                        for (const TableEdit& e : edits) {
                            Grid g(rows, std::vector<int>(cols));
                            std::string text = w.open;
                            size_t at = 0;
                            for (size_t r = 0; r < rows; ++r) {
                                text += w.row_open;
                                for (size_t c = 0; c < cols; ++c) {
                                    g[r][c] = static_cast<int>((r * 7 + c * 5) % 3 == 0 ? r * 10 + c + 101 : r * 10 + c + 11);
                                    if (r == row && c == col) at = text.size() + (c ? std::string(w.sep).size() : 0);
                                    text += (c ? w.sep : "") + std::to_string(g[r][c]);
                                }
                                text += std::string(w.row_close) + (r + 1 < rows ? w.between : w.last);
                            }
                            text += w.close;
                            const TableResult t = matrix_edit(text, at, *matrix_syntax(w.language), e);
                            const size_t n = e.column ? cols : rows, i = e.column ? col : row;
                            const bool cannot = (e.op == TableOp::kMove && (e.after ? i + 1 == n : i == 0)) || (e.op == TableOp::kDelete && n == 1);
                            if (!t.found || t.why.empty() == cannot) {
                                same("an edit there is, or is not, in " + text, t.found ? t.why : "not found", cannot ? "a reason" : "");
                                continue;
                            }
                            if (cannot) continue;
                            auto change = [&](auto& v, auto fresh) {
                                const auto it = v.begin() + static_cast<std::ptrdiff_t>(i);
                                if (e.op == TableOp::kMove) std::iter_swap(it, e.after ? it + 1 : it - 1);
                                else if (e.op == TableOp::kInsert) v.insert(e.after ? it + 1 : it, fresh);
                                else v.erase(it);
                            };
                            if (e.column)
                                for (std::vector<int>& r : g) change(r, 0);
                            else change(g, std::vector<int>(cols, 0));
                            std::string want, got;
                            for (const std::vector<int>& r : g)
                                for (const int v : r) want += std::to_string(v) + " ";
                            const std::string now = apply_changes(text, t.changes);
                            const size_t from = now.find('=') == std::string::npos ? 0 : now.find('=');
                            for (size_t k = from; k < now.size(); ++k) {
                                if (now[k] >= '0' && now[k] <= '9') got += now[k];
                                else if (!got.empty() && got.back() != ' ') got += ' ';
                            }
                            if (got != want) same("the numbers of\n" + text + "\nas\n" + now, got, want);
                            // Nothing but a row's own comment is lost, and the text around it is as it was.
                            const auto notes = [](const std::string& s) { return std::ranges::count(s, 'x'); };
                            const auto lost = notes(text) - notes(now);
                            if (lost < 0 || lost > (e.op == TableOp::kDelete && !e.column ? 1 : 0)) same("the comments of\n" + text, now, "");
                            ++made;
                        }
    if (made < 5000) same("edits made", std::to_string(made), "5000 or more");
}

}  // namespace

int main() {
    every_way();
    alignment();
    sequences();
    arithmetic();
    markdown();
    matrices();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
