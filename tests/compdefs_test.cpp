// Compiler definition files (compdefs.hpp, compdefsask.hpp) on
// tests/compdefs: a small LLVM's TableGen files and a small GCC's machine
// descriptions, each with RISC-V and MSP430, and what their builds
// generated. Each read; the names its entries come to; an entry followed
// to its generated code and back; what one expands to; and what is said
// where there is nothing.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <unistd.h>

#include "compdefsask.hpp"
#include "strutil.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static std::string top;  // the trees, copied

// The question asked with the cursor on the first `at` of a file (`in`
// characters into it).
static DefAsk ask(const std::string& file, const std::string& at, size_t in = 0) {
    DefAsk a;
    a.path = top + "/" + file;
    a.text = slurp(a.path);
    const size_t i = a.text.find(at);
    if (i == std::string::npos) std::printf("FAIL: no \"%s\" in %s\n", at.c_str(), file.c_str()), ++failed, std::exit(1);
    a.line = static_cast<u32>(std::count(a.text.begin(), a.text.begin() + static_cast<std::ptrdiff_t>(i), '\n'));
    a.col = static_cast<u32>(i - (a.text.rfind('\n', i) + 1) + in);
    a.format = def_generated_by(a.path, a.text);
    if (!a.format) a.format = file.ends_with(".td") ? &kTableGenFormat : &kGccMdFormat;
    return a;
}

// "ADDI = 1, @ RISCVGenInstrInfo.inc:12 | ..."; what is said, if there are none.
static std::string shown(const DefAnswer& r) {
    std::string s;
    for (const DefRow& x : r.rows) s += (s.empty() ? "" : " | ") + x.text + " @ " + x.where;
    std::string p = r.problem;
    for (size_t i; (i = p.find(top)) != std::string::npos;) p.replace(i, top.size(), "~");
    return r.rows.empty() ? "(" + p + ")" : s;
}

static std::string made(const DefFormat& f, const std::string& file, const std::string& name) {
    const DefIndex x = def_index(f, top + "/" + file, {}, {});
    std::string s;
    for (const DefIndex::Ref r : def_find(f, x, name)) {
        s += (s.empty() ? "" : "; ") + def_title(x.at(r)) + ":";
        for (std::string n : f.made(x, r, 100)) {
            std::ranges::replace(n, kHole, '?');
            s += " " + n;
        }
    }
    return s;
}

