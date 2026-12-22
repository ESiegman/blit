// Compilers' IRs read and shown (ir.hpp), LLVM IR, MLIR, GIMPLE and GCC's
// RTL through the one interface. The dumps in tests/ir are real, of
// tests/ir/sum.cpp: sum.ll is Clang 22's (-S -emit-llvm -g -O1
// -fno-discard-value-names), sum.mlir what mlir-translate 22 makes of that
// (--import-llvm --mlir-print-debuginfo), and the others GCC 16's (-O1
// -fdump-tree-gimple-lineno, -fdump-tree-optimized-lineno,
// -fdump-rtl-expand and -fdump-rtl-final with -fdump-noaddr). tile.mlir is
// written for this, in eight dialects, and printed by mlir-opt 22.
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
extern const IrAdded llvm_ir, mlir_ir, gimple_ir, rtl_ir;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&llvm_ir, &mlir_ir, &gimple_ir, &rtl_ir};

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

static void mlir() {
    const Read r("mlir", file("tile.mlir"));
    sound("tile.mlir", r);
    check("a value: its definition and its uses", r.at("%c4, %c1)  args"), "%c4 | %c4 = arith.constant 4 : index | 2");
    check("a value of the same name in another function is another", r.at("%0[]"), "%0 | %0 = memref.get_global @scale : memref<f | 1");
    check("one of an operation's results", r.at("%1#1"), "%1 | %1:2 = scf.for %arg2 = %c0 to %arg1 step | 2");
    check("a function's parameter", r.at("%arg0[%arg2"), "%arg0 | func.func @sum(%arg0: memref<4x8xf32>, % | 2");
    check("a loop's counter, two regions in", r.at("%arg2, %arg5]"), "%arg2 | %1:2 = scf.for %arg2 = %c0 to %arg1 step | 1");
    check("what a loop carries", r.at("%arg4 : f32\n      %4"), "%arg4 | %1:2 = scf.for %arg2 = %c0 to %arg1 step | 2");
    check("a nested loop's own", r.at("%arg6, %5"), "%arg6 | %2 = affine.for %arg5 = 0 to 8 iter_args | 1");
    check("and what it starts from is the loop's around it", r.at("%arg3) -> (f32) {"), "%arg3 | %1:2 = scf.for %arg2 = %c0 to %arg1 step | 1");
    check("a value from outside a region", r.at("%1 : f32\n      linalg"), "%1 | %1 = memref.load %0[] : memref<f32> | 1");
    check("a block's argument", r.at("%in, %1"), "%in | ^bb0(%in: f32, %out: f32): | 1");
    check("the values a kernel is given, with no = and no type", r.at("%arg7, %arg6]"), "%arg7 | gpu.launch blocks(%arg3, %arg4, %arg5) i | 1");
    check("a block, from a branch", r.at("^bb2\n  ^bb1"), "^bb2 | ^bb2:  // 2 preds: ^bb0, ^bb1 | 2");
    check("the first block, which is not labelled, from a comment", r.at("^bb0, ^bb1"), "^bb0 | %c4 = arith.constant 4 : index | 2");
    check("a region's first block is its own", r.at("^bb0(%in"), "^bb0 | ^bb0(%in: f32, %out: f32): | 0");
    check("a function called", r.at("@report(%1"), "@report | func.func private @report(f32) | 1");
    check("a symbol in another's region", r.at("@kernels::@fill", 12), "@fill | gpu.func @fill(%arg0: memref<4x8xf32>, % | 1");
    check("and the one it is in", r.at("@kernels::@fill"), "@kernels | gpu.module @kernels { | 1");
    check("a global", r.at("@scale : memref<f32>\n    %1"), "@scale | memref.global \"private\" constant @scale  | 1");
    check("an alias", r.at("#map1], iter"), "#map1 | #map1 = affine_map<(d0, d1) -> (d1, d0)> | 1");
    check("a type is no name", r.at("memref<4x8"), "no name");
    check("the outline: modules, globals and functions", r.scopes(), "2:tile@3-61 13:scale@4-4 12:report@5-5 2:kernels@6-13 12:fill@7-12 12:sum@14-35 12:twice@36-45 12:run@46-60");
    check("the folds: every region, and blocks", r.folds(), "3-60 6-12 7-11 14-34 19-31 20-23 26-27 28-29 36-44 39-42 40-42 46-59 51-53 54-59 55-57");
    check("an operation's colour", r.style("scf.for"), "keyword");
    check("a type's", r.style("f32>, %arg1"), "type");
    check("a shape's size", r.style("8xf32"), "number");
    check("a value's", r.style("%c4 ="), "variable");
    check("a block's", r.style("^bb2:"), "label");
    check("a comment's", r.style("// pred"), "comment");
    check("a function's", r.style("@sum("), "function");

    // Every operation as it can be written whatever its dialect, its symbol among its attributes.
    const Read g("mlir",
                 "\"builtin.module\"() ({\n  \"gpu.module\"() <{sym_name = \"k\"}> ({\n    \"gpu.func\"() <{function_type = (i32) -> ()}> ({\n    ^bb0(%arg0: i32):\n      \"gpu.return\"() : () -> ()\n    }) {sym_name = \"fill\"} : () -> ()\n"
                 "  }) : () -> ()\n  \"func.func\"() <{function_type = (i32) -> i32, sym_name = \"f\"}> ({\n  ^bb0(%arg1: i32):\n    %0 = \"scf.if\"(%arg1) ({\n      \"scf.yield\"(%arg1) : (i32) -> ()\n    }, {\n"
                 "      %1 = \"func.call\"(%arg1) <{callee = @f}> : (i32) -> i32\n      \"scf.yield\"(%1) : (i32) -> ()\n    }) : (i32) -> i32\n    \"gpu.launch_func\"(%0) <{kernel = @k::@fill}> : (i32) -> ()\n  }) : () -> ()\n}) : () -> ()\n");
    sound("the generic form", g);
    check("a symbol named by an attribute", g.at("@f}"), "@f | \"func.func\"() <{function_type = (i32) -> | 1");
    check("by one after its region", g.at("@fill}"), "@fill | }) {sym_name = \"fill\"} : () -> () | 1");
    check("a value in a region of a list of them", g.at("%1) : (i32) -> ()\n    })"), "%1 | %1 = \"func.call\"(%arg1) <{callee = @f}>  | 1");
    check("its outline", g.scopes(), "2:k@2-7 12:fill@3-6 12:f@8-17");
    check("its folds", g.folds(), "1-17 2-6 3-5 4-5 8-16 9-16 10-11 12-14");

    // By hand: heads over several lines, two files in one, names used before they are defined, ClangIR's operations.
    const Read odd("mlir",
                   "func.func @a(%x: i32,\n             %y: i32) {\n  %r = \"t.op\"(%x,\n    %y) {\n    k = 1 : i32,\n    s = \"}\"\n  } : (i32, i32) -> i32\n  cf.br ^out(%r,\n    %y : i32, i32)\n^out(%z: i32, %w: i32):\n  return\n}\n"
                   "// -----\nmodule {\n  func.func @a() {\n    call @b() : () -> ()\n    return }\n  func.func @b() { return }\n}\nmodule {\n  hw.module @b(in %clk : i1, out q : i1) {\n    %q = seq.reg %d, %clk : i1\n    %d = comb.not %q : i1\n    hw.output %q : i1\n  }\n}\n"
                   "// -----\n!s32i = !cir.int<s, 32>\ncir.func private @\"g\"(%1: !s32i) {\n  cir.switch (%1 : !s32i) {\n    cir.case (default, []) {\n      cir.return\n    }\n    cir.yield\n  } { }\n  cir.call @g(%1) : (!s32i) -> ()\n  cir.return\n}\n");
    sound("by hand", odd);
    check("a parameter on a line of its own", odd.at("%y : i32, i32"), "%y | %y: i32) { | 2");
    check("a dictionary over several lines is no region", odd.at("%r,"), "%r | %r = \"t.op\"(%x, | 1");
    check("a block with a name", odd.at("^out(%r"), "^out | ^out(%z: i32, %w: i32): | 1");
    check("a symbol in a part of its own", odd.at("@b() : "), "@b | func.func @b() { return } | 1");
    check("a value used before it is defined", odd.at("%d, %clk"), "%d | %d = comb.not %q : i1 | 1");
    check("a hardware module's port", odd.at("%clk : i1\n"), "%clk | hw.module @b(in %clk : i1, out q : i1) { | 1");
    check("a use in brackets of an operation with regions", odd.at("%1 : !s32i) {"), "%1 | cir.func private @\"g\"(%1: !s32i) { | 2");
    check("a name in quotes it does not need", odd.at("@g(%1)"), "@g | cir.func private @\"g\"(%1: !s32i) { | 1");
    check("a type's alias", odd.at("!s32i) {"), "!s32i | !s32i = !cir.int<s, 32> | 3");
    check("the outline of all of it", odd.scopes(), "12:a@1-12 12:a@15-17 12:b@18-18 12:b@21-25 12:g@29-38");

    // Braces on lines of their own, a declaration with its parameters named.
    const Read own("mlir", "func.func private @d(%a: i32)\nfunc.func @f(%a: i1, %b: f32)\n{\n  %x, %y = scf.if %a -> (f32, f32)\n  {\n    scf.yield %b, %b : f32, f32\n  }\n  else\n  {\n    scf.yield %b, %b : f32, f32\n  }\n  return\n}\n  func.func @g(%c: i32) {\n    t.use %c\n  }\n");
    sound("braces on lines of their own", own);
    check("a parameter", own.at("%b, %b"), "%b | func.func @f(%a: i1, %b: f32) | 4");
    check("one of a declaration", own.at("%a: i32"), "%a | func.func private @d(%a: i32) | 0");
    check("one indented more than what came before", own.at("%c\n"), "%c | func.func @g(%c: i32) { | 1");
    check("the folds", own.folds(), "3-12 5-6 9-10 14-15");

    const std::string raw = file("sum.mlir");
    const Read s("mlir", raw);
    sound("sum.mlir", s);
    check("a place, defined after what is at it", s.at("#loc30)"), "#loc30 | #loc30 = loc(fused<#di_subprogram5>[#loc | 3");
    check("a name in quotes", s.at("@\".str\" : "), "@\".str\" | llvm.mlir.global private unnamed_addr co | 1");
    check("its functions and globals", s.scopes(), "13:_ZL5calls@56-56 13:.str@57-57 12:_Z4normRK5Point@59-74 12:_Z5totalPK5Pointi@75-112 12:printf@113-113");
    const IrShown v = ir_adapter("mlir")->show(raw, "/home/x/sum.cpp", false);
    check("line 9 of the source", lines_of(v, 9), "%3 = llvm.load %0 {alignment = 4 : i64, tbaa = [#tbaa_tag]} : !llvm.ptr -> i32 / %4 = llvm.add %3, %1 overflow<nsw> : i32 / llvm.store %4, %0 {alignment = 4 : i64, tbaa = [#tbaa_tag]} : i32, !llvm.ptr");
    check("a header's function inlined is of the line it was inlined at", std::to_string(lines_of(v, 15).find("llvm.intr.smin") != std::string::npos), "1");
    check("a function is of its line, where it starts and ends", lines_of(v, 8).substr(0, 48) + " " + lines_of(v, 8).back(), "llvm.func local_unnamed_addr @_Z4normRK5Point(%a }");
    check("a line for each of its lines", std::to_string(v.line.size()), std::to_string(std::count(v.text.begin(), v.text.end(), '\n') + 1));
    const Read shown("mlir", v.text);
    sound("sum.mlir as shown", shown);
    std::string lost;
    for (const IrName& n : shown.ir->names)
        if (const IrThing& t = shown.ir->things[n.of]; t.def == ~0u) lost += " " + t.name;
    check("the places are left out, and nothing still shown names what went", std::to_string(v.text.find("loc(#loc30)")) + lost, std::to_string(std::string::npos));
    check("asked for, it is all there", std::to_string(ir_adapter("mlir")->show(raw, "/home/x/sum.cpp", true).text == raw.substr(0, raw.find_last_not_of('\n') + 1)), "1");
    const std::string cir = "module {\n  cir.func @f(%arg0: !s32i loc(fused[#loc1, #loc2])) {\n    cir.scope {\n      cir.return loc(#loc3)\n    } loc(\"x.cpp\":4:1)\n  } loc(#loc1)\n} loc(#loc)\n#loc = loc(\"/a/x.cpp\":0:0)\n#loc1 = loc(\"/a/x.cpp\":3:1)\n#loc2 = loc(#loc2)\n#loc3 = loc(\"named\"(fused[#loc2, #loc4]))\n#loc4 = loc(callsite(\"y.h\":9:9 at \"/a/x.cpp\":5:7))\n";
    const IrShown c = ir_adapter("mlir")->show(cir, "/a/x.cpp", false);
    std::string of;
    for (const u32 l : c.line) of += std::to_string(l) + " ";
    check("places of each kind, one that names itself", c.text + " | " + of, "module {\n  cir.func @f(%arg0: !s32i) {\n    cir.scope {\n      cir.return\n    }\n  }\n} | 0 3 4 5 4 3 0 ");
}

