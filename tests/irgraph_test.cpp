// The graphs of a compiler's IR (src/editor/irgraph.hpp): each adapter's
// blocks, the ways between them and the calls, out of real dumps of
// tests/ir/sum.cpp and small ones that have what it has not (a switch, an
// invoke, a try, a call that does not come back); dominators; the pages
// made of them; and a function of 500 blocks, each of its diagrams small
// enough to read as it is drawn.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "diagramtab.hpp"
#include "ir.hpp"
#include "irgraph.hpp"

using namespace blit;

// (The adapters, which nothing else here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded llvm_ir, mlir_ir, gimple_ir, rtl_ir;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&llvm_ir, &mlir_ir, &gimple_ir, &rtl_ir};

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

std::string dir;
std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    if (!f) check("reading " + name, false);
    return s.str();
}
std::shared_ptr<const IrText> read(const char* lang, const std::string& text) {
    IrReader r(text);
    ir_adapter(lang)->read(text, r);
    return std::static_pointer_cast<const IrText>(r.take().facts);
}
size_t row(const std::string& text, u32 at) { return 1 + static_cast<size_t>(std::count(text.begin(), text.begin() + at, '\n')); }

// "NAME: BLOCK 3-5 > true BLOCK, false BLOCK | ...; calls NAME:LINE".
std::string words(const std::string& text, const IrFunction& f) {
    std::string out = f.name + ":";
    for (size_t b = 0; b < f.blocks.size(); ++b) {
        const IrBlock& k = f.blocks[b];
        out += (b ? " | " : " ") + k.name + " " + std::to_string(row(text, k.at)) + "-" + std::to_string(row(text, k.end));
        for (size_t w = 0; w < k.ways.size(); ++w) out += (w ? ", " : " > ") + (k.ways[w].when.empty() ? "" : "(" + k.ways[w].when + ") ") + f.blocks[k.ways[w].to].name;
    }
    if (!f.calls.empty()) out += "; calls";
    for (const IrCall& c : f.calls) out += " " + c.name + (c.callee == ~0u ? "" : "@" + std::to_string(c.callee));
    if (f.indirect) out += "; " + std::to_string(f.indirect) + " by pointer";
    return out;
}
std::string words(const char* lang, const std::string& text, size_t f = 0) {
    const auto t = read(lang, text);
    return f < t->functions.size() ? words(text, t->functions[f]) : "no function " + std::to_string(f) + " of " + std::to_string(t->functions.size());
}