static void tablegen() {
    const std::string rv = "llvm/lib/Target/RISCV/RISCVInstrInfo.td", msp = "llvm/lib/Target/MSP430/MSP430InstrInfo.td";
    const std::string inc = "llvm/build/lib/Target/RISCV/RISCVGenInstrInfo.inc";

    // One file read: what is in it, in order.
    DefFile f{"x.td", "include \"a.td\"\n/* def NO : X; */\nclass A<int n> : B, C<n> { int F = n; code K = [{ def NO2; }]; }\ndef : A<1>;\nlet Z = 1 in { def \"q\" : A<2>; }\nmulticlass M { def _x; defm y : N; }\n", {}, {}};
    kTableGenFormat.read(&f);
    std::string s;
    for (const CompilerDef& d : f.defs)
        if (!d.part) s += (s.empty() ? "" : "; ") + d.kind + " " + (d.name.empty() ? "-" : d.name) + (d.inside.empty() ? "" : " in " + d.inside);
    check("tablegen: a file's definitions", s, "class A; def -; def q; multiclass M; def _x in M; defm y in M");
    check("tablegen: its includes", f.includes.empty() ? "" : f.includes[0], "a.td");

    // The names an entry comes to.
    check("tablegen: a def", made(kTableGenFormat, rv, "ADDI"), "def ADDI: ADDI");
    check("tablegen: a defm's", made(kTableGenFormat, rv, "VADD_V"), "defm VADD_V: VADD_VV VADD_VX");
    check("tablegen: found by one of them", made(kTableGenFormat, rv, "VSUB_VX"), "defm VSUB_V: VSUB_VV VSUB_VX");
    check("tablegen: the other architecture's", made(kTableGenFormat, msp, "ADD16rr"), "defm ADD: ADD8rr ADD16rr");
    check("tablegen: a pasted name, by what of it is known", made(kTableGenFormat, rv, "GPR2"), "def GPR#i: GPR?");

    // To its generated code: a def, a defm's, one of a multiclass's (every user's).
    check("tablegen: ADDI's code", shown(def_generated_code(ask(rv, "def ADDI", 5), 50)),
          "ADDI = 1, // RISCVInstrInfo.td:12 @ RISCVGenInstrInfo.inc:12 | 4242U, // ADDI @ RISCVGenAsmWriter.inc:11 | "
          "case RISCV::ADDI: @ RISCVGenAsmWriter.inc:16 | // ADDI @ RISCVGenAsmWriter.inc:17 | /* 4 */ \"ADDI\\000\" @ RISCVGenInstrInfo.inc:24");
    const DefAnswer v = def_generated_code(ask(rv, "defm VADD_V"), 50);
    check("tablegen: a defm's code", v.title + ", " + std::to_string(v.rows.size()) + ": " + (v.rows.empty() ? "" : v.rows[0].where), "defm VADD_V, 4: RISCVGenAsmWriter.inc:12");
    check("tablegen: at most so many", std::to_string(def_generated_code(ask(rv, "defm VADD_V"), 1).rows.size()), "1");
    const DefAnswer m = def_generated_code(ask(msp, "def 16rr", 4), 50);
    check("tablegen: MSP430's, in a multiclass", shown(m),
          "ADD16rr = 1, // MSP430InstrInfo.td:10 @ MSP430GenInstrInfo.inc:12 | XOR16rr = 4, // MSP430InstrInfo.td:10 @ MSP430GenInstrInfo.inc:15");
    check("tablegen: none for a class", shown(def_generated_code(ask(rv, "class ALU_ri"), 50)), "(Nothing generated from class ALU_ri in ~/llvm/build (3 files read))");
    check("tablegen: outside any", shown(def_generated_code(ask(rv, "// RISC-V's"), 50)), "(No definition here: put the cursor in one, or on its name)");

    // And back.
    check("tablegen: back, by the name", shown(def_source(ask(inc, "VADD_VX", 2))), "defm VADD_V @ RISCVInstrInfo.td:27");
    check("tablegen: back, by the place on the line", shown(def_source(ask(inc, "    ADDI ", 0))), "def ADDI @ RISCVInstrInfo.td:12");
    check("tablegen: back, by the line's other name", shown(def_source(ask("llvm/build/lib/Target/RISCV/RISCVGenAsmWriter.inc", "case RISCV::ADDI", 0))), "def ADDI @ RISCVInstrInfo.td:12");
    check("tablegen: back, MSP430's", shown(def_source(ask("llvm/build/lib/Target/MSP430/MSP430GenInstrInfo.inc", "XOR8rr", 1))), "defm XOR @ MSP430InstrInfo.td:14");
    check("tablegen: back, nothing there", shown(def_source(ask(inc, "namespace", 1))), "(No definition of namespace in the files that go with RISCV.td)");

    // Go to the definition.
    check("tablegen: a class", shown(def_definition(ask(rv, "ALU_ri<0b000", 3))), "class ALU_ri @ RISCVInstrInfo.td:8");
    check("tablegen: in what it includes", shown(def_definition(ask(rv, ": Instruction", 4))), "class Instruction @ Target.td:2");
    check("tablegen: an include", shown(def_definition(ask("llvm/lib/Target/RISCV/RISCV.td", "\"RISCVInstrInfo.td\"", 3))), "RISCVInstrInfo.td @ RISCVInstrInfo.td:1");
    check("tablegen: itself", shown(def_definition(ask(rv, "ADDI", 1))), "(ADDI is defined here)");
    check("tablegen: none", shown(def_definition(ask(rv, "0b000", 1))), "(No definition of 0b000 in the files that go with RISCVInstrInfo.td)");
    DefAsk typed = ask(rv, "ADDI", 1);  // (what is typed and not saved counts)
    typed.text.replace(typed.text.find("ADDI"), 4, "ADDQ");
    check("tablegen: the text as it is now", shown(def_generated_code(typed, 50)),
          "(Nothing generated from def ADDQ in ~/llvm/build (3 files read): RISCVInstrInfo.td has changed since the compiler was built)");
    typed = ask(rv, "def XORI", 5);  // (a line added above: XORI's own line in the build is now ADDI's)
    typed.text.insert(typed.text.find("def ADDI"), "\n"), ++typed.line;
    const DefAnswer moved = def_generated_code(typed, 50);
    check("tablegen: lines moved since the build", shown(moved) + "; " + moved.note,
          "XORI = 6, // RISCVInstrInfo.td:13 @ RISCVGenInstrInfo.inc:17; RISCVInstrInfo.td has changed since the compiler was built");

    // Every entry.
    const DefAnswer all = def_entries(ask(msp, "defm ADD"));
    std::string names;
    for (const DefRow& r : all.rows) names += (names.empty() ? "" : ", ") + r.text;
    check("tablegen: every entry", names, "class IForm, multiclass Arith, def 8rr, def 16rr, defm ADD, defm XOR, def RET, class Instruction, class Register");

    // What one expands to: the generator's records, those of the entry only.
    const DefIndex x = def_index(kTableGenFormat, top + "/" + rv, {}, {});
    check("tablegen: the file for the generator", def_root(x, top + "/" + rv).substr(top.size()), "/llvm/lib/Target/RISCV/RISCV.td");
    const std::vector<std::string> args = kTableGenFormat.tool->args(def_root(x, top + "/" + rv), x.include_dirs);
    check("tablegen: what it is run with", std::to_string(args.size()) + " " + args[0] + " " + args.back().substr(top.size()), "6 --print-detailed-records /llvm/lib/Target/RISCV/RISCV.td");
    const std::string records = slurp(top + "/records.txt");
    const auto kept = kTableGenFormat.records(x, def_find(kTableGenFormat, x, "VADD_V")[0], 1);
    for (const std::string_view l : str_split(records, '\n')) kept->line(l);
    check("tablegen: its records, one kept of two", std::to_string(kept->count) + "\n" + kept->text(),
          "2\ndef VADD_VV {  // RISCVInstrInfo.td:18\n  // by way of RISCVInstrInfo.td:27, RISCVInstrInfo.td:18\n  // from (Instruction) RVInst\n"
          "  string Namespace = \"RISCV\";  // RISCVInstrInfo.td:3\n  string AsmString = \"vadd.vv\t$vd, $vs2, $vs1$vm\";  // RISCVInstrInfo.td:4\n"
          "  list<string> Predicates = [\"HasVInstructions\"];  // RISCVInstrInfo.td:26\n  int Size = 4;  // RISCVInstrInfo.td:5\n"
          "  bit isCommutable = 1;  // RISCVInstrInfo.td:17\n  bits<6> Funct6 = { 0, 0, 0, 0, 0, 0 };  // RISCVInstrInfo.td:19\n}\n");
    std::string why;
    check("tablegen: the generator's own words, where it fails",
          def_tool_run({"/bin/sh", "-c", "echo x.td:1:5: error: Expected a class name >&2; echo '  source' >&2; exit 1"}, top, kept.get(), &why) ? "ran" : why, "x.td:1:5: error: Expected a class name");
}

