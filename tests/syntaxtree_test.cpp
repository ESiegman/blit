// Compilers' syntax trees read and linked to their source (syntaxtree.hpp),
// Clang's and GCC's through the one interface. The dumps in tests/ir are
// real, of tests/ir/sum.cpp and forms.cpp: *.cpp.ast is Clang 22's
// (-Xclang -ast-dump), *.cpp.original GCC 16's (-fdump-tree-original-lineno).
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "ir.hpp"
#include "syntaxtree.hpp"

using namespace blit;

// (The adapters, which nothing else here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded clang_ast_ir, gcc_tree_ir;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&clang_ast_ir, &gcc_tree_ir};

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string dir = "tests/ir";

static std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

// A dump as its tab has it, beside its source.
struct Tree {
    std::string source;
    SourceCode code;
    IrShown shown;
    std::vector<std::string> lines;

    Tree(const std::string& lang, const std::string& dump, std::string src, bool places = false, const std::string& path = "/home/x/sum.cpp") : source(std::move(src)), code(source) {
        shown = ir_adapter(lang)->tree(dump, path, source, places);
        std::istringstream in(shown.text);
        for (std::string l; std::getline(in, l);) lines.push_back(l);
        check(lang + ": a line and a piece of the source for each node", std::to_string(shown.line.size()) + " " + std::to_string(shown.span.size()), std::to_string(lines.size()) + " " + std::to_string(lines.size()));
    }
    u32 offset(IrPlace p) const { return code.offset(p.line, p.col + 1); }
    std::string trimmed(size_t k) const { return lines[k].substr(lines[k].find_first_not_of(' ')); }
    std::string piece(size_t k) const {
        const IrSpan& s = shown.span[k];
        if (!s.from.line) return "none";
        const u32 a = offset(s.from), b = offset(s.to);
        if (a == SourceCode::kNone || b == SourceCode::kNone || a >= b) return "wrong";
        return (s.own ? "" : "^") + source.substr(a, b - a);
    }
    // The pieces of the nodes that start so, one after another.
    std::string of(const std::string& text, size_t most = 1) const {
        std::string out;
        for (size_t k = 0; k < lines.size() && most; ++k)
            if (trimmed(k).starts_with(text)) out += (out.empty() ? "" : " | ") + piece(k), --most;
        return out.empty() ? "no line" : out;
    }
    // What is lit with the cursor `into` bytes into the first `text` of the source.
    std::string at(const std::string& text, size_t into = 0) const {
        std::string out;
        for (const u32 k : ir_nodes_at(shown.span, code.place(static_cast<u32>(source.find(text) + into)))) out += (out.empty() ? "" : " | ") + trimmed(k);
        return out;
    }
    // What holds of every tree: pieces that are in the text, an own one inside every
    // own one around it, and a node found again from the start of its piece.
    void sound(const std::string& what, bool nested) const {
        std::vector<size_t> above;
        for (size_t k = 0; k < lines.size(); ++k) {
            const IrSpan& s = shown.span[k];
            if (piece(k) == "wrong") check(what + ": " + lines[k], piece(k), "a piece of the source");
            const size_t depth = lines[k].find_first_not_of(' ') / 2;
            above.resize(std::min(above.size(), depth));
            if (nested && s.own)
                for (const size_t p : above)
                    if (shown.span[p].own && (s.from < shown.span[p].from || shown.span[p].to < s.to)) check(what + ": " + lines[k], piece(k), "inside " + piece(p));
            above.push_back(k);
            if (s.own && !std::ranges::contains(ir_nodes_around(shown.span, s), static_cast<u32>(k))) check(what + ": " + lines[k], "not found", "found from its own piece");
        }
    }
};

static void source_code() {
    const std::string text = "int a = b->c(1'000, \"x)\", R\"(;})\") >> 2; // )\nif (x) { y[3]++; }\n/* } */ f<g<h>>(0x1e+3, 1e+3);";
    const SourceCode c(text);
    auto word = [&](const std::string& w) { return c.token_at(static_cast<u32>(text.find(w))); };
    check("a number with quotes in it", std::string(c.word(word("1'000"))), "1'000");
    check("a string", std::string(c.word(word("\"x)\""))), "\"x)\"");
    check("a raw one", std::string(c.word(word("R\""))), "R\"(;})\"");
    check("brackets match past strings", std::to_string(c.tokens()[c.tokens()[word("(1'")].match].at), std::to_string(text.find(" >> 2") - 1));
    check("a statement's end", text.substr(0, c.statement_end(0)), text.substr(0, text.find("; //")));
    check("a hexadecimal number's e is a digit", std::string(c.word(word("0x1e"))), "0x1e");
    check("another's is not", std::string(c.word(c.token_at(static_cast<u32>(text.find(" 1e+3") + 1)))), "1e+3");
    check("two templates' ends are two", std::to_string(c.end_of(static_cast<u32>(text.find(">>(")))), std::to_string(text.find(">>(") + 1));
    const IrPlace p = c.place(static_cast<u32>(text.find("y[3]")));
    check("a place", std::to_string(p.line) + ":" + std::to_string(p.col), "2:9");
    check("and back", std::to_string(c.offset(2, 10)), std::to_string(text.find("y[3]")));
    check("past a line's end is no place", std::to_string(c.offset(2, 400) == SourceCode::kNone), "1");
}

