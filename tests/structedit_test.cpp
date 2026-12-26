// Edits by structure (structedit.hpp) and the language facts they rest on
// (codetext.hpp): each case a text with the cursor in it (§) and the text
// after, in C++, Python, SystemVerilog and MATLAB, and a few of the others.
#include "structedit.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace blit;

namespace {

int fails = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    ++fails;
    std::printf("FAIL %s\n", what.c_str());
}

constexpr std::string_view kMark = "\xC2\xA7";  // §

std::string shown(std::string text, u64 cursor) { return text.insert(std::min<size_t>(cursor, text.size()), kMark); }

// The text with its marks taken out, and where they were.
std::string unmarked(std::string text, std::vector<u64>* at) {
    for (size_t i; (i = text.find(kMark)) != std::string::npos;) {
        at->push_back(i);
        text.erase(i, kMark.size());
    }
    return text;
}

// Statements for a test with no tree: `items`, each a piece of the text (its first place), one block.
using Blocks = std::vector<std::vector<std::string>>;

StructText made(const std::string& text, u64 cur, const char* lang, const Blocks& blocks = {}) {
    StructText in;
    in.text = text;
    in.cur = cur;
    in.style = &code_style(lang);
    if (!blocks.empty())
        in.statements = [&text, blocks](u64, std::vector<CodeStatements>* out) {
            for (const std::vector<std::string>& b : blocks) {
                CodeStatements s;
                for (const std::string& i : b) {
                    const bool fixed = i.starts_with('!');
                    const std::string what = fixed ? i.substr(1) : i;
                    s.items.push_back({text.find(what), text.find(what) + what.size(), fixed});
                }
                out->push_back(std::move(s));
            }
            return true;
        };
    return in;
}

template <class F>
void edit(const char* name, const char* lang, const std::string& before, const std::string& after, F&& fn, const Blocks& blocks = {}) {
    std::vector<u64> at;
    const std::string text = unmarked(before, &at);
    const StructPlan p = fn(made(text, at.empty() ? 0 : at[0], lang, blocks), at);
    std::string got = p.ok ? std::string(text).replace(p.lo, p.hi - p.lo, p.with) : "(" + p.why + ")";
    if (p.ok && after.find(kMark) != std::string::npos) got = shown(got, p.cursor);
    if (got != after) {
        ++fails;
        std::printf("FAIL %s (%s)\n--- got\n%s\n--- wanted\n%s\n", name, lang, got.c_str(), after.c_str());
    }
}
void next(const char* name, const char* lang, const std::string& before, const std::string& after, const Blocks& blocks = {}) {
    edit(name, lang, before, after, [](const StructText& in, const auto&) { return swap_items(in, true); }, blocks);
}
void prev(const char* name, const char* lang, const std::string& before, const std::string& after, const Blocks& blocks = {}) {
    edit(name, lang, before, after, [](const StructText& in, const auto&) { return swap_items(in, false); }, blocks);
}
// Split, and joined again: back to what it was.
void split(const char* name, const char* lang, const std::string& one, const std::string& many, bool back = true) {
    edit(name, lang, one, many, [](const StructText& in, const auto&) { return split_or_join(in); });
    if (back) edit(name, lang, many, one, [](const StructText& in, const auto&) { return split_or_join(in); });
}
void block(const char* name, const char* lang, const std::string& before, const std::string& after, const char* header = "") {
    edit(name, lang, before, after, [&](const StructText& in, const std::vector<u64>& at) { return block_add(in, at[0], at.size() > 1 ? at[1] : at[0], header); });
}
void unblock(const char* name, const char* lang, const std::string& before, const std::string& after, u32 count = 1) {
    edit(name, lang, before, after, [&](const StructText& in, const auto&) { return block_remove(in, count); });
}

std::string folds(const std::string& text, const char* lang, CodeFold what) {
    std::string out;
    for (const auto& [a, b] : code_folds(text, code_style(lang), what)) out += (out.empty() ? "" : " ") + std::to_string(a + 1) + "-" + std::to_string(b + 1);
    return out;
}

