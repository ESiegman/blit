// The IR after each of a compiler's passes (irpasses.hpp): recordings read,
// two steps compared, and the pass that added or removed a line, of three
// compilers through the one interface. The recordings in tests/ir/passes are
// real (make.sh there makes them): Clang 22's of scale.cpp with a pass of a
// plugin among its own, mlir-opt 22's of scale.mlir, and some of GCC 16's
// dumps of scale.cpp.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "irpasses.hpp"

using namespace blit;

// (The adapters and the recorders, which nothing else here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded llvm_ir, mlir_ir, gimple_ir, rtl_ir;
extern const PassesAdded llvm_passes, mlir_passes, gcc_passes;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&llvm_ir, &mlir_ir, &gimple_ir, &rtl_ir};
[[gnu::used]] static const PassesAdded* const recorders[] = {&llvm_passes, &mlir_passes, &gcc_passes};

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string dir = "tests/ir/passes";

static std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static const PassRecorder& by(const std::string& ir) {
    for (const PassRecorder* r : pass_recorders())
        if (r->ir == ir) return *r;
    std::printf("FAIL: no recorder for %s\n", ir.c_str());
    std::exit(1);
}

static u32 unit(const PassRecord& r, const std::string& name) {
    for (u32 u = 0; u < r.units.size(); ++u)
        if (r.units[u].name == name) return u;
    return ~0u;
}

static u32 step(const PassRecord& r, const std::string& name) {
    for (u32 k = 0; k < r.steps.size(); ++k)
        if (r.steps[k].name == name) return k;
    return ~0u;
}

static std::string counted(const PassCount& c) { return "+" + std::to_string(c.added) + "-" + std::to_string(c.removed); }

// The steps that changed a function (~0: anything), each with its lines.
static std::string changes(const PassRecord& r, u32 u) {
    std::string out;
    for (u32 k = 0;;) {
        const u32 next = pass_next(r, k, 1, u);
        if (next == k) return out;
        k = next;
        out += (out.empty() ? "" : " ") + r.steps[k].name + counted(pass_count(r, k, u));
    }
}

// A comparison's lines that changed.
static std::string changed(const PassDiff& d) {
    std::string out;
    std::istringstream in(d.text);
    std::string l;
    for (size_t k = 0; std::getline(in, l); ++k)
        if (k < d.sign.size() && d.sign[k]) out += (out.empty() ? "" : "|") + std::string(d.sign[k] == 1 ? "+" : "-") + (d.line[k] ? std::to_string(d.line[k]) : "") + " " + l.substr(std::min(l.find_first_not_of(" \t"), l.size()));
    return out;
}