static void gccmd() {
    const std::string rv = "gcc/gcc/config/riscv/riscv.md", msp = "gcc/gcc/config/msp430/msp430.md", out = "gcc/build-riscv/gcc/insn-output.cc";
    check("gcc: an iterator's names", made(kGccMdFormat, rv, "add<mode>3"), "define_insn add<mode>3: addsf3 adddf3");
    check("gcc: found by one of them", made(kGccMdFormat, rv, "adddf3"), "define_insn add<mode>3: addsf3 adddf3");
    check("gcc: the other architecture's", made(kGccMdFormat, msp, "addhi3"), "define_insn add<mode>3: addqi3 addhi3");

    // To its generated code.
    check("gcc: add<mode>3's code", shown(def_generated_code(ask(rv, "\"add<mode>3\"", 2), 50)),
          "gen_addsf3 (const rtx operand0, const rtx operand1, const rtx operand2) @ insn-emit.cc:6 | gen_adddf3 (const rtx operand0, const rtx operand1, const rtx operand2) @ insn-emit.cc:13 | "
          "\"addsf3\", @ insn-output.cc:16 | \"adddf3\", @ insn-output.cc:21 | CODE_FOR_addsf3 = 1, @ insn-codes.h:6 | CODE_FOR_adddf3 = 2, @ insn-codes.h:7");
    const DefAnswer star = def_generated_code(ask(rv, "The immediate has"), 50);  // (in its C code)
    check("gcc: a nameless one's, from inside it", star.title + ": " + shown(star),
          "define_insn *addsi3_extended: /* ../../gcc/config/riscv/riscv.md:23 */ output_2 (rtx *operands ATTRIBUTE_UNUSED, rtx_insn *insn ATTRIBUTE_UNUSED) @ insn-output.cc:4 | "
          "\"*addsi3_extended\", @ insn-output.cc:26");
    check("gcc: a split's, by its place only", shown(def_generated_code(ask(rv, "reload_completed"), 50)),
          "/* ../../gcc/config/riscv/riscv.md:35 */ gen_split_1 (rtx_insn *curr_insn ATTRIBUTE_UNUSED, rtx *operands ATTRIBUTE_UNUSED) @ insn-emit.cc:18");
    check("gcc: a constant's", shown(def_generated_code(ask(rv, "UNSPEC_AUIPC", 3), 50)), "UNSPEC_AUIPC = 0, @ insn-constants.h:5");
    const DefAnswer m = def_generated_code(ask(msp, "add<mode>3", 1), 50);
    check("gcc: MSP430's, in its own build", shown(m),
          "gen_addqi3 (const rtx operand0, const rtx operand1, const rtx operand2) @ insn-emit.cc:6 | gen_addhi3 (const rtx operand0, const rtx operand1, const rtx operand2) @ insn-emit.cc:13");

    // And back.
    check("gcc: back, by the name", shown(def_source(ask("gcc/build-riscv/gcc/insn-codes.h", "CODE_FOR_adddf3", 12))), "define_insn add<mode>3 @ riscv.md:15");
    check("gcc: back, by the place above", shown(def_source(ask(out, "return which_alternative", 2))), "define_insn *addsi3_extended @ riscv.md:23");
    check("gcc: back, a constant's", shown(def_source(ask("gcc/build-riscv/gcc/insn-constants.h", "UNSPEC_FLT_QUIET", 2))), "constant UNSPEC_FLT_QUIET in unspec @ riscv.md:5");
    check("gcc: back, MSP430's", shown(def_source(ask("gcc/build-msp430/gcc/insn-emit.cc", "gen_addhi3", 2))), "define_insn add<mode>3 @ msp430.md:5");

    // Go to the definition.
    check("gcc: a predicate", shown(def_definition(ask(rv, "arith_operand", 2))), "define_predicate arith_operand @ predicates.md:1");
    check("gcc: an iterator", shown(def_definition(ask(rv, ":ANYF", 2))), "define_mode_iterator ANYF @ iterators.md:2");
    check("gcc: an attribute in <>", shown(def_definition(ask(rv, "<fmt>", 2))), "define_mode_attr fmt @ iterators.md:4");
    check("gcc: an include", shown(def_definition(ask(rv, "\"iterators.md\"", 3))), "iterators.md @ iterators.md:1");

    // What one expands to: a copy for each of its iterator's values, in a
    // file whose questions are the entry's.
    const DefExpansion e = def_expansion(ask(rv, "\"add<mode>3\"", 2), 100);
    check("gcc: expanded", e.title + " " + e.name, "define_insn add<mode>3: 2 copies add_mode_3.md");
    check("gcc: expanded, where from", def_expanded_from(kGccMdFormat, e.text).substr(top.size()), "/" + rv);
    const size_t df = e.text.find(";; ANYF = DF");
    check("gcc: expanded, the second copy", df == std::string::npos ? "" : e.text.substr(df),
          ";; ANYF = DF\n(define_insn \"adddf3\"\n  [(set (match_operand:DF            0 \"register_operand\" \"=f\")\n\t(plus:DF (match_operand:DF 1 \"register_operand\" \" f\")\n"
          "\t\t   (match_operand:DF 2 \"arith_operand\"    \" f\")))]\n  \"TARGET_HARD_FLOAT\"\n  \"fadd.d\\t%0,%1,%2\"\n  [(set_attr \"type\" \"fadd\")])\n");
    put(top + "/cache/add.md", e.text);
    check("gcc: from the expansion, that copy's code only", shown(def_generated_code(ask("cache/add.md", "fadd.d", 1), 50)),
          "CODE_FOR_adddf3 = 2, @ insn-codes.h:7 | gen_adddf3 (const rtx operand0, const rtx operand1, const rtx operand2) @ insn-emit.cc:13 | \"adddf3\", @ insn-output.cc:21");
    check("gcc: from the expansion, a definition", shown(def_definition(ask("cache/add.md", "arith_operand", 2))), "define_predicate arith_operand @ predicates.md:1");
}