void swaps() {
    next("argument", "cpp", "f(§a, b, c);", "f(b, §a, c);");
    prev("argument back", "cpp", "f(a, b§b, c);", "f(b§b, a, c);");
    next("on its comma", "cpp", "f(a§, b);", "f(b, a§);");
    next("the last stays", "cpp", "f(a, §b);", "(Nothing after it in the list to swap with)");
    prev("the first stays", "cpp", "f(§a, b);", "(Nothing before it in the list to swap with)");
    next("a call inside, one argument: the outer list", "cpp", "f(g(§x), y);", "f(y, g(§x));");
    next("template arguments", "cpp", "std::map<§int, std::pair<A, B>> m;", "std::map<std::pair<A, B>, §int> m;");
    next("a parameter with a template type", "cpp", "void f(std::map<int, char> §m, int n);", "void f(int n, std::map<int, char> §m);");
    next("less than is not a template", "cpp", "f(§a < b, c > d);", "f(c > d, §a < b);");
    next("commas in strings and characters", "cpp", "f(§\"a, (\", ',', R\"x(,)\")x\", 1'000);", "f(',', §\"a, (\", R\"x(,)\")x\", 1'000);");
    next("a comment before an argument goes along", "cpp", "f(§/* n= */ 1, 2);", "f(2, §/* n= */ 1);");
    next("comments at line ends go along", "cpp", "f(\n    §a,  // one\n    b   // two\n);", "f(\n    b,  // two\n    §a   // one\n);");
    next("one comment", "cpp", "f(\n    §a,  // one\n    b\n);", "f(\n    b,\n    §a  // one\n);");
    prev("one comment, the last's", "cpp", "f(\n    a,\n    §b  // two\n);", "f(\n    §b,  // two\n    a\n);");
    next("no room for the comment: it stays", "cpp", "f(§a,  // one\n  b);", "f(b,  // one\n  §a);");
    next("an #if in the list", "cpp", "f(§a,\n#if X\n  b,\n#endif\n  c);", "(The list has lines for the preprocessor in it: nothing moved)");
    next("a list's item", "python", "x = [§1, (2, 3), {4: 5}]", "x = [(2, 3), §1, {4: 5}]");
    next("a dict's", "python", "x = {§'a': f(1, 2), 'b': 2}", "x = {'b': 2, §'a': f(1, 2)}");
    next("a lambda's commas are its own", "python", "sort(§key=lambda a, b: a, x=1)", "sort(x=1, §key=lambda a, b: a)");
    next("a string of three quotes", "python", "f(§\"\"\"a, \"b\", c\"\"\", 'it''s')", "f('it''s', §\"\"\"a, \"b\", c\"\"\")");
    next("a hash in a string", "python", "f(§'#', 2)  # (a, b)", "f(2, §'#')  # (a, b)");
    next("a concatenation", "systemverilog", "assign x = {§a, 8'hFF, b[3:0]};", "assign x = {8'hFF, §a, b[3:0]};");
    next("a pattern", "systemverilog", "x = '{§a, '0};", "x = '{'0, §a};");
    next("ports", "systemverilog", "sub u(§.a(x), .b(y));", "sub u(.b(y), §.a(x));");
    next("events", "systemverilog", "always_ff @(§posedge clk or negedge rst_n)", "always_ff @(negedge rst_n or §posedge clk)");
    next("a row's elements", "matlab", "x = [1, §2, 3; 4 5 6];", "x = [1, 3, §2; 4 5 6];");
    next("elements parted by blanks", "matlab", "x = [§a' -1 b + 2 'c d'];", "x = [-1 §a' b + 2 'c d'];");
    next("rows of one element", "matlab", "x = [§1; 2; 3];", "x = [2; §1; 3];");
    next("a handle in a cell", "matlab", "c = {§@(x) x + 1, 'it''s, so'};", "c = {'it''s, so', §@(x) x + 1};");
    next("a transpose is no quote", "matlab", "f(§a', b')", "f(b', §a')");
    next("arguments carried on", "matlab", "f(§a, ...\n  b)", "f(b, ...\n  §a)");
    next("CMake's, parted by blanks", "cmake", "add_library(§one two three)", "add_library(two §one three)");
    next("a for's parts are no list", "cpp", "for (§a; b; c) {}", "(No list at the cursor, and telling statements apart takes the language's grammar, which is not installed or not ready)");

    // Statements, which the tree knows.
    const Blocks two{{"a = 1;", "b = 2;"}};
    next("a statement", "cpp", "    §a = 1;\n    b = 2;\n", "    b = 2;\n    §a = 1;\n", two);
    prev("a statement back", "cpp", "    a = 1;\n    b = §2;\n", "    b = §2;\n    a = 1;\n", two);
    next("from its indentation", "cpp", "  §  a = 1;\n    b = 2;\n", "    b = 2;\n    §a = 1;\n", two);
    next("on one line", "cpp", "{ §a = 1; b = 2; }", "{ b = 2; §a = 1; }", two);
    next("with its comments", "cpp", "    // of a\n    §a = 1;  // one\n\n    /* of b,\n       more */\n    b = 2;\n",
         "    /* of b,\n       more */\n    b = 2;\n\n    // of a\n    §a = 1;  // one\n", two);
    next("from the comment over it", "cpp", "    // §of a\n    a = 1;\n    b = 2;\n", "    b = 2;\n    // §of a\n    a = 1;\n", two);
    next("an empty line is no statement", "cpp", "    a = 1;\n§\n    b = 2;\n", "(No list and no statement at the cursor)", two);
    next("nothing passes a label", "cpp", "    §a = 1;\npublic:\n    b = 2;\n", "(Nothing after this statement to swap with)", {{"a = 1;", "!public:", "b = 2;"}});
    next("a type and its ;", "cpp", "§struct A { int x; };\nint b;\n", "int b;\n§struct A { int x; };\n", {{"struct A { int x; }", "int b;"}});
    next("a list in a statement comes first", "cpp", "f(§a, b);\nc();\n", "f(b, §a);\nc();\n", {{"f(a, b);", "c();"}});
    next("the name before it: the statement", "cpp", "§f(a, b);\nc();\n", "c();\n§f(a, b);\n", {{"f(a, b);", "c();"}});
    next("a condition of one: the statement", "cpp", "if (§x) { a(); }\nc();\n", "c();\nif (§x) { a(); }\n", {{"if (x) { a(); }", "c();"}});
    next("a statement in an argument", "cpp", "f([] { §a(); b(); }, c);", "f([] { b(); §a(); }, c);", {{"a();", "b();"}});
    next("Python's, parted by ;", "python", "§x = 1; y = 2\n", "y = 2; §x = 1\n", {{"x = 1", "y = 2"}});
    next("Python's, over a block", "python", "§x = 1\nif x:\n    y()\n    z()\n", "if x:\n    y()\n    z()\n§x = 1\n", {{"x = 1", "if x:\n    y()\n    z()"}});
    next("a block does not go into a line", "python", "a = 1; §x = 1\nif x:\n    y()\n", "(One of the two shares its line with another statement: nothing moved)",
         {{"a = 1", "x = 1", "if x:\n    y()"}});
    next("SystemVerilog's", "systemverilog", "  §assign x = 1;  // x\n  assign y = 2;\n", "  assign y = 2;\n  §assign x = 1;  // x\n", {{"assign x = 1;", "assign y = 2;"}});
    next("MATLAB's, the ; along", "matlab", "§x = 1;  % one\ny = 2\n", "y = 2\n§x = 1;  % one\n", {{"x = 1", "y = 2"}});
}