void readers() {
    struct {
        const char* lang;
        const char* file;
        std::vector<const char*> functions;
    } const all[] = {
        {"llvm-ir", "sum.ll", {
             "_Z4normRK5Point: entry 13-24",
             "_Z5totalPK5Pointi: entry 29-35 > (true) for.body.preheader, (false) for.cond.cleanup | for.body.preheader 37-39 > for.body | for.cond.cleanup 41-44 | for.body 46-54 > (true) if.then, (false) for.inc | if.then 56-62 > for.inc | for.inc 64-70 > (true) for.cond.cleanup, (false) for.body; calls printf _Z4normRK5Point@0"}},
        {"llvm-ir", "flow.ll", {
             "_Z4pickiPFiiE: entry 12-20 > (default) sw.default, (1) sw.bb, (2, 3) sw.bb1, (4) sw.bb2, (7) sw.bb4, (9) sw.bb6 | sw.bb 22-24 > return | sw.bb1 26-28 > return | sw.bb2 30-32 > return | sw.bb4 34-37 > return | sw.bb6 39-41 > return | sw.default 43-45 | return 47-49; calls _Z4worki _Z5otherv _Z4worki _Z5otherv abort; 1 by pointer",
             "_Z5guardi: entry 61-65 > invoke.cont, (unwind) lpad | invoke.cont 67-69 > (true) if.then, (false) if.end | if.then 71-75 > unreachable, (unwind) lpad1 | lpad 77-81 > ehcleanup | lpad1 83-88 > ehcleanup | if.end 90-92 > invoke.cont2, (unwind) lpad1 | invoke.cont2 94-97 > try.cont | ehcleanup 99-107 > (true) catch10, (false) catch | catch10 109-112 > return | catch 114-116 > invoke.cont7, (unwind) lpad6 | invoke.cont7 118-120 > try.cont | lpad6 122-126 > eh.resume, (unwind) terminate.lpad | try.cont 128-130 > return | return 132-134 | eh.resume 136-137 | terminate.lpad 139-144 | unreachable 146-147; calls _ZN4LockC1Ev __cxa_allocate_exception __cxa_throw _ZN4LockD1Ev _Z4worki _ZN4LockD1Ev __cxa_begin_catch __cxa_end_catch _Z5otherv __cxa_end_catch __cxa_end_catch _Z4worki __clang_call_terminate@2",
             "__clang_call_terminate: 1 177-179; calls __cxa_begin_catch _ZSt9terminatev",
             "_Z5earlyi: entry 187-189 > (true) if.then, (false) while.cond.preheader | while.cond.preheader 191-194 > (true) while.end, (false) while.body | if.then 196-201 > (true) if.then, (false) while.cond.preheader | while.cond 203-205 > (true) while.end, (false) while.body | while.body 207-212 > (true) while.body.while.end_crit_edge, (false) while.cond | while.body.while.end_crit_edge 214-215 > while.end | while.end 217-219; calls _Z4worki _Z4worki"}},
        {"mlir", "sum.mlir", {
             "_Z4normRK5Point: bb0 60-74",
             "_Z5totalPK5Pointi: bb0 76-86 > bb1, bb2 | bb1 87-89 > bb3 | bb2 90-92 | bb3 93-99 > bb4, bb5 | bb4 100-105 > bb5 | bb5 106-112 > bb2, bb3; calls printf _Z4normRK5Point@0"}},
        {"mlir", "tile.mlir", {
             "fill: bb0 8-12",
             "sum: bb0 15-35; calls report",
             "twice: bb0 37-45",
             "run: bb0 47-50 > bb1, bb2 | bb1 51-53 > bb2 | bb2 54-60"}},
        {"gimple", "sum.cpp.007t.gimple", {
             "norm: entry 7-18",
             "total: entry 29-35 > D.3005 | D.3004 36-42 > (true) D.3008, (false) D.3009 | D.3008 43-51 > D.3009 | D.3009 52-55 > D.3005 | D.3005 56-58 > (true) D.3004, (false) D.3002 | D.3002 59-65; calls norm@0 clip@2 printf",
             "clip: entry 74-75"}},
        {"gimple", "sum.cpp.273t.optimized", {
             "norm: bb 2 15-26",
             "total: bb 2 50-59 > (true) bb 3, (false) bb 7 | bb 3 61-65 > bb 4 | bb 4 67-78 > (true) bb 5, (false) bb 6 | bb 5 80-89 > bb 6 | bb 6 91-101 > (true) bb 4, (false) bb 7 | bb 7 103-108; calls norm@0 printf"}},
        {"gimple", "flow.gimple", {
             "pick: entry 5-5 > (default) D.6015, (1) D.6009, (2, 3) D.6010, (4) D.6012, (7) D.6013, (9) D.6014 | D.6009 6-8 | D.6010 9-12 > D.6016 | D.6012 13-16 | D.6013 17-20 | D.6014 21-24 | D.6015 25-26 | D.6016 27-29; calls work other work other abort; 1 by pointer",
             "guard: entry 47-50 > (true) D.6058, (false) D.6059, (throws) finally | D.6058 51-58 > (throws) catch, after catch | catch 59-62 > after catch | after catch 63-63 > (throws) finally | D.6059 64-66 > finally | finally 67-71 > finally 2 | finally 2 72-77 > (throws) catch 2, (throws) catch 3, after finally | catch 2 78-92 > (throws, returns) finally 3 | finally 3 93-98 | catch 3 99-106 > finally 4 | finally 4 107-112 > after finally | after finally 113-114; calls Lock::Lock __cxa_allocate_exception __cxa_free_exception __cxa_throw work Lock::~Lock __builtin_eh_pointer __cxa_begin_catch __cxa_end_catch __builtin_eh_pointer __cxa_begin_catch other __cxa_end_catch work",
             "early: again 125-126 > (true) D.6072, (false) D.6073 | D.6072 127-131 > again | D.6073 132-133 > D.6075 | D.6052 134-137 > (true) D.6050, (false) D.6075 | D.6075 138-143 > (true) D.6052, (false) D.6050 | D.6050 144-146; calls work work"}},
        {"gimple", "flow.cpp.273t.optimized", {
             "pick: bb 2 16-20 > (true) bb 10, (false) bb 3 | bb 3 22-26 > (true) bb 7, (false) bb 4 | bb 4 28-32 > (true) bb 9, (false) bb 5 | bb 5 34-40 > (true) bb 13, (false) bb 6 | bb 6 42-44 > bb 14 | bb 7 46-50 > (true) bb 11, (false) bb 8 | bb 8 52-56 > (true) bb 12, (false) bb 13 | bb 9 58-60 > bb 14 | bb 10 62-64 > bb 14 | bb 11 66-69 > bb 14 | bb 12 71-73 > bb 14 | bb 13 75-76 | bb 14 78-80; calls other work work other abort; 1 by pointer",
             "guard: bb 2 103-104 > bb 3 | bb 3 106-110 > (true) bb 4, (false) bb 5 | bb 4 112-115 | bb 5 117-118 > bb 6 | bb 6 120-122 > bb 7 | bb 7 124-125 > bb 8 | bb 8 127-129 | bb 9 131-134 > bb 10 | bb 10 136-143 > (true) bb 11, (false) bb 12 | bb 11 145-150 > bb 8 | bb 12 152-155 > bb 13 | bb 13 157-159 > bb 7 | bb 14 161-165; calls Lock::Lock __cxa_allocate_exception __cxa_throw work Lock::~Lock work Lock::~Lock __builtin_eh_copy_values __builtin_eh_filter __builtin_eh_pointer __cxa_begin_catch __cxa_end_catch __builtin_eh_pointer __cxa_begin_catch other __cxa_end_catch __cxa_end_catch __builtin_eh_pointer __builtin_unwind_resume",
             "early: bb 2 187-191 > (true) bb 4, (false) bb 3 | bb 3 193-197 > bb 6 | bb 4 199-206 > (true) bb 4, (false) bb 3 | bb 5 208-214 > (true) bb 7, (false) bb 6 | bb 6 216-222 > (true) bb 5, (false) bb 7 | bb 7 224-225; calls work work"}},
        {"gcc-rtl", "sum.cpp.274r.expand", {
             "_Z4normRK5Point: bb 2 27-74",
             "_Z5totalPK5Pointi: bb 2 114-132 > bb 9, bb 4 | bb 4 133-156 > bb 5 | bb 5 157-172 > bb 7, bb 6 | bb 6 173-201 > bb 7 | bb 7 202-221 > bb 5, bb 8 | bb 8 222-227 > bb 10 | bb 9 228-232 > bb 10 | bb 10 233-260; calls _Z4normRK5Point@0 printf"}},
        {"gcc-rtl", "sum.cpp.370r.final", {
             "_Z4normRK5Point: bb 2 23-74",
             "_Z5totalPK5Pointi: bb 2 97-126 > bb 9, bb 3 | bb 3 127-164 > bb 5 | bb 4 165-186 > bb 7, bb 5 | bb 5 187-200 > bb 4, bb 6 | bb 6 201-244 > bb 4 | bb 7 245-255 > bb 8 | bb 8 256-304 | bb 9 305-315 > bb 8; calls _Z4normRK5Point@0 printf"}},
        {"gcc-rtl", "flow.cpp.274r.expand", {
             "_Z4pickiPFiiE: bb 2 55-73 > bb 12, bb 4 | bb 4 74-85 > bb 8, bb 5 | bb 5 86-97 > bb 11, bb 6 | bb 6 98-113 > bb 15, bb 7 | bb 7 114-135 > bb 17 | bb 8 136-148 > bb 13, bb 9 | bb 9 149-160 > bb 14, bb 10 | bb 10 161-166 > bb 15 | bb 11 167-194 > bb 17 | bb 12 195-222 > bb 17 | bb 13 223-254 > bb 17 | bb 14 255-277 > bb 17 | bb 15 278-294 | bb 17 295-301; calls _Z5otherv _Z4worki _Z4worki _Z5otherv abort; 1 by pointer",
             "_Z5guardi: bb 2 365-391 > bb 4 | bb 4 392-403 > bb 6, bb 5 | bb 5 404-464 | bb 6 465-485 > bb 7 | bb 7 486-508 > bb 8 | bb 8 509-536 > bb 19 | bb 10 537-577 > bb 13 | bb 12 578-585 > bb 13 | bb 13 586-601 > bb 15, bb 14 | bb 14 602-649 > bb 19 | bb 15 650-687 > bb 16 | bb 16 688-706 > bb 8 | bb 17 707-747 | bb 19 748-754; calls _ZN4LockC1Ev __cxa_allocate_exception __cxa_throw _Z4worki _ZN4LockD1Ev _Z4worki _ZN4LockD1Ev __cxa_begin_catch __cxa_end_catch __cxa_begin_catch _Z5otherv __cxa_end_catch __cxa_end_catch _Unwind_Resume",
             "_Z5earlyi: bb 2 794-809 > bb 5, bb 4 | bb 4 810-820 > bb 8 | bb 5 821-858 > bb 5, bb 6 | bb 6 859-864 > bb 4 | bb 7 865-902 > bb 10, bb 8 | bb 8 903-918 > bb 7, bb 9 | bb 9 919-919 > bb 10 | bb 10 920-926; calls _Z4worki _Z4worki"}},
    };
    for (const auto& a : all) {
        const std::string text = file(a.file);
        const auto t = read(a.lang, text);
        check(std::string(a.file) + ": its functions", std::to_string(t->functions.size()), std::to_string(a.functions.size()));
        for (size_t f = 0; f < std::min(t->functions.size(), a.functions.size()); ++f) check(a.file, words(text, t->functions[f]), a.functions[f]);
        // Cut short anywhere, it is still read.
        for (size_t n = 1; n < text.size(); n += 1 + text.size() / 60) (void)read(a.lang, text.substr(0, n));
    }
}