// Builds found, or not.
static void builds() {
    const std::string rv = "llvm/lib/Target/RISCV/RISCVInstrInfo.td";
    fs::create_directories(top + "/some/where");
    fs::rename(top + "/llvm/build", top + "/some/where/away");
    check("no build", shown(def_generated_code(ask(rv, "def ADDI", 5), 50)), "(No build of RISCV's compiler found beside its source: name its folder in compiler.builds (Settings))");
    DefAsk a = ask(rv, "def ADDI", 5);
    a.builds = {top + "/nowhere", top + "/some/where/away"};
    fs::copy(top + "/some/where/away", top + "/some/where/other", fs::copy_options::recursive);
    DefAsk two = a;
    two.builds.push_back(top + "/some/where/other");
    const DefAnswer both = def_generated_code(two, 50);
    check("two builds: which one, said", both.rows.size() < 2 ? "" : both.rows[0].where + " " + both.rows[1].where,
          "away/lib/Target/RISCV/RISCVGenInstrInfo.inc:12 other/lib/Target/RISCV/RISCVGenInstrInfo.inc:12");
    check("a build kept elsewhere, named", std::to_string(def_generated_code(a, 50).rows.size()), "5");
    fs::remove_all(top + "/some/where/away/lib");
    check("a build with nothing built", shown(def_generated_code(a, 50)), "(No generated code in ~/some/where/away yet: build the compiler first)");
    put(top + "/lone/RISCVGenInstrInfo.inc", "/* TableGen'erated file */\nADDI\n");
    check("generated code of no build", shown(def_source(ask("lone/RISCVGenInstrInfo.inc", "ADDI"))), "(Cannot tell what RISCVGenInstrInfo.inc was generated from: its build does not say where its source is)");
    check("a file of neither kind", def_generated_by("/x/insn-emit.cc", "int x;") || def_generated_by("/x/a.cpp", "// a") ? "taken" : "no", "no");
}