void lists() {
    split("a call", "cpp", "    f(§a, g(b, c), d);", "    f(\n        §a,\n        g(b, c),\n        d\n    );");
    split("braces", "cpp", "int x[] = {1, §2};", "int x[] = {\n    1,\n    §2\n};");
    split("Python: a comma after the last", "python", "x = f(a, §b)", "x = f(\n    a,\n    §b,\n)");
    split("a tuple of one keeps its comma", "python", "x = (§a,)", "x = (\n    §a,\n)");
    split("a call of one gets none", "python", "x = f(§a)", "x = f(\n    §a\n)");
    split("a macro's empty argument stays", "cpp", "F(§a,)", "F(\n    §a,\n)");
    split("ports", "systemverilog", "sub u(.a(x), §.b(y));", "sub u(\n    .a(x),\n    §.b(y)\n);");
    split("an argument left out", "systemverilog", "f(§a, , c);", "f(\n    §a,\n    ,\n    c\n);", false);
    split("events", "systemverilog", "always @(§posedge a or b)", "always @(\n    §posedge a or\n    b\n)");
    split("MATLAB's arguments", "matlab", "y = f(§a, 'b c');", "y = f( ...\n    §a, ...\n    'b c' ...\n);");
    split("a row", "matlab", "x = [§1, -2, 3];", "x = [ ...\n    §1, ...\n    -2, ...\n    3 ...\n];");
    split("a row parted by blanks", "matlab", "x = [§1 -2 3];", "x = [ ...\n    §1 ...\n    -2 ...\n    3 ...\n];");
    split("rows", "matlab", "x = [§1 2; 3 4];", "x = [\n    §1 2;\n    3 4\n];");
    split("CMake's", "cmake", "add_library(§one two)", "add_library(\n    §one\n    two\n)");
    split("the cursor in a call of one: the list it is in", "cpp", "f(g(§x), y);", "f(\n    g(§x),\n    y\n);");
    split("a condition is no list", "cpp", "if (§x) y();", "(No list at the cursor)", false);
    split("half split: split", "cpp", "f(a, §b,\n  c);", "f(\n    a,\n    §b,\n    c\n);", false);
    split("comments go with their items", "cpp", "f(§a,  // one\n  b);", "f(\n    §a,  // one\n    b\n);", false);
    split("a comment stops a join", "cpp", "f(\n    §a,  // one\n    b\n);", "(A comment in the list goes to its line's end: on one line it would take the rest with it)", false);
    split("an item's own lines move in", "python", "x = f(§a, {\n    1: 2,\n    3: 4,\n})", "x = f(\n    §a,\n    {\n        1: 2,\n        3: 4,\n    },\n)", false);
    split("lines in an item join too", "cpp", "f(\n    §a +\n        b,\n    c\n);", "f(§a + b, c);", false);
    split("a lambda keeps its lines", "cpp", "f(\n    §a,\n    [] {\n        b();\n    }\n);", "f(§a, [] {\n    b();\n});", false);
    split("rows by lines join with ;", "matlab", "x = [\n    §1 2\n    3 4\n];", "x = [§1 2; 3 4];", false);
    split("a string's lines stay", "python", "x = f(§a, \"\"\"b\nc\"\"\")", "x = f(\n    §a,\n    \"\"\"b\nc\"\"\",\n)", false);
    split("line ends as they are", "json", "[§1, {\"a\": 2}]", "[\n    §1,\n    {\"a\": 2}\n]");
}