static void clang() {
    const Tree t("clang-ast", file("sum.cpp.ast"), file("sum.cpp"));
    t.sound("Clang", true);
    check("only what this file declares, not its header's nor the compiler's own", t.trimmed(0) + " | " + std::to_string(std::ranges::count_if(t.lines, [](const std::string& l) { return l[0] != ' '; })), "LinkageSpecDecl C | 5");
    check("no address is left", std::to_string(t.shown.text.contains("0x")), "0");
    check("a function", t.of("FunctionDecl total").substr(0, 33), "int total(const Point* p, int n) ");
    check("an operator's node", t.of("BinaryOperator 'int' '*'", 2), "p.x * p.x | p.y * p.y");
    check("a statement on several lines", t.of("ForStmt"), "for (int i = 0; i < n; ++i) {\n        if (p[i].x > 0) s += clip(norm(p[i]));\n    }");
    check("a part that is not there has its parent's piece", t.of("<<<NULL>>>").substr(0, 5), "^for ");
    check("the cursor on a name: its use, and what the compiler put around it", t.at("n; ++i"), "ImplicitCastExpr 'int' <LValueToRValue> | DeclRefExpr 'int' lvalue ParmVar #8 'n' 'int'");
    check("after it, its end", t.at("n; ++i", 1), "ImplicitCastExpr 'int' <LValueToRValue> | DeclRefExpr 'int' lvalue ParmVar #8 'n' 'int'");
    check("on an operator: the whole expression", t.at("< n;"), "BinaryOperator 'bool' '<'");
    check("on a keyword: its statement", t.at("return s;"), "ReturnStmt");
    check("on nothing of the tree's", t.at("// What"), "");

    const Tree f("clang-ast", file("forms.cpp.ast"), file("forms.cpp"), false, "/home/x/forms.cpp");
    f.sound("Clang, forms", true);
    check("a macro's inside is its statement's", f.of("ConditionalOperator"), "^return MAX(k, 3) + 1");
    check("what it is given is where it is written", f.of("IntegerLiteral 'int' 3", 1), "3");
    check("a function after a macro of this file's", f.of("FunctionDecl #8 used call").substr(0, 15), "EXPORT int call");
    check("a template and what it was made into, both", f.at("get() const"), "CXXMethodDecl #3 get 'T () const' implicit-inline | CXXMethodDecl #5 used get 'int () const' implicit_instantiation implicit-inline instantiated_from #3");

    const Tree p("clang-ast", file("sum.cpp.ast"), file("sum.cpp"), true);
    check("its places, asked for", std::to_string(p.shown.text.contains("ReturnStmt <10:5, 10:33>")), "1");

    // A macro whose text is in this file's own #define: from where it is used to the statement's end.
    const std::string src = "#define ONE 1\nint a = ONE; int b;\n";
    const Tree m("clang-ast", "TranslationUnitDecl 0x5500 <<invalid sloc>> <invalid sloc>\n|-VarDecl 0x55aa01 <a b.cpp:2:1, line:1:13> line:2:5 a 'int' cinit\n| `-IntegerLiteral 0x55aa02 <line:1:13> 'int' 1\n`-VarDecl 0x55aa03 <line:2:14, col:18> col:18 b 'int'\n", src, false, "/x/a b.cpp");
    check("it ends in a macro", m.of("VarDecl a") + " | " + m.of("IntegerLiteral") + " | " + m.of("VarDecl b"), "int a = ONE | ^int a = ONE | int b");
}