int main(int argc, char** argv) {
    const fs::path from = argc > 1 ? argv[1] : "tests/compdefs";
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp ? tmp : "/tmp") + "/blit-compdefs-XXXXXX";
    if (!::mkdtemp(dir.data())) return std::puts("FAIL: no folder to work in"), 1;
    top = fs::canonical(dir).string();
    for (const auto& [name, to] : {std::pair{"llvm", "llvm"}, {"llvm-build", "llvm/build"}, {"gcc", "gcc"}, {"gcc-build-riscv", "gcc/build-riscv"}, {"gcc-build-msp430", "gcc/build-msp430"}})
        for (const fs::directory_entry& e : fs::recursive_directory_iterator(from / name)) {
            if (!e.is_regular_file()) continue;
            std::string text = slurp(e.path());
            const std::string tree = top + "/" + std::string(to).substr(0, std::string(to).find('/'));
            if (const size_t at = text.find("@SOURCE@"); at != std::string::npos) text.replace(at, 8, tree);
            put(fs::path(top) / to / fs::relative(e.path(), from / name), text);
        }
    put(top + "/records.txt", slurp(from / "records.txt"));
    tablegen();
    gccmd();
    builds();
    fs::remove_all(top);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("compdefs: all passed\n");
    return failed ? 1 : 0;
}