// Ways that have to be read as they are written, not as their order suggests.
void small() {
    check("a label with quotes, a branch of its own block", words("llvm-ir", "define void @\"a b\"(ptr %f) {\n  br label %\"x y\"\n\n\"x y\":\n  call void %f(i32 1), !dbg !7\n  call void @llvm.donothing()\n  br label %\"x y\"\n}\n"),
          "a b: 0 2-2 > x y | x y 4-7 > x y; 1 by pointer");
    check("indirectbr", words("llvm-ir", "define void @f(ptr %p) {\ne:\n  indirectbr ptr %p, [label %a, label %b]\na:\n  ret void\nb:\n  ret void\n}\n"), "f: e 2-3 > a, b | a 4-5 | b 6-7");
    check("the block after a call that does not come back, by its PHI", words("gimple", "int f (int n)\n{\n  <bb 2> :\n  if (n_1(D) > 0)\n    goto <bb 3>; [50.00%]\n  else\n    goto <bb 4>; [50.00%]\n\n  <bb 3> :\n  gone (n_1(D));\n\n  <bb 4> :\n  # _2 = PHI <0(2)>\n  return _2;\n\n}\n"),
          "f: bb 2 3-7 > (true) bb 3, (false) bb 4 | bb 3 9-10 | bb 4 12-14; calls gone");
    check("a switch's labels, in the blocks they are in", words("gimple", "int f (int n)\n{\n  <bb 2> :\n  switch (n_1(D)) <default: <L2> [50.00%], case 1 ... 3: <L0> [50.00%]>\n\n  <bb 3> :\n<L0>:\n  g ();\n\n  <bb 4> :\n<L2>:\n  return 0;\n\n}\n"),
          "f: bb 2 3-4 > (default) bb 4, (1 ... 3) bb 3 | bb 3 6-8 > bb 4 | bb 4 10-12; calls g");
}

