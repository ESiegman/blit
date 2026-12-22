// Compilers' IRs read and shown (ir.hpp), LLVM IR and GIMPLE through the one
// interface. The dumps in tests/ir are real, of tests/ir/sum.cpp: sum.ll is
// Clang 22's (-S -emit-llvm -g -O1 -fno-discard-value-names), the two others
// GCC 16's (-O1 -fdump-tree-gimple-lineno and -fdump-tree-optimized-lineno).
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "ir.hpp"

using namespace blit;

// (The adapters, which nothing else here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded llvm_ir, gimple_ir;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&llvm_ir, &gimple_ir};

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

// A text as its language's reader has it, as a tab would.
struct Read {
    std::string text;
    TextRead got;
    const IrText* ir = nullptr;
    const TextReader* reader = nullptr;

    Read(const std::string& lang, std::string t) : text(std::move(t)), reader(text_reader(lang)) {
        got = reader->read(text);
        ir = static_cast<const IrText*>(got.facts.get());
    }
    size_t row(size_t at) const { return 1 + static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')); }
    std::string line(size_t at) const {
        size_t a = at, b = at;
        while (a > 0 && text[a - 1] != '\n') --a;
        while (b < text.size() && text[b] != '\n') ++b;
        while (a < b && text[a] == ' ') ++a;
        return text.substr(a, b - a);
    }
    // The `skip` bytes into the first `where` (after the first `after`): the
    // name there, the line that defines it, and how many uses it has.
    std::string at(const std::string& where, size_t skip = 0, const std::string& after = {}) const {
        const size_t from = after.empty() ? 0 : text.find(after);
        const size_t p = from == std::string::npos ? from : text.find(where, from);
        if (p == std::string::npos) return "no such text";
        const IrName* n = ir->name_at(p + skip);
        if (!n) return "no name";
        const IrThing& t = ir->things[n->of];
        return t.name + (t.def == ~0u ? " | nowhere" : " | " + line(t.def).substr(0, 40)) + " | " + std::to_string(t.uses);
    }
    std::string style(const std::string& where) const {
        const size_t p = text.find(where);
        size_t i = static_cast<size_t>(std::ranges::upper_bound(got.off, static_cast<u32>(p)) - got.off.begin());
        const u8 s = i ? got.style[i - 1] : 0;
        return s ? reader->styles[s - 1] : "plain";
    }
    std::string folds() const {
        std::string out;
        for (const SyntaxFold& f : got.shape.folds) out += (out.empty() ? "" : " ") + std::to_string(f.header + 1) + "-" + std::to_string(f.last + 1);
        return out;
    }
    std::string scopes() const {
        std::string out;
        for (const SyntaxScope& s : got.shape.scopes) out += (out.empty() ? "" : " ") + std::to_string(s.kind) + ":" + s.name + "@" + std::to_string(row(s.start)) + "-" + std::to_string(row(s.end));
        return out;
    }
};

// What every reader owes, whatever the text: names in order and in the
// text, colours in order, each definition a name that says so, folds and
// brackets inside it.
static void sound(const std::string& what, const Read& r) {
    std::string bad;
    size_t at = 0;
    for (const IrName& n : r.ir->names) {
        if (n.at < at || n.at + n.len > r.text.size() || n.len == 0 || n.of >= r.ir->things.size()) bad += " name@" + std::to_string(n.at);
        else if (n.def && r.ir->things[n.of].def != n.at) bad += " def@" + std::to_string(n.at);
        at = n.at;
    }
    if (!std::ranges::is_sorted(r.got.off) || r.got.off.size() != r.got.style.size()) bad += " colours";
    const size_t rows = r.row(r.text.size());
    for (const SyntaxFold& f : r.got.shape.folds)
        if (f.last <= f.header || f.last >= rows) bad += " fold " + std::to_string(f.header);
    for (const auto& [a, b] : r.got.shape.pairs)
        if (a >= b || b >= r.text.size()) bad += " pair " + std::to_string(a);
    check(what + ": sound", bad, "");
}

// The text of a shown output, each line after the source line it is of.
static std::string lines_of(const IrShown& v, u32 of) {
    std::string out;
    std::stringstream s(v.text);
    std::string l;
    for (size_t k = 0; std::getline(s, l); ++k)
        if (k < v.line.size() && v.line[k] == of) out += (out.empty() ? "" : " / ") + l.substr(std::min(l.find_first_not_of(' '), l.size()));
    return out;
}

static void llvm() {
    const std::string raw = file("sum.ll");
    const Read r("llvm-ir", raw);
    sound("sum.ll", r);
    check("a value: its definition and its uses", r.at("%arrayidx, align"), "%arrayidx | %arrayidx = getelementptr inbounds nuw % | 2");
    check("a value of the same name in another function is another", r.at("%0, 1"), "%0 | %0 = load i32, ptr @_ZL5calls, align 4,  | 1");
    check("and that function's own", r.at("%0, 0", 0, "@_Z5total"), "%0 | %0 = load i32, ptr %arrayidx, align 4, ! | 1");
    check("a value used before it is defined (a phi's)", r.at("%indvars.iv.next, %for.inc"), "%indvars.iv.next | %indvars.iv.next = add nuw nsw i64 %indv | 3");
    check("a block, from a branch", r.at("%for.inc, !dbg"), "%for.inc | for.inc:                                 | 7");
    check("a block, from the comment that names those before one", r.at("%for.body.preheader, %for.inc\n"), "%for.body.preheader | for.body.preheader:                      | 4");
    check("a label is its block's name", r.at("for.body:"), "%for.body | for.body:                                | 5");
    check("a function's first block by its label", r.at("%entry ]"), "%entry | entry: | 3");
    check("a parameter", r.at("%n, 0"), "%n | define dso_local noundef i32 @_Z5totalPK | 3");
    check("a function called", r.at("@_Z4normRK5Point(ptr noundef nonnull align 4"), "@_Z4normRK5Point | define dso_local noundef i32 @_Z4normRK5 | 1");
    check("a function declared after its call", r.at("@printf(ptr"), "@printf | declare !dbg !92 noundef i32 @printf(ptr | 1");
    check("a global", r.at("@_ZL5calls, align"), "@_ZL5calls | @_ZL5calls = internal unnamed_addr globa | 2");
    check("a type", r.at("%struct.Point, ptr"), "%struct.Point | %struct.Point = type { i32, i32 } | 1");
    check("a set of attributes", r.at("#0 !dbg"), "#0 | attributes #0 = { mustprogress nofree no | 1");
    check("a metadata node", r.at("!37, !tbaa"), "!37 | !37 = !DILocation(line: 9, column: 5, sc | 1");
    check("what a node is attached as is no name", r.at("!tbaa !21"), "no name");
    check("no name in a string", r.at("d {\\0A"), "no name");
    check("the outline: types, globals and functions", r.scopes(), "23:struct.Point@6-6 13:_ZL5calls@8-8 13:.str@9-9 12:_Z4normRK5Point@12-25 12:_Z5totalPK5Pointi@28-71");
    check("the folds: functions, blocks, the attributes and the metadata", r.folds(), "12-24 13-24 28-70 29-35 37-39 41-44 46-54 56-62 64-70 79-82 84-87 89-184");
    check("an instruction's colour", r.style("getelementptr"), "keyword");
    check("a type's", r.style("i32, ptr @"), "type");
    check("a called function's", r.style("@printf("), "function");
    check("a string's", r.style("c\"sum;"), "string");
    check("a label's", r.style("for.inc: "), "label");
    check("a comment's", r.style("; preds"), "comment");

    const IrShown v = ir_adapter("llvm-ir")->show(raw, "/home/x/sum.cpp", false);
    check("line 9 of the source, its places read from the debug information", lines_of(v, 9), "%0 = load i32, ptr @_ZL5calls, align 4, !tbaa !21 / %inc = add nsw i32 %0, 1 / store i32 %inc, ptr @_ZL5calls, align 4, !tbaa !21");
    check("a header's function inlined is of the line it was inlined at", std::to_string(lines_of(v, 15).find("@llvm.smin.i32") != std::string::npos), "1");
    check("a function is of the line it starts at", lines_of(v, 8).substr(0, 48), "define dso_local noundef i32 @_Z4normRK5Point(pt");
    check("a line for each of its lines", std::to_string(v.line.size()), std::to_string(std::count(v.text.begin(), v.text.end(), '\n') + 1));
    const Read shown("llvm-ir", v.text);
    sound("sum.ll as shown", shown);
    check("the debug information is left out", std::to_string(v.text.find("!DI") == std::string::npos && v.text.find("dbg") == std::string::npos), "1");
    std::string lost;
    for (const IrName& n : shown.ir->names)
        if (const IrThing& t = shown.ir->things[n.of]; t.def == ~0u) lost += " " + t.name;
    check("and nothing still shown names what went", lost, "");
    check("a loop's node keeps what is not a place", shown.line(shown.text.find("!88 = ")), "!88 = distinct !{!88, !90, !91}");
    const IrShown whole = ir_adapter("llvm-ir")->show(raw, "/home/x/sum.cpp", true);
    check("asked for, it is all there, on the same lines", std::to_string(whole.text.find("#dbg_value(i32 0, !56") != std::string::npos) + " " + lines_of(whole, 14).substr(0, 47), "1 %cmp12 = icmp sgt i32 %n, 0, !dbg !61 / br i1 %");

    const Read odd("llvm-ir",
                   "%\"struct.a b\" = type { i32 }\n@\"a \\22 b\" = global i32 7\ndefine void @f(ptr byval(%\"struct.a b\") align 4 %0, i32) personality ptr @g {\n  br label %3\n\n3:\n"
                   "  %4 = load i32, ptr @\"a \\22 b\"\n  switch i32 %4, label %3 [\n    i32 -1, label %5\n  ]\n\n5:                                                ; preds = %3\n  br label %2\n}\n");
    sound("quoted names", odd);
    check("a quoted type", odd.at("%\"struct.a b\") align"), "%\"struct.a b\" | %\"struct.a b\" = type { i32 } | 1");
    check("a quoted global", odd.at("@\"a \\22 b\"\n"), "@\"a \\22 b\" | @\"a \\22 b\" = global i32 7 | 1");
    check("a block with a number", odd.at("%5\n"), "%5 | 5:                                       | 1");
    const Read implicit("llvm-ir", "define i32 @f(i32 %0) {\n  br label %2\n\n2:                                                ; preds = %1, %2\n  %3 = phi i32 [ %0, %1 ], [ 1, %2 ]\n  br label %2\n}\n");
    check("a function's first block, which is not labelled", implicit.at("%1 ]"), "%1 | define i32 @f(i32 %0) { | 2");
}

static void gimple() {
    const std::string raw = file("sum.cpp.007t.gimple");
    const Read r("gimple", raw);
    sound("sum.gimple", r);
    check("a value GCC made, from its use", r.at("_1 * 8"), "_1 | [sum.cpp:15:15] _1 = (long unsigned int) | 1");
    check("a variable, where it is declared", r.at("s = s", 4), "s | int s; | 5");
    check("one of a block inside", r.at("i < n"), "i | int i; | 6");
    check("a parameter", r.at("n) goto"), "n | int total (const struct Point * p, int n | 1");
    check("a label, from a goto before it", r.at("<D.3005>;"), "<D.3005> | <D.3005>: | 1");
    check("a function called", r.at("norm (_7)"), "norm | int norm (const struct Point & p) | 1");
    check("a function written after its call", r.at("clip (_8)"), "clip | int clip (int v) | 1");
    check("a global, which the dump does not define", r.at("calls;"), "calls | nowhere | 2");
    check("a field is no variable", r.at("->x", 2), "no name");
    check("no name in a string", r.at("sum; %d"), "no name");
    check("the outline", r.scopes(), "12:norm@2-19 12:total@22-66 12:clip@69-76");
    check("the folds", r.folds(), "2-18 22-65 31-59 69-75");

    const std::string late = file("sum.cpp.273t.optimized");
    const Read o("gimple", late);
    sound("sum.optimized", o);
    check("a value with a version, where it is assigned and not its type's declaration", o.at("_27 * 8"), "_27 | _27 = (unsigned long) n_12(D); | 2");
    check("a variable's version, before the PHI that makes it", o.at("s_6(6)"), "s_6 | # s_6 = PHI <s_22(4), [sum.cpp:15:27 dis | 3");
    check("the block a PHI's value comes from", o.at("s_6(6)", 5), "<bb 6> | <bb 6> [local count: 955630224]: | 4");
    check("the value a parameter comes in with is the parameter", o.at("n_12(D)"), "n | int total (const struct Point * p, int n | 2");
    check("a block, from a branch", o.at("<bb 7>;"), "<bb 7> | <bb 7> [local count: 118111600]: | 2");
    check("the blocks fold", std::to_string(std::ranges::count(o.folds(), '-')), "9");
    check("a value's colour", o.style("s_22 = PHI"), "variable");
    check("a keyword's", o.style("goto"), "keyword");
    check("a place's", o.style("[sum.cpp"), "comment");
    check("a block's", o.style("<bb 3>"), "label");

    const IrShown v = ir_adapter("gimple")->show(late, "/home/x/sum.cpp", false);
    check("line 9 of the source", lines_of(v, 9), "calls.0_1 = calls; / _2 = calls.0_1 + 1; / calls = _2;");
    check("a branch's two ways are of its line", lines_of(v, 14).substr(0, 88), "if (n_12(D) > 0) / goto <bb 3>; [89.00%] / else / goto <bb 7>; [11.00%] / ivtmp.10_21 = ");
    check("the places and the debug statements are left out", std::to_string(v.text.find("sum.cpp:") == std::string::npos && v.text.find("DEBUG") == std::string::npos), "1");
    check("a line for each of its lines", std::to_string(v.line.size()), std::to_string(std::count(v.text.begin(), v.text.end(), '\n') + 1));
    sound("sum.optimized as shown", Read("gimple", v.text));
    check("asked for, they are there", std::to_string(ir_adapter("gimple")->show(late, "/home/x/sum.cpp", true).text.find("# DEBUG BEGIN_STMT") != std::string::npos), "1");

    const Read cxx("gimple",
                   "void std::vector<int>::push_back (struct vector * const this, const value_type & __x)\n{\n  int * D.1;\n\n  D.1 = operator new (4);\n  std::vector<int>::push_back (this, __x);\n}\n\n"
                   "int run(int)::<lambda(int)>::operator() (const struct ._anon_76 * const __closure, int k)\n{\n  return k;\n}\n\n"
                   "bool X::operator< (struct X * this)\n{\n  _1 = run(int)::<lambda(int)>::operator() (&f, 3);\n  out:\n  goto out;\n}\n\nint pick (int (*<T11fd>) (int) cb, int foo_3)\n{\n  foo_3 = 1;\n  return cb (foo_3);\n}\n");
    sound("C++ names", cxx);
    check("a template's member function, called by its whole name", cxx.at("std::vector<int>::push_back (this"), "std::vector<int>::push_back | void std::vector<int>::push_back (struct | 1");
    check("a lambda's", cxx.at("run(int)::<lambda(int)>::operator() (&f"), "run(int)::<lambda(int)>::operator() | int run(int)::<lambda(int)>::operator()  | 1");
    check("a source's own label", cxx.at("out;"), "<out> | out: | 1");
    check("a pointer to a function, as a parameter", cxx.at("cb (foo_3)"), "cb | int pick (int (*<T11fd>) (int) cb, int f | 1");
    check("a source's variable that looks like a version of one", cxx.at("foo_3);"), "foo_3 | int pick (int (*<T11fd>) (int) cb, int f | 2");
    check("the functions", cxx.scopes(), "12:std::vector<int>::push_back@1-7 12:run(int)::<lambda(int)>::operator()@9-12 12:X::operator<@14-19 12:pick@21-25");
}

// Any piece of a text is read without a fault: a dump cut short, bytes of it wrong.
static void cut_short() {
    for (const auto& [lang, name] : {std::pair<std::string, std::string>{"llvm-ir", "sum.ll"}, {"gimple", "sum.cpp.007t.gimple"}, {"gimple", "sum.cpp.273t.optimized"}}) {
        const std::string raw = file(name);
        for (size_t n = 0; n < raw.size(); n += 37) {
            sound(name + " to " + std::to_string(n), Read(lang, raw.substr(0, n)));
            sound(name + " from " + std::to_string(n), Read(lang, raw.substr(n, 400)));
            (void)ir_adapter(lang)->show(std::string_view(raw).substr(n, 900), "sum.cpp", n % 2 == 0);
        }
        u32 seed = 1;
        auto random = [&](size_t below) { return static_cast<size_t>((seed = seed * 1664525 + 1013904223) >> 8) % below; };
        for (int k = 0; k < 600; ++k) {
            std::string t = raw.substr(random(raw.size()), 1500);
            for (int n = 0; n < 12; ++n) t[random(t.size())] = "{}[]()<>\"\\%@!#:;,. \n0a_"[random(24)];
            sound(name + " spoilt " + std::to_string(k), Read(lang, t));
            (void)ir_adapter(lang)->show(t, "sum.cpp", k % 2 == 0);
        }
    }
}

static std::string name_of(const std::string& program) {
    const CompilerName n = compiler_name(program);
    return n.dir + "|" + n.target + "|" + n.kind + "|" + n.version + (n.cxx ? "|c++" : "|c");
}

static void commands() {
    check("a plain compiler", name_of("c++"), "||c++||c++");
    check("one with a version, by its path", name_of("/usr/bin/clang++-18"), "/usr/bin/||clang++|18|c++");
    check("one for another target", name_of("/opt/x/bin/riscv32-unknown-elf-g++-14.2"), "/opt/x/bin/|riscv32-unknown-elf|g++|14.2|c++");
    check("a C one for another", name_of("aarch64-linux-gnu-gcc"), "|aarch64-linux-gnu|gcc||c");
    check("a launcher before the compiler", join(without_launcher({"/usr/bin/ccache", "g++", "-c", "a.cpp"})), "g++ -c a.cpp");
    check("the target by an option", compile_target({"clang", "--target=riscv32-unknown-elf", "a.c"}), "riscv32-unknown-elf");
    check("what another compiler takes too", join(portable_options({"g++", "-I", "inc", "-Iother", "-DA=1", "-std=c++23", "-O2", "-march=rv32imac", "-Wall", "-fconcepts-diagnostics-depth=2", "-fno-exceptions", "-MF", "x.d", "@x.modmap", "a.cpp"})),
          "-I inc -Iother -DA=1 -std=c++23 -O2 -march=rv32imac -fno-exceptions a.cpp");

    // Which compiler makes each, out of those a machine has.
    std::string names;
    for (const IrChoice& c : ir_choices(false)) names += (names.empty() ? "" : " | ") + c.name();
    check("the forms there are to choose from", names, "LLVM IR | LLVM IR, before its passes | GIMPLE | GIMPLE, optimized");
    const IrChoice llvm{ir_adapter("llvm-ir"), 0}, llvm_first{ir_adapter("llvm-ir"), 1}, gimple{ir_adapter("gimple"), 0}, optimized{ir_adapter("gimple"), 1};
    const std::string both =
        "@@ c++\nc++ (Debian 14.2.0) 14.2.0\nCopyright (C) 2024 Free Software Foundation, Inc.\n@@ clang++\nUbuntu clang version 22.1.8 (1ubuntu1)\nTarget: x86_64-pc-linux-gnu\n@@ g++-16\ng++-16 (GCC) 16.1.0\nCopyright (C) 2026 Free Software Foundation, Inc.\n";
    const std::vector<std::string> own{"c++", "-Iinc", "-Wall", "-O2", "a.cpp"};
    check("GIMPLE by the file's own compiler, its options whole", join(ir_make_command(gimple, own, both, {})), "c++ -S -fdump-tree-gimple-lineno=stdout -o /dev/null -Iinc -Wall -O2 a.cpp");
    check("LLVM IR by another, with those it takes", join(ir_make_command(llvm, own, both, {"-O3"})), "clang++ -S -emit-llvm -g -fno-discard-value-names -o - -Iinc -O2 a.cpp -O3");
    check("before its passes", join(ir_make_command(llvm_first, own, both, {})), "clang++ -S -emit-llvm -g -fno-discard-value-names -Xclang -disable-llvm-passes -o - -Iinc -O2 a.cpp");
    const std::string mac = "@@ c++\nApple clang version 21.0.0\n@@ g++\nApple clang version 21.0.0\n@@ g++-16\ng++-16 (Homebrew GCC 16.1.0) 16.1.0\nCopyright (C) 2026 Free Software Foundation, Inc.\n";
    check("where c++ and g++ are another's, by what each says it is", join(ir_make_command(optimized, own, mac, {})), "g++-16 -S -fdump-tree-optimized-lineno=stdout -o /dev/null -Iinc -O2 a.cpp");
    check("LLVM IR there by the file's own", join(ir_make_command(llvm, own, mac, {})).substr(0, 19), "c++ -S -emit-llvm -");
    check("none that makes it", join(ir_make_command(llvm, own, "@@ c++\nc++ 14\nCopyright (C) 2024 Free Software Foundation, Inc.\n", {})), "");
    check("for the target the file is built for", join(ir_make_command(llvm, {"riscv64-linux-gnu-g++", "-march=rv64gc", "a.cpp"}, both, {})), "clang++ -S -emit-llvm -g -fno-discard-value-names -o - --target=riscv64-linux-gnu -march=rv64gc a.cpp");
    const std::vector<std::string> look = ir_look_command(*gimple.ir, {"clang", "--target=riscv64-unknown-linux-gnu", "a.c"});
    auto times = [&](const std::string& w) { return std::to_string(std::ranges::count(look, w)); };
    check("and which are looked for", times("clang") + times("riscv64-unknown-linux-gnu-gcc") + times("riscv64-linux-gnu-gcc-14"), "111");

    // The files of each, by their names.
    std::string langs;
    for (const char* f : {"/x/sum.ll", "sum.cpp.007t.gimple", "sum.cpp.273t.optimized", "a.gimple", "notes.optimized", "sum.cpp"}) langs += (langs.empty() ? "" : " | ") + Syntax::language_for(f, "");
    check("files by their names", langs, "llvm-ir | gimple | gimple | gimple |  | cpp");
}

// A Syntax of such a language: its colours, folds and facts, kept up with edits.
static void as_syntax() {
    Editor ed;
    const std::string text = file("sum.ll");
    ed.open_bytes("sum.ll", text);
    Syntax s;
    const SyntaxOptions opt;
    check("there is nothing to install", std::to_string(Syntax::installed("llvm-ir", opt)), "1");
    check("it is taken on", std::to_string(s.attach(ed.buf, "llvm-ir", opt)), "1");
    ed.listen(&s);
    SyntaxStructure all;
    const bool asked = s.ask_all(ed.buf, &all, 5000);
    check("its structure, asked for", std::to_string(asked) + " " + std::to_string(all.scopes.size()), "1 5");
    s.wait_idle();
    s.poll();
    check("its colours", std::to_string(!s.highlights().empty()) + " " + s.style_names()[1], "1 keyword");
    auto facts = std::static_pointer_cast<const IrText>(s.facts(ed.buf));
    check("its facts", facts ? std::to_string(facts->things.empty()) : "none", "0");
    ed.move_to(0, false);
    ed.insert("; one line more\n");
    check("after an edit, not the old ones", std::to_string(s.facts(ed.buf) == nullptr), "1");
    facts = std::static_pointer_cast<const IrText>(s.facts(ed.buf, 5000));
    check("but the text's as it is", facts ? facts->things[facts->name_at(ed.buf.text(0, ed.buf.size()).find("@printf("))->of].name : "none", "@printf");
    ed.unlisten(&s);
    s.detach();
    std::vector<u8> styles;
    std::vector<std::string> names;
    const bool coloured = Syntax::highlight_text("llvm-ir", "%1 = add i32 1, 2", opt, &styles, &names);
    check("a piece of one coloured by itself", std::to_string(coloured) + " " + (styles.size() > 5 ? names[styles[5]] : "none"), "1 keyword");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc > 1) dir = argv[1];
    llvm();
    gimple();
    cut_short();
    commands();
    as_syntax();
    if (failed) std::printf("%d failed\n", failed);
    else std::puts("ok");
    return failed ? 1 : 0;
}