static void rtl() {
    const std::string raw = file("sum.cpp.274r.expand");
    const Read r("gcc-rtl", raw);
    sound("sum.expand", r);
    check("a register, from its use: where it is set", r.at("100 [ _3 ])\n                    (reg"), "reg 100 | (insn 7 6 8 2 (set (reg:SI 100 [ _3 ]) | 2");
    check("one set again in a loop: where it is first", r.at("101 [ ivtmp.10 ])\n            (reg"), "reg 101 | (insn 12 11 13 4 (set (reg:DI 101 [ ivtm | 5");
    check("one of the machine's, set nowhere before: the function's heading", r.at("5 di [ p ]"), "di | ;; Function norm (_Z4normRK5Point, funcd | 1");
    check("a register of the same number in another function is another", r.at("105 [ _30 ]"), "reg 105 | (set (reg:DI 105 [ _30 ]) | 1");
    check("an instruction, from the one before it", r.at("7 8 2 (parallel", 0, "Function total"), "no such text");
    check("the next one in the chain", r.at("(insn 7 6 8 2", 10), "insn 8 | (insn 8 7 9 2 (set (reg:SI 102 [ _5 ]) | 2");
    check("and the one before", r.at("(insn 7 6 8 2", 8), "insn 6 | (insn 6 3 7 2 (parallel [ | 2");
    check("a label, from the jump to it", r.at("(label_ref 26)", 11), "insn 26 | (code_label 26 25 27 7 4 (nil) [1 uses]) | 4");
    check("and from where the jump goes", r.at("-> 26)", 3), "insn 26 | (code_label 26 25 27 7 4 (nil) [1 uses]) | 4");
    check("an instruction's block", r.at("(insn 17 16 18 5", 15), "bb 5 | (note 16 29 17 5 [bb 5] NOTE_INSN_BASIC_ | 5");
    check("a function called, by the assembler's name", r.at("_Z4normRK5Point\") [flags 0x3]  <function_decl # norm>) [0"), "_Z4normRK5Point | ;; Function norm (_Z4normRK5Point, funcd | 2");
    check("a global, which the dump does not define", r.at("_ZL5calls"), "_ZL5calls | nowhere | 2");
    check("a name of the assembler's own", r.at(".LC0\""), ".LC0 | nowhere | 1");
    check("no name in what a memory's note says", r.at("p_9(D)->x"), "no name");
    check("the outline", r.scopes(), "12:norm@2-76 12:total@76-261");
    check("an instruction folds, and its block", r.folds().substr(0, 29), "2-74 27-74 28-30 32-38 39-41 ");
    check("an instruction's colour", r.style("jump_insn"), "function");
    check("a code's", r.style("if_then_else"), "keyword");
    check("a mode's", r.style(":CCNO"), "type");
    check("a register's", r.style("105 [ p ]"), "variable");
    check("one of the machine's", r.style("5 di"), "variable.builtin");
    check("a place's", r.style("\"sum.cpp\":9"), "comment");
    check("a note's kind", r.style("NOTE_INSN_FUNCTION_BEG"), "constant");

    const std::string late = file("sum.cpp.370r.final");
    const Read o("gcc-rtl", late);
    sound("sum.final", o);
    check("a register after allocation is still the value it holds", o.at("0 ax [orig:100 _3 ] [100])\n                    "), "reg 100 | (insn 7 6 8 2 (set (reg:SI 0 ax [orig:10 | 2");
    check("an argument's, which comes in with the function", o.at("4 si [orig:108 n ]"), "reg 108 | ;; Function total (_Z5totalPK5Pointi, fu | 2");
    check("the machine's own, where it holds no value of before", o.at("5 di))\n        (nil)))"), "di | (insn 21 20 22 6 (set (reg:DI 5 di) | 5");
    check("the stack pointer, read before it is set", o.at("7 sp)\n                (const_int 8"), "sp | ;; Function total (_Z5totalPK5Pointi, fu | 14");
    check("only the calls' uses are of one function", o.scopes(), "12:norm@2-76 12:total@76-316");

    const IrShown v = ir_adapter("gcc-rtl")->show(raw, "/home/x/sum.cpp", false);
    check("line 9 of the source", lines_of(v, 9).substr(0, 60), "(insn 6 3 7 2 (parallel [ / (set (mem/c:SI (symbol_ref:DI (\"");
    check("all of an instruction is of its line", lines_of(v, 13), "(insn 5 15 29 4 (set (reg/v:SI 106 [ <retval> ]) / (const_int 0 [0])) \"sum.cpp\":13:9 -1 / (nil)) / (insn 6 48 32 9 (set (reg/v:SI 106 [ <retval> ]) / (const_int 0 [0])) \"sum.cpp\":13:9 -1 / (nil))");
    check("what the pass said of its work is left out", v.text.substr(0, v.text.find("(insn")), ";; Function norm (_Z4normRK5Point, funcdef_no=1, decl_uid=2993, cgraph_uid=3, symbol_order=2)\n\n(note 1 0 4 NOTE_INSN_DELETED)\n(note 4 1 2 2 [bb 2] NOTE_INSN_BASIC_BLOCK)\n");
    check("a line for each of its lines", std::to_string(v.line.size()), std::to_string(std::count(v.text.begin(), v.text.end(), '\n') + 1));
    sound("sum.expand as shown", Read("gcc-rtl", v.text));
    check("asked for, it is there", std::to_string(ir_adapter("gcc-rtl")->show(raw, "/home/x/sum.cpp", true).text.find("Merging block 3") != std::string::npos), "1");

    // Two of the debugger's instructions in a row, between others: the chain goes past them.
    const std::string debug = ";; Function f (f, funcdef_no=0)\n\n(insn 5 1 6 2 (use (reg:SI 0 ax)) \"a.c\":3:1 -1\n     (nil))\n(debug_insn 6 5 7 2 (debug_marker) \"a.c\":4:1 -1\n     (nil))\n(debug_insn 7 6 8 2 (var_location:SI i (const_int 0 [0])) -1\n     (nil))\n(insn 8 7 0 2 (use (reg:SI 0 ax)) \"a.c\":5:1 -1\n     (nil))\n";
    check("the debugger's instructions are left out of the chain", ir_adapter("gcc-rtl")->show(debug, "a.c", false).text, ";; Function f (f, funcdef_no=0)\n\n(insn 5 1 8 2 (use (reg:SI 0 ax)) \"a.c\":3:1 -1\n     (nil))\n(insn 8 5 0 2 (use (reg:SI 0 ax)) \"a.c\":5:1 -1\n     (nil))");
    check("unless asked for", ir_adapter("gcc-rtl")->show(debug, "a.c", true).text + "\n", debug);

    // RISC-V's, from GCC 15's last pass: the instructions' blocks are not written there. And parts of values, several set at once, an x87 register.
    const Read riscv("gcc-rtl",
                     ";; Function void run<int>(int (*)(int)) [with X = int] (_Z3runIiEvPFiiE, funcdef_no=4, decl_uid=1) (unlikely executed)\n\n(note 78 1 86 [bb 2] NOTE_INSN_BASIC_BLOCK)\n(insn 19 78 20 (set (subreg:SI (reg:DI 15 a5 [orig:134 _4 ] [134]) 0)\n        (mem:SI (reg/f:DI 14 a4))) \"a.c\":1:60 discrim 6 127 {*extendsidi2_internal}\n     (nil))\n"
                     "(insn 20 19 21 (set (mem:SI (reg:DI 15 a5 [orig:134 _4 ] [134]))\n        (reg:XF 9 st(1))) -1\n     (nil))\n(insn 21 20 30 (set (parallel [\n                (expr_list (reg:DI 10 a0) (const_int 0 [0]))\n                (expr_list (reg:DI 11 a1+4) (const_int 8 [0x8]))\n            ]) (reg:DI 15 a5 [orig:134 _4 ] [134])) -1\n     (nil))\n"
                     "(code_label 30 21 18 4 (nil) [1 uses])\n(insn 31 30 0 (use (reg:DI 11 a1)) -1\n     (nil))\n");
    sound("RISC-V's", riscv);
    const Read blocks("gcc-rtl", ";; Function f (f, funcdef_no=0)\n;; Generating RTL for gimple basic block 4\n;; basic block 4, loop depth 0\n;;  prev block 0, next block 5, flags: (RTL)\n;;  pred:       ENTRY [always]\n(note 2 0 3 4 [bb 4] NOTE_INSN_BASIC_BLOCK)\n;;  succ:       4 [50.0%]\n;;              5 [50.0%]\n");
    sound("blocks in comments", blocks);
    check("a block, from what is said of it", blocks.at("4, loop"), "bb 4 | (note 2 0 3 4 [bb 4] NOTE_INSN_BASIC_BLO | 3");
    check("GIMPLE's own numbers are not RTL's", blocks.at("block 4\n", 6), "no name");
    check("the way in is no block", blocks.at("block 0", 6), "no name");
    check("a register in part set", riscv.at("15 a5 [orig:134 _4 ] [134]))"), "reg 134 | (insn 19 78 20 (set (subreg:SI (reg:DI 1 | 2");
    check("several set at once, one of them half a value", riscv.at("11 a1)"), "a1 | (expr_list (reg:DI 11 a1+4) (const_int 8 | 1");
    check("a register with brackets in its name", riscv.at("9 st(1)"), "st(1) | ;; Function void run<int>(int (*)(int))  | 1");
    check("a label's own number is no block", riscv.at("(code_label 30 21 18 4", 21), "no name");
    check("a template's name", riscv.scopes(), "12:void run<int>(int (*)(int)) [with X = int]@1-18");
}