static void gcc() {
    const Tree t("gcc-tree", file("sum.cpp.original"), file("sum.cpp"));
    t.sound("GCC", false);
    check("this file's functions, not its header's", std::to_string(std::ranges::count_if(t.lines, [](const std::string& l) { return l[0] != ' '; })) + " " + t.trimmed(0), "2 function norm 'int norm(const Point&)'");
    check("a function, from its line to its last brace", t.of("function total").substr(0, 33) + "..." + std::to_string(t.of("function total").ends_with("return s;\n}")), "int total(const Point* p, int n) ...1");
    check("an operator's node", t.of("* (int) p->", 2), "p.x * p.x | p.y * p.y");
    check("a sum, all of it", t.of("+ (int) p->x"), "p.x * p.x + p.y * p.y");
    check("a call", t.of("call norm"), "norm(p[i])");
    check("a variable, with what it starts as", t.of("variable #1 s"), "s = 0");
    check("no variable twice", std::to_string(std::ranges::count_if(t.lines, [](const std::string& l) { return l.contains("variable"); })), "2");
    check("a loop as GCC has it: a goto, a label, an if", t.of("goto") + " | " + t.of("if") + " | " + t.of("< i < n"), "for | if (p[i].x > 0) s += clip(norm(p[i])) | i < n");
    check("nothing it could not read", t.of("other"), "no line");
    check("the cursor on a name", t.at("n; ++i"), "name n");
    check("on an operator", t.at("< n;"), "if | < i < n");
    check("on a member", t.at("x > 0"), "member (p + (sizetype) ((long unsigned int) i * 8))->x");
    check("on a return", t.at("return s;"), "return");
    check("above the functions", t.at("struct Point"), "");

    const Tree f("gcc-tree", file("forms.cpp.original"), file("forms.cpp"), false, "/home/x/forms.cpp");
    f.sound("GCC, forms", false);
    check("nothing in the other forms either", f.of("other"), "no line");
    check("a case, a macro's use", f.of("case 0") + " | " + f.of("max_expr"), "case kOne | MAX(k, 3)");
    check("a lambda's body", f.of("+ (int) x + y"), "x + y");
    check("a call of one", f.of("call call(int)::<lambda(int)>::operator()"), "add(2)");
    check("a pointer to a function, declared", f.of("variable f"), "(*f)(int) = &call");
    check("one choice in another", f.of("?: p == 0B"), "p == nullptr || *p < 3 ? -(int)d : ~a[0]");
    check("an array's element", f.of("++ a[0]++") + " | " + f.of("index a[2]"), "a[0]++ | a[2]");
    check("an initializer's parts", f.of("constructor") + " | " + f.of("constant 2"), "{1, 2, 3} | 2");

    // A GCC that writes no places: its tree, and why nothing is linked.
    const Tree old("gcc-tree", "\n;; Function int twice(int) (null)\n;; enabled by -tree-original\n\n\nreturn <retval> = x * 2;\n\n\n;; Function int other(int) (null)\n;; enabled by -tree-original\n\n\nreturn <retval> = 1;\n\n", "int twice(int x) { return 2 * x; }\n");
    check("no places: said, and only the functions the file has", old.trimmed(0).substr(0, 41) + " | " + old.trimmed(1) + " | " + std::to_string(old.lines.size()), "// This GCC does not write where its node | function twice 'int twice(int)' | 8");
    check("what cannot be read is one node, and the rest goes on",
          join(Tree("gcc-tree", ";; Function f (null)\n\n{\n  [sum.cpp:1:1] what is this, %% then;\n  [sum.cpp:1:1] f (1);\n}\n", "f(1);\n").lines), "function f   block     other what is this, %% then     call f (1)       constant 1");
}

// The tab's text read back, as any language is: colours, folds, names.
static void reading() {
    for (const auto& [lang, name] : {std::pair<std::string, std::string>{"clang-ast", "sum.cpp.ast"}, {"gcc-tree", "sum.cpp.original"}}) {
        const Tree t(lang, file(name), file("sum.cpp"));
        const TextReader* r = text_reader(lang);
        const TextRead got = r->read(t.shown.text);
        const IrText& ir = *static_cast<const IrText*>(got.facts.get());
        check(lang + ": the first word is its kind", r->styles[got.style[0] - 1u], "keyword");
        std::string undefined, folds;
        for (const IrThing& th : ir.things)
            if (th.def == ~0u || !th.uses) undefined += " " + th.name;
        check(lang + ": every number is defined, and used", undefined, "");
        // (Each node with others under it folds them, and nothing else does.)
        auto indent = [&](size_t k) { return k < t.lines.size() ? t.lines[k].find_first_not_of(' ') : 0; };
        size_t parents = 0;
        for (size_t k = 0; k + 1 < t.lines.size(); ++k) parents += indent(k + 1) > indent(k);
        for (const SyntaxFold& f : got.shape.folds)
            if (indent(f.header + 1) <= indent(f.header) || indent(f.last) <= indent(f.header) || indent(f.last + 1) > indent(f.header)) folds += " " + std::to_string(f.header);
        check(lang + ": its folds", folds + " " + std::to_string(got.shape.folds.size()), " " + std::to_string(parents));
        std::vector<std::string> outline;
        for (const SyntaxScope& s : got.shape.scopes) outline.push_back(s.name);
        check(lang + ": its outline", join(outline), lang == "gcc-tree" ? "norm total" : "printf norm total");
        for (size_t k = 1; k < got.off.size(); ++k)
            if (got.off[k] <= got.off[k - 1]) check(lang + ": its colours in order", std::to_string(got.off[k]), "more than " + std::to_string(got.off[k - 1]));
    }
}

