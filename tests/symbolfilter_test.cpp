// The outline's filter (src/editor/symbolfilter.*): what is public,
// protected and private as each language says it, which symbols a filter
// keeps (and what they are in), and the lines of those.
#include <cstdio>
#include <string>
#include <vector>

#include "../src/editor/symbolfilter.hpp"

using namespace blit;

static int failed = 0;
static void same(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAILED: %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// A symbol, by where its name is first after `from` in the text.
struct Say {
    const char* name;
    u8 kind;
    u32 depth;
    u32 first, last;
};
static std::vector<LspSymbol> symbols(const std::string& text, const std::vector<Say>& says) {
    std::vector<LspSymbol> out;
    for (const Say& s : says) {
        LspSymbol y;
        y.name = s.name, y.kind = s.kind, y.depth = s.depth;
        y.first_line = s.first, y.last_line = s.last;
        size_t at = 0;  // (on its first line or after)
        for (u32 l = 0; l < s.first; ++l) at = text.find('\n', at) + 1;
        const std::string bare = y.name.substr(0, y.name.find('('));
        y.offset = text.find(bare, at);
        y.line = 0;
        for (size_t i = 0; i < y.offset && i < text.size(); ++i) y.line += text[i] == '\n';
        out.push_back(y);
    }
    return out;
}
static std::string seen(const char* lang, const std::string& text, const std::vector<Say>& says) {
    std::string out;
    const std::vector<LspSymbol> syms = symbols(text, says);
    const std::vector<u8> vis = symbol_visibility(lang, text, syms);
    for (size_t i = 0; i < vis.size(); ++i) out += (i ? " " : "") + syms[i].name + (vis[i] == kVisPublic ? "+" : vis[i] == kVisProtected ? "#" : vis[i] == kVisPrivate ? "-" : "?");
    return out;
}

int main() {
    const std::string cpp =
        "class Widget : public Base {\n"          // 0
        "    int secret_;  // public: not this\n"  // 1
        "public:\n"                                // 2
        "    void draw();\n"                       // 3
        "    struct Inner { int open; };\n"        // 4
        "protected:\n"                             // 5
        "    void hook(const char* s = \"private:\");\n"  // 6
        "private:\n"                               // 7
        "    std::map<int, int> cache_;\n"         // 8
        "};\n"                                     // 9
        "struct Plain {\n"                         // 10
        "    int x;\n"                             // 11
        "private:\n"                               // 12
        "    int y;\n"                             // 13
        "};\n"                                     // 14
        "static int helper() { return 1'000; }\n"  // 15
        "namespace {\n"                            // 16
        "int hidden() { return 2; }\n"             // 17
        "}\n"                                      // 18
        "void Widget::hook(const char* s) {}\n"    // 19
        "void Other::run() {}\n"                   // 20
        "int main() {}\n";                         // 21
    const std::vector<Say> of = {{"Widget", 5, 0, 0, 9},  {"secret_", 8, 1, 1, 1}, {"draw", 6, 1, 3, 3},  {"Inner", 23, 1, 4, 4}, {"open", 8, 2, 4, 4},      {"hook", 6, 1, 6, 6},          {"cache_", 8, 1, 8, 8},
                                 {"Plain", 23, 0, 10, 14}, {"x", 8, 1, 11, 11},     {"y", 8, 1, 13, 13},   {"helper", 12, 0, 15, 15}, {"(anonymous namespace)", 3, 0, 16, 18}, {"hidden", 12, 1, 17, 17},
                                 {"Widget::hook", 6, 0, 19, 19}, {"Other::run", 6, 0, 20, 20}, {"main", 12, 0, 21, 21}};
    same("C++: a class's sections, a struct's, the file's own, a member defined outside", seen("cpp", cpp, of),
         "Widget+ secret_- draw+ Inner+ open+ hook# cache_- Plain+ x+ y- helper- (anonymous namespace)- hidden- Widget::hook# Other::run? main+");

    same("Python: underscores", seen("python", "class A:\n    def run(self): pass\n    def _step(self): pass\n    def __own(self): pass\n    def __init__(self): pass\ndef _util(): pass\n",
                                     {{"A", 5, 0, 0, 4}, {"run", 6, 1, 1, 1}, {"_step", 6, 1, 2, 2}, {"__own", 6, 1, 3, 3}, {"__init__", 6, 1, 4, 4}, {"_util", 12, 0, 5, 5}}),
         "A+ run+ _step# __own- __init__+ _util-");
    same("Go: capitals, a method by its own name", seen("go", "func Open() {}\nfunc shut() {}\nfunc (f *File) Read() {}\nfunc (f *File) seek() {}\n",
                                                        {{"Open", 12, 0, 0, 0}, {"shut", 12, 0, 1, 1}, {"(*File).Read", 6, 0, 2, 2}, {"(*File).seek", 6, 0, 3, 3}}),
         "Open+ shut- (*File).Read+ (*File).seek-");
    same("Java: words before the name, a comment's not", seen("java", "public class A {\n    private int n;\n    /* private */ int pack;\n    public void run() {}\n    protected void hook() {}\n}\ninterface I {\n    void go();\n}\n",
                                                             {{"A", 5, 0, 0, 5}, {"n;", 8, 1, 1, 1}, {"pack", 8, 1, 2, 2}, {"run", 6, 1, 3, 3}, {"hook", 6, 1, 4, 4}, {"I", 11, 0, 6, 8}, {"go", 6, 1, 7, 7}}),
         "A+ n;- pack# run+ hook# I# go+");
    same("Rust: pub", seen("rust", "pub struct S {\n    pub a: i32,\n    b: i32,\n}\nfn own() {}\npub(crate) fn wide() {}\n",
                           {{"S", 23, 0, 0, 3}, {"a:", 8, 1, 1, 1}, {"b:", 8, 1, 2, 2}, {"own", 12, 0, 4, 4}, {"wide", 12, 0, 5, 5}}),
         "S+ a:+ b:- own- wide+");
    same("SystemVerilog: local", seen("systemverilog", "class C;\n  local int a;\n  protected int b;\n  int c;\nendclass\n", {{"C", 5, 0, 0, 4}, {"a;", 8, 1, 1, 1}, {"b;", 8, 1, 2, 2}, {"c;", 8, 1, 3, 3}}), "C+ a;- b;# c;+");
    same("Ruby: a line of private", seen("ruby", "class A\n  def run; end\n  private\n  def own; end\nend\n", {{"A", 5, 0, 0, 4}, {"run", 6, 1, 1, 1}, {"own", 6, 1, 3, 3}}), "A+ run+ own-");
    same("a language with no rules: none", seen("json", "{}", {{"a", 7, 0, 0, 0}}), "");

    // What a filter keeps.
    const std::vector<LspSymbol> syms = symbols(cpp, of);
    const std::vector<u8> vis = symbol_visibility("cpp", cpp, syms);
    auto kept = [&](SymbolFilter f) {
        std::string out;
        const std::vector<u8> k = symbols_kept(f, syms, vis);
        for (size_t i = 0; i < k.size(); ++i)
            if (k[i]) out += (out.empty() ? "" : " ") + (k[i] == 1 ? "(" + syms[i].name + ")" : syms[i].name);
        return out;
    };
    same("functions, in what they are in", kept({kGroupFunctions, kVisAll}), "(Widget) draw hook helper ((anonymous namespace)) hidden Widget::hook Other::run main");
    same("public functions; one not known stays", kept({kGroupFunctions, kVisPublic}), "(Widget) draw Other::run main");
    same("private variables", kept({kGroupVariables, kVisPrivate}), "(Widget) secret_ cache_ (Plain) y");
    same("nothing asked for", kept({0, kVisAll}), "");
    same("in words", filter_words({kGroupFunctions, kVisPublic | kVisProtected}) + "|" + filter_words({}), "functions, public, protected|");

    auto lines = [&](SymbolFilter f) {
        std::string out;
        for (const auto& [a, b] : kept_lines(syms, symbols_kept(f, syms, vis), 22)) out += (out.empty() ? "" : " ") + std::to_string(a) + "-" + std::to_string(b);
        return out;
    };
    same("types' lines, not their members'", lines({kGroupTypes, kVisAll}), "0-1 2-3 4-6 7-8 9-11 12-13 14-15");
    same("private functions' lines", lines({kGroupFunctions, kVisPrivate}), "15-16 17-18 20-21");
    // (Ranges not said, as a page's headings are: each to the next that is not in it.)
    std::vector<LspSymbol> heads(3);
    heads[0].kind = heads[1].kind = heads[2].kind = 15;
    heads[1].depth = 1, heads[1].line = 2, heads[2].line = 5;
    std::string got;
    for (const auto& [a, b] : kept_lines(heads, {0, 2, 0}, 9)) got += std::to_string(a) + "-" + std::to_string(b);
    same("with no ranges", got, "2-5");
    if (!failed) std::printf("symbolfilter: ok\n");
    return failed != 0;
}