// Any piece of a text is read without a fault: a dump cut short, bytes of it wrong.
static void cut_short() {
    for (const auto& [lang, name] : {std::pair<std::string, std::string>{"llvm-ir", "sum.ll"}, {"gimple", "sum.cpp.007t.gimple"}, {"gimple", "sum.cpp.273t.optimized"}, {"mlir", "tile.mlir"}, {"mlir", "sum.mlir"}, {"gcc-rtl", "sum.cpp.274r.expand"}, {"gcc-rtl", "sum.cpp.370r.final"}}) {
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
    check("the forms there are to choose from", names, "LLVM IR | LLVM IR, before its passes | MLIR (ClangIR) | GIMPLE | GIMPLE, optimized | GCC RTL | GCC RTL, final");
    const IrChoice llvm{ir_adapter("llvm-ir"), 0}, llvm_first{ir_adapter("llvm-ir"), 1}, gimple{ir_adapter("gimple"), 0}, optimized{ir_adapter("gimple"), 1};
    const std::string both =
        "@@ c++\nc++ (Debian 14.2.0) 14.2.0\nCopyright (C) 2024 Free Software Foundation, Inc.\n@@ clang++\nUbuntu clang version 22.1.8 (1ubuntu1)\nTarget: x86_64-pc-linux-gnu\n@@ g++-16\ng++-16 (GCC) 16.1.0\nCopyright (C) 2026 Free Software Foundation, Inc.\n";
    const std::vector<std::string> own{"c++", "-Iinc", "-Wall", "-O2", "a.cpp"};
    check("GIMPLE by the file's own compiler, its options whole", join(ir_make_command(gimple, own, both, {})), "c++ -S -fdump-tree-gimple-lineno=stdout -o /dev/null -Iinc -Wall -O2 a.cpp");
    check("LLVM IR by another, with those it takes", join(ir_make_command(llvm, own, both, {"-O3"})), "clang++ -S -emit-llvm -g -fno-discard-value-names -o - -Iinc -O2 a.cpp -O3");
    check("before its passes", join(ir_make_command(llvm_first, own, both, {})), "clang++ -S -emit-llvm -g -fno-discard-value-names -Xclang -disable-llvm-passes -o - -Iinc -O2 a.cpp");
    const IrChoice clangir{ir_adapter("mlir"), 0}, rtl_first{ir_adapter("gcc-rtl"), 0}, rtl_last{ir_adapter("gcc-rtl"), 1};
    check("MLIR by Clang", join(ir_make_command(clangir, own, both, {})), "clang++ -fclangir -emit-cir -o - -Iinc -O2 a.cpp");
    check("RTL by the file's own GCC", join(ir_make_command(rtl_first, own, both, {})), "c++ -S -fdump-rtl-expand=stdout -fdump-noaddr -o /dev/null -Iinc -Wall -O2 a.cpp");
    check("and after its last pass", join(ir_make_command(rtl_last, own, both, {"-Os"})), "c++ -S -fdump-rtl-final=stdout -fdump-noaddr -o /dev/null -Iinc -Wall -O2 a.cpp -Os");
    const std::string mac = "@@ c++\nApple clang version 21.0.0\n@@ g++\nApple clang version 21.0.0\n@@ g++-16\ng++-16 (Homebrew GCC 16.1.0) 16.1.0\nCopyright (C) 2026 Free Software Foundation, Inc.\n";
    check("where c++ and g++ are another's, by what each says it is", join(ir_make_command(optimized, own, mac, {})), "g++-16 -S -fdump-tree-optimized-lineno=stdout -o /dev/null -Iinc -O2 a.cpp");
    check("Apple's Clang makes no MLIR", join(ir_make_command(clangir, own, mac, {})), "");
    check("LLVM IR there by the file's own", join(ir_make_command(llvm, own, mac, {})).substr(0, 19), "c++ -S -emit-llvm -");
    check("none that makes it", join(ir_make_command(llvm, own, "@@ c++\nc++ 14\nCopyright (C) 2024 Free Software Foundation, Inc.\n", {})), "");
    check("for the target the file is built for", join(ir_make_command(llvm, {"riscv64-linux-gnu-g++", "-march=rv64gc", "a.cpp"}, both, {})), "clang++ -S -emit-llvm -g -fno-discard-value-names -o - --target=riscv64-linux-gnu -march=rv64gc a.cpp");
    const std::vector<std::string> look = ir_look_command(*gimple.ir, {"clang", "--target=riscv64-unknown-linux-gnu", "a.c"});
    auto times = [&](const std::string& w) { return std::to_string(std::ranges::count(look, w)); };
    check("and which are looked for", times("clang") + times("riscv64-unknown-linux-gnu-gcc") + times("riscv64-linux-gnu-gcc-14"), "111");

    // The files of each, by their names.
    std::string langs;
    for (const char* f : {"/x/sum.ll", "sum.cpp.007t.gimple", "sum.cpp.273t.optimized", "a.gimple", "notes.optimized", "tile.mlir", "sum.cpp.274r.expand", "a.rtl", "notes.expand", "sum.cpp"}) langs += (langs.empty() ? "" : " | ") + Syntax::language_for(f, "");
    check("files by their names", langs, "llvm-ir | gimple | gimple | gimple |  | mlir | gcc-rtl | gcc-rtl |  | cpp");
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
    mlir();
    rtl();
    cut_short();
    commands();
    as_syntax();
    if (failed) std::printf("%d failed\n", failed);
    else std::puts("ok");
    return failed ? 1 : 0;
}