void blocks() {
    block("begin and end", "systemverilog", "  §a <= 1;\n  b <= 2;§\n", "  §begin\n      a <= 1;\n      b <= 2;\n  end\n");
    block("under an if", "systemverilog", "  if (x)  // why\n    §a <= 1;\n  c;\n", "  if (x) §begin  // why\n    a <= 1;\n  end\n  c;\n");
    block("and before its else", "systemverilog", "  if (x)\n    §a <= 1;\n  else\n    b <= 1;\n", "  if (x) §begin\n    a <= 1;\n  end else\n    b <= 1;\n");
    block("under an always_ff", "systemverilog", "always_ff @(posedge clk)\n  §q <= d;\n", "always_ff @(posedge clk) §begin\n  q <= d;\nend\n");
    block("braces", "cpp", "if (f(x))\n    §a();\n", "if (f(x)) §{\n    a();\n}\n");
    block("braces on their own", "cpp", "    §a();\n    b§();\n", "    §{\n        a();\n        b();\n    }\n");
    block("Python's", "python", "    §x()\n    if y:\n        z()§\n", "    §if a > 1:\n        x()\n        if y:\n            z()\n", "if a > 1");
    block("MATLAB's", "matlab", "§x = 1;\ny = 2;§\n", "§for k = 1:3\n    x = 1;\n    y = 2;\nend\n", " for k = 1:3 ");
    block("no header", "matlab", "§x = 1;\n", "(A block here needs a header, such as \"if x\")");
    block("none in JSON", "json", "§{}\n", "(No words for a block are known for this language)");

    unblock("begin and end", "systemverilog", "  begin : lab\n    §a <= 1;\n    b <= 2;\n  end : lab\n  c;\n", "  §a <= 1;\n  b <= 2;\n  c;\n");
    unblock("under an if", "systemverilog", "  if (x) begin  // why\n    §a <= 1;\n  end\n  c;\n", "  if (x)§  // why\n    a <= 1;\n  c;\n");
    unblock("an else after it", "systemverilog", "  if (x) begin\n    §a <= 1;\n  end else begin\n    b <= 1;\n  end\n", "  if (x)§\n    a <= 1;\n  else begin\n    b <= 1;\n  end\n");
    unblock("on one line", "systemverilog", "if (x) begin §a; end", "if (x) §a;");
    unblock("the second out", "systemverilog", "begin\n  begin\n    §a;\n  end\nend\n", "§begin\n  a;\nend\n", 2);
    unblock("braces", "cpp", "if (x) {\n    §a();\n}\nb();\n", "if (x)§\n    a();\nb();\n");
    unblock("a function's stay", "cpp", "void f() {\n    §a();\n}\n", "(No block around the cursor)");
    unblock("Python's", "python", "def f():\n    if x:\n        a()\n\n        §b()\n    c()\n", "def f():\n    §a()\n\n    b()\n    c()\n");
    unblock("Python's, from its header", "python", "with §x:\n    a()\n", "§a()\n");
    unblock("with an else", "python", "if x:\n    §a()\nelse:\n    b()\n", "(The block has branches (an else, a case, a catch): left as it is)");
    unblock("a function's stays", "python", "def f():\n    §a()\n", "(No block around the cursor)");
    unblock("MATLAB's", "matlab", "x = 0;\nif a(end) > 1\n    §x = 1;\n    y = x(end);\nend\nz = 1;\n", "x = 0;\n§x = 1;\ny = x(end);\nz = 1;\n");
    unblock("MATLAB's with an else", "matlab", "if a\n    §x = 1;\nelse\n    x = 2;\nend\n", "(The block has branches (an else, a case, a catch): left as it is)");
    unblock("MATLAB's function stays", "matlab", "function f\n    §x = 1;\nend\n", "(No block around the cursor)");

    auto change = [](const char* header, const char* open, const char* close) {
        return [=](const StructText& in, const auto&) { return block_change(in, 1, header, open, close); };
    };
    edit("words to braces", "systemverilog", "if (x) begin : l\n  §a;\nend : l\n", "if (x) {\n  a;\n}\n", change("", "{ ", " }"));
    edit("a header", "python", "if x:\n    §a()\n", "while y:\n    a()\n", change("while y:", "", ""));
    edit("a header", "matlab", "if x\n    §a;\nend\n", "while y\n    a;\nend\n", change("while y", "", ""));
    edit("braces to words", "systemverilog", "if (x){a;}", "if (x) begin a; end",
         [](const StructText& in, const auto&) { return pair_to_block(in, 6, 7, 9, 10); });
}