static std::string hits(const PassRecord& r, const std::string& text, u32 u = ~0u) {
    std::string out;
    for (const PassHit& h : pass_find(r, text, u)) out += (out.empty() ? "" : "|") + (h.step ? (h.added ? "+" : "-") + r.steps[h.step].name : std::string("start")) + " " + r.units[h.unit].name + ": " + h.line;
    return out;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

// What holds of any recording: each step's texts put together from its
// changes, every comparison with as many lines as its text, and the counts.
static void sound(const std::string& what, const PassRecord& r) {
    for (u32 k = 0; k < r.steps.size(); ++k) {
        const PassDiff d = pass_diff(r, k ? k - 1 : 0, k);
        const size_t lines = d.text.empty() ? 0 : 1 + static_cast<size_t>(std::ranges::count(d.text, '\n'));
        check(what + ": a sign and a source line for each line of step " + std::to_string(k), d.sign.size() == lines && d.line.size() == lines);
        if (k) check(what + ": what step " + std::to_string(k) + " changed", counted(d.count), counted(pass_count(r, k)));
        check(what + ": compared with itself, step " + std::to_string(k), counted(pass_diff(r, k, k).count), "+0-0");
        const PassDiff only = pass_diff(r, k ? k - 1 : 0, k, ~0u, false);
        check(what + ": the text alone of step " + std::to_string(k), only.text, pass_diff(r, k, k).text);
        for (const u32 h : d.hunks) check(what + ": a change starts on a changed line", h < d.sign.size() && d.sign[h] != 0);
    }
    for (u32 k = 0; k < r.steps.size(); ++k) {  // (there and back)
        const u32 next = pass_next(r, k, 1);
        if (next != k && pass_next(r, k, -1) != k) check(what + ": back from the step after " + std::to_string(k), pass_next(r, next, -1) <= next);
    }
}

static void llvm() {
    const PassRecord r = pass_read(by("llvm-ir"), file("llvm.txt"), "/src/scale.cpp");
    sound("LLVM", r);
    const u32 total = unit(r, "_Z5totalPKii"), clear = unit(r, "_Z5clearPii"), twice = unit(r, "_ZL5twicei"), stamp = step(r, "StampTheReturns");
    check("LLVM: every pass is a step, and no manager of them", std::to_string(r.steps.size()), "216");
    check("LLVM: the first is what they get", r.steps[0].name, "The IR the passes get");
    check("LLVM: what a function went through", changes(r, total).substr(0, 125), "SimplifyCFGPass+4-10 SROAPass+8-27 GlobalOptPass+2-2 InstCombinePass+3-3 InlinerPass+2-2 PostOrderFunctionAttrsPass+1-1 Reass");
    check("LLVM: a function inlined is gone, though the compiler does not say so", r.units[twice].texts.back().gone && r.steps[r.units[twice].texts.back().step].name == "InlinerPass");
    // The plugin's pass, by its name, with its change, after all of the compiler's own on it.
    check("LLVM: a plugin's pass", changed(pass_diff(r, stamp - 1, stamp, total)), "-7 ret i32 %s.0.lcssa|+ %stamped = xor i32 %s.0.lcssa, 42|+7 ret i32 %stamped");
    check("LLVM: and only there", counted(pass_count(r, stamp, clear)) + counted(pass_count(r, stamp + 1, clear)), "+0-0+0-0");
    check("LLVM: it ran on that function", r.steps[stamp].ran_on(total) && !r.steps[stamp].ran_on(clear));
    check("LLVM: the pass that added a line", hits(r, "xor i32"), "+StampTheReturns _Z5totalPKii: %stamped = xor i32 %s.0.lcssa, 42");
    check("LLVM: one there from the start, and the pass that removed it", hits(r, "%s = alloca", total), "start _Z5totalPKii: %s = alloca i32, align 4|-SROAPass _Z5totalPKii: %s = alloca i32, align 4");
    check("LLVM: none has such a line", hits(r, "no such line"), "");
    // A loop's pass whose loop is gone: in the function that had it, not in the others.
    u32 gone = 0;
    while (gone < r.steps.size() && r.steps[gone].note.empty()) ++gone;
    check("LLVM: a pass whose loop is gone", gone < r.steps.size() && r.steps[gone].name == "LoopDeletionPass" && r.steps[gone].on == "loop %for.body" && r.steps[gone].ran_on(clear) && !r.steps[gone].ran_on(total));
    check("LLVM: a line's function", pass_unit_of_line(r, 7) == total && pass_unit_of_line(r, 11) == clear && pass_unit_of_line(r, 2) == twice && pass_unit_of_line(r, 3) == ~0u);
    check("LLVM: any two steps", counted(pass_diff(r, 0, static_cast<u32>(r.steps.size() - 1), total).count) != "+0-0");
    // A compiler that stopped in a pass: what there is, and why.
    const std::string text = file("llvm.txt");
    const PassRecord half = pass_read(by("llvm-ir"), text.substr(0, text.find("*** IR Dump After ReassociatePass")) + "\n@@ stopped\n  ret void\n}\nAssertion failed: x\n", "/src/scale.cpp");
    check("LLVM: stopped", half.stopped, "Assertion failed: x");
    check("LLVM: with the steps before it", half.steps.back().name, "SimplifyCFGPass");
    for (size_t cut = 0; cut < text.size(); cut += 997) pass_read(by("llvm-ir"), std::string_view(text).substr(0, cut), "/src/scale.cpp");
}

static void mlir() {
    const PassRecord r = pass_read(by("mlir"), file("mlir.txt"), "/src/scale.mlir");
    sound("MLIR", r);
    check("MLIR: the steps", changes(r, ~0u), "CanonicalizerPass+0-1 CSEPass+1-2 SCFToControlFlowPass+11-6");
    check("MLIR: a pass with its options", r.steps[2].detail, "cse");
    check("MLIR: a value's number alone is no change", changed(pass_diff(r, 0, 1)), "-6 %0 = arith.addi %c0_i32, %c0_i32 : i32");
    check("MLIR: two loads made one", changed(pass_diff(r, 1, 2)), "-9 %2 = memref.load %arg0[%arg2] : memref<?xi32>|-10 %3 = arith.addi %1, %2 : i32|+10 %2 = arith.addi %1, %1 : i32");
    check("MLIR: the pass that removed a line", hits(r, "scf.for").substr(0, 12) + hits(r, "scf.for").substr(hits(r, "scf.for").find('|'), 40), "start total:|-SCFToControlFlowPass total: %0 = scf.f");
    check("MLIR: the RUN line's command", pass_run_line(by("mlir"), file("scale.mlir"), "/t/a b.mlir"), "mlir-opt '/t/a b.mlir' --canonicalize --cse --convert-scf-to-cf");
    check("MLIR: no RUN line", pass_run_line(by("mlir"), "module {}\n", "/t/a.mlir"), "");
}

// GCC's dumps as its recorder's command puts them one after another.
static std::string gcc_dumps() {
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator(dir + "/gcc")) names.push_back(e.path().filename().string());
    std::ranges::sort(names);
    std::string out;
    for (const std::string& n : names) out += "\n@@ pass " + n + "\n" + file("gcc/" + n);
    return out;
}