// A dump cut short anywhere (a compiler killed), or beside another text, is read all the same.
static void cut_short() {
    const std::string src = file("forms.cpp");
    for (const auto& [lang, name] : {std::pair<std::string, std::string>{"clang-ast", "forms.cpp.ast"}, {"gcc-tree", "forms.cpp.original"}}) {
        const std::string whole = file(name);
        const IrAdapter& a = *ir_adapter(lang);
        size_t wrong = 0;
        for (size_t n = 0; n < whole.size(); n += 1 + whole.size() / 1500) {
            for (const std::string& dump : {whole.substr(0, n), whole.substr(0, n / 2) + whole.substr(n)}) {
                const IrShown v = a.tree(dump, "forms.cpp", src, false);
                wrong += v.line.size() != v.span.size();
                (void)text_reader(lang)->read(v.text);
            }
            wrong += !a.tree(whole, "forms.cpp", src.substr(0, src.size() * n / whole.size()), false).text.starts_with(lang == "gcc-tree" ? "function" : "");
        }
        check(lang + ": cut short anywhere", std::to_string(wrong), "0");
        check(lang + ": nothing at all", a.tree("", "forms.cpp", src, false).text, "");
    }
    check("brackets without end", std::to_string(ir_adapter("gcc-tree")->tree(";; Function f (null)\n[a.c:1:1] f " + std::string(100000, '('), "a.c", "f(", false).span.empty()), "0");
}

// Nodes very deep in one another (a sum of thousands) end in one read whole, not in the stack's end.
static void very_deep() {
    std::string sum = "x", calls;
    for (int k = 0; k < 5000; ++k) sum += " + x", calls += "f (";
    const Tree t("gcc-tree", ";; Function f (null)\n[a.c:1:1] " + sum + ";\n[a.c:1:1] " + calls + "1" + std::string(5000, ')') + ";\n[a.c:1:1] g (2);\n", "f(x);", false, "a.c");
    check("what follows them is read", join({t.trimmed(t.lines.size() - 2), t.trimmed(t.lines.size() - 1)}), "call g (2) constant 2");
}

static void commands() {
    std::string names, irs;
    for (const IrChoice& c : ir_choices(true)) names += (names.empty() ? "" : " | ") + c.name();
    check("the trees there are", names, "Clang syntax tree | GCC syntax tree");
    check("none of them among the IRs", std::to_string(ir_choices(false).size()), "0");
    const std::vector<std::string> command{"riscv64-unknown-elf-g++", "-DX=1", "-Wall", "-O1", "sum.cpp"};
    auto made = [&](const char* lang, const std::string& looked) { return join(ir_make_command({ir_adapter(lang), 0}, command, looked, {"-DY"})); };
    const std::string gnu = "@@ riscv64-unknown-elf-g++\nriscv64-unknown-elf-g++ (GCC) 16.1.0\nCopyright (C) 2026 Free Software Foundation, Inc.\n";
    check("GCC's by the file's own compiler", made("gcc-tree", gnu), "riscv64-unknown-elf-g++ -S -fdump-tree-original-lineno=stdout -o /dev/null -DX=1 -Wall -O1 sum.cpp -DY");
    check("Clang's by one for its target", made("clang-ast", gnu + "@@ clang++-22\nclang version 22.1.8\n"), "clang++-22 -fsyntax-only -fno-color-diagnostics -Xclang -ast-dump --target=riscv64-unknown-elf -DX=1 -O1 sum.cpp -DY");
    check("none there", made("clang-ast", gnu), "");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc > 1) dir = argv[1];
    source_code();
    clang();
    gcc();
    reading();
    cut_short();
    very_deep();
    commands();
    if (failed) std::printf("%d failed\n", failed);
    else std::puts("ok");
    return failed ? 1 : 0;
}