void strings() {
    auto add = [](const StructText& in, const std::vector<u64>& at) { return format_add(in, at[0], at[1]); };
    edit("a word", "python", "x = §a§", "x = f\"a\"", add);
    edit("with quotes in it", "python", "x = §a[\"b\"]§", "x = f'a[\"b\"]'", add);
    edit("with both", "python", "x = §a\"b'c§", "x = f\"\"\"a\"b'c\"\"\"", add);
    edit("a string", "python", "x = §r'a'§", "x = fr'a'", add);
    edit("C++'s", "cpp", "x = §\"a {}\"§;", "x = std::format(\"a {}\");", add);
    edit("SystemVerilog's", "systemverilog", "x = §a \"b\"§;", "x = $sformatf(\"a \\\"b\\\"\");", add);
    edit("MATLAB's", "matlab", "x = §'a %d'§;", "x = sprintf('a %d');", add);
    edit("none in JSON", "json", "§a§", "(No string that takes values is known for this language)", add);
    auto to = [](const StructText& in, const auto&) { return string_to_format(in); };
    edit("a string made one", "python", "x = 'a §{b}'", "x = f'a §{b}'", to);
    edit("a string made one, the cursor on its character", "cpp", "x = \"a §b\";", "x = std::format(\"a §b\");", to);
    edit("already one", "python", "x = f'a §{b}'", "(The string takes values already)", to);
    edit("bytes", "python", "x = b'§a'", "(A string of bytes takes no values)", to);
    auto from = [](const StructText& in, const auto&) { return format_to_string(in, '"'); };
    edit("and back", "python", "x = f'§a'", "x = \"a\"", from);
    edit("raw stays raw", "python", "x = rf'§a'", "x = r\"a\"", from);
    edit("with that quote in it", "python", "x = f'§a[\"b\"]'", "(The string has that quote in it: left as it is)", from);
    edit("C++'s back", "cpp", "x = std::format(\"§a\");", "x = \"a\";", from);
    edit("from the call around it", "cpp", "x = st§d::format(\"a\");", "x = \"a\";", from);
    edit("and from its end", "cpp", "x = std::format(\"a\"§);", "x = \"a\";", from);
    edit("not another call's", "cpp", "x = std::§move(\"a\");", "(No string that takes values at the cursor)", from);
    edit("three quotes", "python", "x = f'''§a\nb'''", "x = \"\"\"a\nb\"\"\"", from);
}