std::string joined(const std::vector<u32>& v) {
    std::string out;
    for (const u32 k : v) out += (out.empty() ? "" : " ") + (k == ~0u ? std::string("-") : std::to_string(k));
    return out;
}

void trees() {
    check("dominators: a branch that meets again, a loop", joined(ir_dominators({{1, 2}, {3}, {3}, {4}, {3, 5}, {}, {5}}, 0)), "0 0 0 0 3 4 -");
    check("dominators: a loop with two ways in", joined(ir_dominators({{1, 2}, {2}, {1, 3}, {}}, 0)), "0 0 0 2");
    // Against what it means: without the one that dominates a node, there is no way to it.
    std::mt19937 rng(7);
    for (int round = 0; round < 60; ++round) {
        const u32 n = 2 + rng() % 14;
        std::vector<std::vector<u32>> to(n);
        for (u32 e = 0; e < n * 2; ++e) to[rng() % n].push_back(rng() % n);
        auto reached = [&](u32 without) {
            std::vector<bool> seen(n);
            std::vector<u32> next;
            if (without != 0) next.push_back(0), seen[0] = true;
            while (!next.empty()) {
                const u32 v = next.back();
                next.pop_back();
                for (const u32 w : to[v])
                    if (w != without && !seen[w]) seen[w] = true, next.push_back(w);
            }
            return seen;
        };
        const std::vector<bool> all = reached(~0u);
        const std::vector<u32> up = ir_dominators(to, 0);
        for (u32 a = 0; a < n; ++a) {
            const std::vector<bool> without = reached(a);
            for (u32 b = 0; b < n; ++b) {
                bool over = false;
                if (all[b])
                    for (u32 v = b;; v = up[v]) {
                        over |= v == a;
                        if (v == 0) break;
                    }
                if (over != (all[b] && !without[b])) check("dominators of a graph drawn at random", false);
            }
        }
    }
    for (const size_t most : {4u, 30u})
        for (int shape = 0; shape < 4; ++shape) {
            std::vector<u32> up(500);
            for (u32 v = 1; v < up.size(); ++v) up[v] = shape == 0 ? v - 1 : shape == 1 ? 0 : shape == 2 ? (v - 1) / 2 : rng() % v;
            const std::vector<u32> group = ir_groups(up, most);
            std::map<u32, std::set<u32>> tops;  // (each group's parents outside it)
            std::map<u32, size_t> size;
            for (u32 v = 0; v < up.size(); ++v) {
                ++size[group[v]];
                if (group[up[v]] != group[v]) tops[group[v]].insert(up[v]);
            }
            for (const auto& [g, n] : size)
                if (n > most || tops[g].size() > 1) check("a group is of one part of the tree, and not too large", false);
            check("few enough groups", size.size() * most < up.size() * 5);
        }
}