static void gcc() {
    const PassRecord r = pass_read(by("gimple"), gcc_dumps(), "/src/scale.cpp");
    sound("GCC", r);
    const u32 total = unit(r, "_Z5totalPKii"), twice = unit(r, "_ZL5twicei"), last = static_cast<u32>(r.steps.size() - 1);
    check("GCC: the steps", changes(r, total), "cfg+23-18 ssa+18-12 forwprop1+3-7 inline+20-15 fre3+1-5 ivopts+38-20 optimized+11-23 expand+85-40 vregs+16-16 combine+56-56 final+54-58");
    check("GCC: one that changed nothing", counted(pass_count(r, step(r, "ccp2"))) + (r.steps[step(r, "ccp2")].changed ? "!" : ""), "+0-0");
    check("GCC: the pass that inlined a function", hits(r, "twice (_", total), "start _Z5totalPKii: D.4625 = twice (_4);|-ssa _Z5totalPKii: D.4625 = twice (_4);|+ssa _Z5totalPKii: _15 = twice (_4);|-inline _Z5totalPKii: _15 = twice (_4);");
    check("GCC: which is gone then", r.units[twice].texts.back().gone && r.units[twice].texts.back().step == step(r, "inline"));
    check("GCC: from one IR to the other", pass_diff(r, 1, 1).lang + " " + pass_diff(r, last, last).lang, "gimple gcc-rtl");
    check("GCC: a line's function", pass_unit_of_line(r, 6) == total && pass_unit_of_line(r, 2) == twice);
    check("GCC: a dump file by its name", by("gimple").recorded("scale.cpp.125t.fre3", {}) && by("gimple").recorded("out.cpp.307r.combine", {}) && !by("gimple").recorded("scale.cpp", {}));
    check("GCC: the others beside it", by("gimple").gather("/t/scale.cpp.125t.fre3").back(), "/t/scale.cpp.");
}

static void commands() {
    const std::string clang = joined(by("llvm-ir").command({"clang++", "-O2", "a.cpp"}));
    check("LLVM: how its compiler is asked", clang.ends_with("clang++ -S -emit-llvm -g -fno-discard-value-names -mllvm -print-changed -o - -O2 a.cpp"));
    const std::string gcc = joined(by("gimple").command({"g++", "-O2", "a.cpp"}));
    check("GCC: how its compiler is asked", gcc.ends_with("g++ -S -fdump-tree-all-lineno -fdump-ipa-all-lineno -fdump-rtl-all -fdump-noaddr -fdump-unnumbered-links -O2 a.cpp"));
    std::string names;
    const std::string opt = joined(by("llvm-ir").tool_command({"opt", "-S", "--disable-output", "-passes=sroa", "-o", "x", "a.ll"}));
    check("LLVM: how its tool is asked", opt.ends_with("@@ end opt -passes=sroa a.ll -S -o - -print-changed"));
    for (const PassRecorder* r : pass_recorders()) names += (names.empty() ? "" : ", ") + r->name;
    check("the recorders", names, "LLVM's passes, MLIR's passes (ClangIR), GCC's passes");
    for (const PassRecorder* r : pass_recorders())
        for (const std::string_view none : {"", "\n", "no IR here\n", "*** IR Dump After", "@@ pass ", "// -----// IR Dump "}) check(r->name + ": no recording in " + std::string(none), pass_read(*r, none, "/a.cpp").units.empty());
}

int main(int argc, char** argv) {
    if (argc > 1) dir = argv[1];
    llvm();
    mlir();
    gcc();
    commands();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("irpasses: ok");
    return 0;
}