void kinds() {
    check(folds("// a\n// b\nint x;  // c\n// d\n\n/* e\n   f */\n// g\n", "cpp", CodeFold::kComments) == "1-2 6-8", "comments, C++: " + folds("// a\n// b\nint x;  // c\n// d\n\n/* e\n   f */\n// g\n", "cpp", CodeFold::kComments));
    const std::string py = "\"\"\"Doc\nmore\n\"\"\"\nx = \"\"\"a\nb\"\"\"\ndef f():\n    \"\"\"One\n    two\"\"\"\n    # a\n    # b\n    f('''x\n''')\n";
    check(folds(py, "python", CodeFold::kComments) == "1-3 7-10", "comments, Python: " + folds(py, "python", CodeFold::kComments));
    check(folds("% a\n% b\nx = 1;\n%{\nc\n%}\ns = '% d';\n", "matlab", CodeFold::kComments) == "1-2 4-6", "comments, MATLAB: " + folds("% a\n% b\nx = 1;\n%{\nc\n%}\ns = '% d';\n", "matlab", CodeFold::kComments));
    check(folds("// a\n// b\nmodule m;\n", "systemverilog", CodeFold::kComments) == "1-2", "comments, SystemVerilog");
    const std::string pp = "#ifdef A\nint a;\n#if B\nint b;\n#endif\n#elif C\nint c;\nint d;\n#else\n// #endif\nint e;\n#endif\nint f;\n";
    check(folds(pp, "cpp", CodeFold::kBranches) == "3-4 1-5 6-8 9-11", "branches, C++: " + folds(pp, "cpp", CodeFold::kBranches));
    const std::string guard = "// h\n#ifndef H\n#define H\n#ifdef A\nint a;\n#endif\n#endif  // H\n";
    check(folds(guard, "cpp", CodeFold::kBranches) == "4-5", "a header's guard: " + folds(guard, "cpp", CodeFold::kBranches));
    const std::string sv = "`ifdef A\nassign a = 1;\n`elsif B\nassign a = 2;\n`else\nassign a = `X;\n`endif\n";
    check(folds(sv, "systemverilog", CodeFold::kBranches) == "1-2 3-4 5-6", "branches, SystemVerilog: " + folds(sv, "systemverilog", CodeFold::kBranches));
    check(folds("# if x:\n", "python", CodeFold::kBranches).empty(), "no branches, Python");
    check(folds("<p>it's</p>\n<!-- a\n  b\" -->\n<p>\n<!-- one -->\n", "html", CodeFold::kComments) == "2-3", "comments, HTML: " + folds("<p>it's</p>\n<!-- a\n  b\" -->\n<p>\n<!-- one -->\n", "html", CodeFold::kComments));
}