IrGraphPlace place_of(const std::string& ir) {
    IrGraphPlace p;
    p.tab = 7, p.source_tab = 5, p.source = "/p/sum.cpp", p.ir = ir;
    p.source_text = file("sum.cpp");
    return p;
}
std::string node(const DiagramPage& p, int k) {
    if (k < 0 || static_cast<size_t>(k) >= p.nodes.size()) return "none";
    const DiagramNode& n = p.nodes[static_cast<size_t>(k)];
    std::string out = std::to_string(n.diagram) + "/" + n.id + " " + n.about + " | " + n.file + ":" + std::to_string(n.line) + " |";
    for (const DiagramPlace& l : n.lines) out += " " + std::to_string(l.tab) + ":" + std::to_string(l.from) + "-" + std::to_string(l.to);
    return out;
}

void pages() {
    const IrShown v = ir_adapter("llvm-ir")->show(file("sum.ll"), "/p/sum.cpp", false);
    const auto t = read("llvm-ir", v.text);
    IrGraphPlace at = place_of("LLVM IR");
    at.line = v.line;
    check("the function a line of the source is in", joined(ir_functions_of(*t, v.text, v.line, 12, 19, "total")), "1");
    check("by its lines alone", joined(ir_functions_of(*t, v.text, v.line, 8, 11, "")), "0");
    check("none, where nothing is left of it", joined(ir_functions_of(*t, v.text, v.line, 100, 110, "gone")), "");
    const DiagramPage flow = ir_graph_page(IrGraphKind::kFlow, *t, v.text, 1, t->functions[1].blocks[3].at + 40, at);
    check("its title", flow.title + " | " + flow.heading, "Control flow: total | total(Point const*, int)");
    check("one diagram", std::to_string(flow.diagrams.size()), "1");
    check("the block the cursor is in, with its lines in both", node(flow, flow.chosen), "0/n3 for.body \xC2\xB7 7 lines of the source's 15 \xC2\xB7 starts a loop of 3 blocks | /p/sum.cpp:15 | 7:41-47 5:15-15");
    check("what is said of it all", flow.diagrams[0].about, "6 blocks of LLVM IR. A thick line goes back to where a loop starts.");
    const std::string& drawn = flow.diagrams[0].source;
    check("where it starts", drawn.contains("\n    n0([\"entry<br>14: for (int i"));
    check("a branch's two ways", drawn.contains("\n    n0 -->|\"true\"| n1\n    n0 -->|\"false\"| n2\n"));
    check("a loop's way back", drawn.contains("\n    n5 ==>|\"false\"| n3\n"));
    const DiagramPage tree = ir_graph_page(IrGraphKind::kDominators, *t, v.text, 1, ~u64{0}, at);
    check("no block chosen", std::to_string(tree.chosen), "-1");
    check("the tree's first", node(tree, 0), "0/n0 entry \xC2\xB7 3 lines of the source's 14 \xC2\xB7 dominates 5 more | /p/sum.cpp:14 | 7:28-30 5:14-14");
    check("the tree's lines", tree.diagrams[0].source.ends_with("    n0 --> n1\n    n0 --> n2\n    n1 --> n3\n    n3 --> n4\n    n3 --> n5\n"));
    const DiagramPage calls = ir_graph_page(IrGraphKind::kCalls, *t, v.text, 1, 0, at);
    check("the calls' title", calls.title, "Calls: sum.cpp");
    check("the function chosen", node(calls, calls.chosen), "0/n1 total(Point const*, int) \xC2\xB7 6 blocks | /p/sum.cpp:12 | 7:27-59 5:12-12 5:14-15 5:17-18");
    check("a function from elsewhere", calls.diagrams[0].source.contains("n2(\"printf\"):::away\n    n1 --> n2\n    n1 --> n0\n"));
    // An IR's own file, with nothing of a source; and one with no functions.
    IrGraphPlace own;
    own.tab = 3, own.file = "/p/tile.mlir", own.ir = "MLIR";
    const std::string tile = file("tile.mlir");
    const auto m = read("mlir", tile);
    check("an IR's own file", node(ir_graph_page(IrGraphKind::kFlow, *m, tile, 3, ~u64{0}, own), 1), "0/n1 bb1 \xC2\xB7 3 lines | /p/tile.mlir:51 | 3:51-53");
    const auto none = read("llvm-ir", "; nothing\n");
    check("no functions", ir_graph_page(IrGraphKind::kCalls, *none, "; nothing\n", ~0u, ~u64{0}, own).diagrams.at(0).why, "No function has its code in this MLIR.");
}

// A function of 500 blocks: a loop around a chain of branches, one of them a
// switch with 60 ways.
std::string large(const char* lang) {
    std::string s;
    if (lang == std::string("llvm-ir")) {
        s = "define void @large(i32 %n) {\nentry:\n  br label %b1\n";
        for (int b = 1; b < 499; ++b) {
            s += "\nb" + std::to_string(b) + ":\n  %v" + std::to_string(b) + " = add i32 %n, " + std::to_string(b) + "\n";
            if (b == 200) {
                s += "  switch i32 %n, label %b261 [\n";
                for (int c = 201; c < 261; ++c) s += "    i32 " + std::to_string(c) + ", label %b" + std::to_string(c) + "\n";
                s += "  ]\n";
            } else if (b > 200 && b < 261) {
                s += "  br label %b261\n";
            } else if (b == 498) {
                s += "  br i1 undef, label %b1, label %b499\n";
            } else if (b % 3 == 1 && b + 2 < 498) {
                s += "  br i1 undef, label %b" + std::to_string(b + 1) + ", label %b" + std::to_string(b + 2) + "\n";
            } else {
                s += "  br label %b" + std::to_string(b + 1) + "\n";
            }
        }
        return s + "\nb499:\n  ret void\n}\n";
    }
    s = "void large (int n)\n{\n";
    for (int b = 2; b < 502; ++b) {
        s += "  <bb " + std::to_string(b) + "> :\n  _" + std::to_string(b) + " = n_1(D) + " + std::to_string(b) + ";\n";
        if (b == 501) s += "  return;\n";
        else if (b % 3 == 0 && b < 498) s += "  if (n_1(D) > 0)\n    goto <bb " + std::to_string(b + 1) + ">; [50.00%]\n  else\n    goto <bb " + std::to_string(b == 300 ? 3 : b + 2) + ">; [50.00%]\n";
        s += "\n";
    }
    return s + "}\n";
}