// The code alone: every byte in its place.
void uncommented() {
    const auto is = [](const char* lang, const std::string& text, const std::string& want) {
        const std::string got = code_uncommented(text, code_style(lang));
        check(got == want, std::string("uncommented, ") + lang + ": [" + got + "]");
    };
    is("cpp", "a /* b\n c */ d // e\nf", "a     \n      d     \nf");
    is("cpp", "s = \"// no\"; // \"yes", "s = \"// no\";        ");
    is("cpp", "'\"' // a\nL'\"' // b\n1'000 // c", "'\"'     \nL'\"'     \n1'000     ");
    is("cpp", "R\"x(// \" a\n)x\" /*b*/ c", "R\"x(      \n)x\"       c");
    is("cpp", "R\"(a", "R\"( ");
    is("cpp", "/*/ a */ b", "         b");
    is("python", "x = '# a' # b\n\"\"\"import c\n\"\"\"\nr'''d'''", "x = '# a'    \n\"\"\"        \n\"\"\"\nr''' '''");
    is("matlab", "a' % b\n%{\nfoo\n%}\n'100%' ... c\nd", "a'    \n  \n   \n  \n'100%' ...  \nd");
    is("systemverilog", "x = 8'hFF; // a\n\"/*\" y", "x = 8'hFF;     \n\"/*\" y");
    is("", "a // b", "a // b");
}

// Every byte in one token, whatever the text: none lost, none twice, and an end.
void lexed() {
    const std::string bits[] = {"'", "\"", "\"\"\"", "%{", "%}", "\n", "...", "\\", "R\"(", "/*", "*/", "<", ">", "(", "]", "{", "f'", "`", "a", " ", "\r\n", "#if", "end", ":", ";", ",", "\xC3\xA9"};
    u32 seed = 7;
    for (const char* lang : {"cpp", "python", "systemverilog", "matlab", "cmake", "rust", "javascript", "vhdl", "lua", ""}) {
        for (int round = 0; round < 400; ++round) {
            std::string t;
            for (int i = 0; i < 24; ++i) seed = seed * 1103515245u + 12345u, t += bits[(seed >> 16) % std::size(bits)];
            CodeLexer lex(t, code_style(lang));
            u64 at = 0;
            bool whole = true;
            for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd; k = lex.next()) whole = whole && k.s == at && k.e > k.s, at = k.e;
            check(whole && at == t.size(), std::string("every byte read, ") + lang);
            // And no edit of any of it goes outside the text.
            for (u64 cur = 0; cur <= t.size(); cur += 3) {
                const StructText in = made(t, cur, lang);
                for (const StructPlan& p : {swap_items(in, true), swap_items(in, false), split_or_join(in), block_add(in, cur, t.size(), "if x"), block_remove(in, 1), format_to_string(in, '"'), string_to_format(in)})
                    check(!p.ok || (p.lo <= p.hi && p.hi <= t.size() && p.cursor <= t.size() - (p.hi - p.lo) + p.with.size()), std::string("an edit in the text, ") + lang);
            }
            const std::string bare = code_uncommented(t, code_style(lang));
            check(bare.size() == t.size() && std::ranges::count(bare, '\n') == std::ranges::count(t, '\n'), std::string("every byte in its place, ") + lang);
            code_folds(t, code_style(lang), CodeFold::kComments);
            code_folds(t, code_style(lang), CodeFold::kBranches);
        }
    }
}

}  // namespace

int main() {
    swaps();
    lists();
    blocks();
    strings();
    kinds();
    uncommented();
    lexed();
    if (fails) return std::printf("%d failed\n", fails), 1;
    std::printf("ok\n");
    return 0;
}