void readable() {
    DiagramFont font;  // (not opened: measured as a monospace font is)
    DiagramStyle st;
    st.font = &font;
    st.room = 1e6f;
    for (const char* lang : {"llvm-ir", "gimple"}) {
        const std::string text = large(lang);
        const auto t = read(lang, text);
        check("500 blocks", std::to_string(t->functions.at(0).blocks.size()), "500");
        IrGraphPlace at;
        at.tab = 1, at.file = "/p/large", at.ir = lang;
        for (const IrGraphKind kind : {IrGraphKind::kFlow, IrGraphKind::kDominators}) {
            const DiagramPage p = ir_graph_page(kind, *t, text, 0, t->functions[0].blocks[321].at, at);
            check("the block chosen, on its own diagram", p.chosen >= 0 && p.nodes[static_cast<size_t>(p.chosen)].about.starts_with(t->functions[0].blocks[321].name + " "));
            size_t blocks = 0;
            float widest = 0, tallest = 0;
            for (size_t d = 0; d < p.diagrams.size(); ++d) {
                Drawing dr;
                std::vector<DiagramPlaced> placed;
                std::string err;
                check("drawn", diagram_tab_draw(p, d, -1, st, &dr, &placed, &err));
                check("few enough on each", placed.size() <= 2 * kIrGraphMost);
                widest = std::max(widest, dr.w), tallest = std::max(tallest, dr.h);
                // (Every one but the first is a part of another, and gone into from it.)
                if (d) check("a way into it", std::ranges::any_of(p.nodes, [&](const DiagramNode& n) { return n.into == static_cast<int>(d) && static_cast<int>(n.diagram) == p.diagrams[d].up; }));
            }
            for (const DiagramNode& n : p.nodes) blocks += n.into < 0;
            check("each block once", std::to_string(blocks), "500");
            // (A tab's picture is at most 4096 pixels on a side: at no less than a pixel to a point, its words are as large as they are anywhere.)
            check("none too large to be drawn at its full size", widest <= 4096 && tallest <= 4096);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/ir";
    readers();
    small();
    trees();
    pages();
    readable();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
