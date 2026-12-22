// Compilers' test suites (checkfail.hpp): lit's and DejaGnu's tests listed,
// run and reported, and each failed check read, over what the real tools
// printed (tests/suites: lit 22 over RISC-V, MSP430 and target-free tests;
// GCC 16 for x86-64 and RISC-V under DejaGnu 1.6.3); the nearest line, the
// page that shows a check, and the results in an output (buildsuites.cpp).
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "checkfail.hpp"
#include "dejagnutests.hpp"
#include "littests.hpp"
#include "tests.hpp"

using namespace blit;

static int failed = 0;
static std::string folder;

static void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& got, const std::string& part) {
    if (got.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s\n    in       %s\n", what.c_str(), part.c_str(), got.c_str());
    ++failed;
}
static std::string read(const std::string& rel) {
    std::ifstream f(folder + "/" + rel);
    std::stringstream s;
    s << f.rdbuf();
    if (s.str().empty()) is("reading " + rel, "nothing", "text");
    return s.str();
}
static const TestCase* find(const std::vector<TestCase>& tests, const std::string& id) {
    const auto at = std::ranges::find(tests, id, &TestCase::id);
    return at == tests.end() ? nullptr : &*at;
}
static const TestOutcome* outcome(const std::vector<TestOutcome>& all, const std::string& id) {
    const auto at = std::ranges::find(all, id, &TestOutcome::classname);
    return at == all.end() ? nullptr : &*at;
}
static std::string line_at(const CheckFailure& c) {
    for (const CheckLine& l : c.output)
        if (l.number == c.actual) return l.text;
    return "(none)";
}
// A check in a line: where, what, what it wants, and what is there.
static std::string said(const CheckFailure& c) {
    return std::to_string(c.line) + " " + c.check + " [" + c.expected + "] " + std::to_string(c.actual) + " [" + line_at(c) + "]" + (c.unwanted ? " unwanted" : "") + (c.partial ? " partial" : "");
}

// ---------------------------------------------------------------- lit

static void test_lit() {
    const TestAdapter& a = lit_adapter();
    std::vector<TestCase> tests = a.list(read("lit/list.txt"));
    is("lit: how many are listed", std::to_string(tests.size()), "7");
    const TestCase* t = find(tests, "Tiny :: CodeGen/RISCV/add.ll");
    if (!t) return is("lit: a test by its id", "missing", "there");
    is("lit: its name, group and file", t->name + " | " + t->group + " | " + t->source, "add.ll | Tiny :: CodeGen/RISCV | @SRC@/test/CodeGen/RISCV/add.ll");
    is("lit: nothing listed of an error", std::to_string(a.list("lit: fatal: unable to parse config file\n").size()), "0");

    const std::string some = a.run({t}, false, "/tmp/r.json");
    has("lit: the command for one", some, "-v -o /tmp/r.json");
    has("lit: and its file", some, "CodeGen/RISCV/add.ll");
    has("lit: all of them: the folders", a.run({t}, true, "/tmp/r.json"), "$(blit_top)");
    std::vector<const TestCase*> many(2000, t);
    has("lit: thousands, from a file", a.run(many, false, "/tmp/r.json"), "@/tmp/r.json.list");

    const std::vector<TestOutcome> out = a.report(read("lit/report.json"));
    std::string how;
    for (const TestOutcome& o : out) how += o.name + "=" + std::to_string(o.result) + " ";
    is("lit: how each went", how, "add.ll=2 add.ll=2 crash.test=2 fold.ll=2 ok.ll=1 un.ll=3 xf.ll=1 ");
    is("lit: no report", std::to_string(a.report("").size()), "0");

    auto checks = [&](const std::string& id) {
        const TestCase* c = find(tests, id);
        const TestOutcome* o = outcome(out, id);
        std::vector<CheckFailure> none;
        if (!c || !o) return none;
        TestCase with = *c;
        with.failure_output = o->failure_output;
        return a.suite->checks(with, read("lit" + with.source.substr(5)));
    };
    std::vector<CheckFailure> c = checks("Tiny :: CodeGen/RISCV/add.ll");
    is("lit: RISC-V's check", c.empty() ? "" : said(c[0]), "10 RV64 [addi a0, a0, 3] 11 [ addiw a0, a0, 3]");
    c = checks("Tiny :: CodeGen/MSP430/add.ll");
    is("lit: MSP430's check", c.empty() ? "" : said(c[0]), "5 CHECK [add #1, r12] 9 [ inc r12]");
    c = checks("Tiny :: Opt/fold.ll");
    is("lit: a pass's CHECK-NEXT", c.empty() ? "" : said(c[0]), "5 CHECK-NEXT [[[X:%.*]] = shl i32 %a, 2] 5 [ %r = shl i32 %a, 3]");
    c = checks("Tiny :: Opt/crash.test");
    is("lit: a RUN line that failed", c.empty() ? "" : std::to_string(c[0].line) + " " + c[0].check + " [" + line_at(c[0]) + "]", "2 RUN [opt: Unknown command line argument '-nonsense'.  Try: 'opt --help']");
    is("lit: a file is marked at its RUN line", std::to_string(a.suite->mark("; a\n; RUN: x\n")) + " " + std::to_string(a.suite->mark("int main() {}\n")), "1 -1");
}

static void test_verify() {
    // clang's -verify, and MLIR's -verify-diagnostics.
    const std::string clang =
        "error: 'expected-error' diagnostics expected but not seen: \n"
        "  File /s/a.c Line 4 (directive at /s/a.c:5): use of undeclared identifier 'q'\n"
        "error: 'expected-warning' diagnostics seen but not expected: \n"
        "  File /s/a.c Line 7: unused variable 'x'\n"
        "2 errors generated.\n";
    std::vector<CheckFailure> c = lit_checks(clang, "/s/a.c", "");
    is("clang -verify: how many", std::to_string(c.size()), "2");
    if (c.size() == 2) {
        has("clang -verify: not seen", c[0].expected, "use of undeclared identifier 'q'");
        is("clang -verify: seen, its line", std::to_string(c[1].line), "7");
    }
    c = lit_checks("/s/b.mlir:3:8: error: expected error \"bad type\" was not produced\n/s/b.mlir:9:1: error: unexpected error: op is wrong\n", "/s/b.mlir", "");
    is("MLIR's diagnostics", c.size() == 2 ? said(c[0]) + "; " + std::to_string(c[1].line) + " " + c[1].why : std::to_string(c.size()), "3 expected-error [bad type] 0 [(none)]; 9 unexpected error: op is wrong");
}

// ---------------------------------------------------------------- DejaGnu

static std::vector<CheckFailure> gcc_checks(const std::vector<TestCase>& tests, const std::vector<TestOutcome>& out, const std::string& id) {
    const TestCase* c = find(tests, id);
    const TestOutcome* o = outcome(out, id);
    if (!c || !o) return {};
    TestCase with = *c;
    with.failure_output = o->failure_output;
    return dejagnu_adapter().suite->checks(with, read("gcc" + with.source.substr(5)));
}

static void test_dejagnu() {
    const TestAdapter& a = dejagnu_adapter();
    const std::vector<TestCase> tests = a.list(read("gcc/list.txt"));
    is("DejaGnu: how many are listed", std::to_string(tests.size()), "10");
    const TestCase* add3 = find(tests, "gcc gcc.target/riscv/add3.c");
    const TestCase* plain = find(tests, "gcc gcc.c-torture/execute/plain.c");  // (no directive in it: its script runs every file there)
    if (!add3 || !plain) return is("DejaGnu: tests by their ids", "missing", "there");
    is("DejaGnu: name, group, file", add3->name + " | " + add3->group + " | " + add3->source, "add3.c | gcc.target/riscv | @SRC@/testsuite/gcc.target/riscv/add3.c");
    const std::string cmd = a.run({add3, plain}, false, "/tmp/r.txt");
    has("DejaGnu: a file by its script", cmd, "make check-gcc 'RUNTESTFLAGS=riscv.exp='\\''gcc.target/riscv/add3.c'\\'' execute.exp='\\''gcc.c-torture/execute/plain.c'\\'''");
    has("DejaGnu: all of them, in parallel", a.run({add3}, true, "/tmp/r.txt"), "make -k -j");
    std::vector<const TestCase*> many(6000, add3);
    const std::string long_cmd = a.run(many, false, "/tmp/r.txt");
    size_t makes = 0;
    for (size_t at = 0; (at = long_cmd.find("; make check-gcc", at)) != std::string::npos; ++at) ++makes;
    is("DejaGnu: thousands, in several commands", std::to_string(makes), "3");

    std::vector<TestOutcome> x86 = a.report(read("gcc/x86.log")), riscv = a.report(read("gcc/riscv.log"));
    auto how = [](const std::vector<TestOutcome>& out) {
        std::string s;
        for (const TestOutcome& o : out) s += o.name + "=" + std::to_string(o.result) + " ";
        return s;
    };
    is("DejaGnu: how each went on x86-64", how(x86), "plain.c=1 ok.c=1 run1.c=2 run2.c=2 unsup.c=3 warn1.c=2 fold1.c=2 i386.exp=2 ");
    is("DejaGnu: and on RISC-V", how(riscv), "plain.c=2 ok.c=1 run1.c=2 run2.c=2 unsup.c=3 warn1.c=2 fold1.c=2 add3.c=2 body.c=2 ");

    std::vector<CheckFailure> c = gcc_checks(tests, x86, "gcc gcc.dg/run1.c");
    is("dg-output", c.empty() ? "" : said(c[0]), "9 dg-output [value 42] 1 [value 41]");
    c = gcc_checks(tests, x86, "gcc gcc.dg/run2.c");
    is("an execution test", c.empty() ? "" : c[0].check + ": " + c[0].why, "execution test: the program failed");
    c = gcc_checks(tests, x86, "gcc gcc.dg/warn1.c");
    is("dg-warning: how many failed", std::to_string(c.size()), "3");
    if (c.size() == 3) {
        has("dg-warning, something else said", said(c[0]), "4 dg-warning [unused variable] 4 [@SRC@/testsuite/gcc.dg/warn1.c:4:19: warning: unused parameter 'unused'");
        is("dg-warning for the line above", said(c[1]), "13 dg-warning [is used uninitialized] 0 [(none)]");
        is("excess errors, at the line they name", std::to_string(c[2].line) + " " + c[2].check, "4 excess errors");
    }
    c = gcc_checks(tests, riscv, "gcc gcc.dg/tree-ssa/fold1.c");
    std::string all;
    for (const CheckFailure& f : c) all += std::to_string(f.line) + " " + f.check + " [" + f.expected + "]" + (f.unwanted ? " unwanted" : "") + "; ";
    is("a dump's scans", all, "10 scan-tree-dump optimized [return a_1\\(D\\) \\+ 1;]; 11 scan-tree-dump-times optimized [return]; 12 scan-tree-dump-not optimized [a_[0-9]+\\(D\\)] unwanted; ");
    c = gcc_checks(tests, riscv, "gcc gcc.target/riscv/add3.c");
    is("the assembler's scans", c.size() == 2 ? std::to_string(c[0].line) + " " + c[0].check + " [" + c[0].expected + "] " + c[0].why + "; " + std::to_string(c[1].line) + " " + c[1].check : std::to_string(c.size()),
       "10 scan-assembler-times [\\taddi\\ta0,a0,3] found 0 times, 1 wanted; 11 scan-assembler-not");
    if (!c.empty()) {
        is("the runs it failed in", c[0].runs, "-O0, -O1, -O2, -O3 -g, -Os, -O2 -flto -flto-partition=none, -O2 -flto");
        // What it scanned, made again.
        const std::string again = a.suite->again(*add3, c[0]);
        has("made again by the compiler's own command", again, "riscv64-linux-gnu-gcc-16  @SRC@/testsuite/gcc.target/riscv/add3.c");
        has("the file that was scanned", again, "add3.s");
        a.suite->fill(*add3, "blit-file add3.s\n\t.text\nadd3:\n\taddiw\ta0,a0,3\n\tret\n", &c[0]);
        is("and the line that is there", said(c[0]), "10 scan-assembler-times [\\taddi\\ta0,a0,3] 3 [\taddiw\ta0,a0,3]");
    }
    c = gcc_checks(tests, riscv, "gcc gcc.target/riscv/body.c");
    if (c.empty()) return is("check-function-bodies", "none", "one");
    is("check-function-bodies", std::to_string(c[0].line) + " " + c[0].check + " [" + c[0].expected + "]", "17 check-function-bodies four [\tslli\ta0,a0,3\n\tret]");
    a.suite->fill(*add3, "blit-file body.s\n\t.globl\tfour\nfour:\n.LFB1:\n\t.cfi_startproc\n\tslli\ta0,a0,2\n\tret\n\t.size\tfour, .-four\n", &c[0]);
    is("its first line that is another", std::to_string(c[0].actual) + " " + line_at(c[0]), "5 \tslli\ta0,a0,2");

    // A script that failed as a whole is a test from then on.
    TestCase add;
    const TestOutcome* script = nullptr;
    for (const TestOutcome& o : x86)
        if (o.name == "i386.exp") script = &o;
    if (script && a.suite->unlisted(tests, script->classname, &add)) {
        is("a script that failed", add.id + " | " + add.group, "gcc gcc.target/i386/i386.exp | gcc.target/i386");
        is("matched by its path after", std::to_string(a.program(add, script->classname)), "2");
    } else {
        is("a script that failed", "not taken", "taken");
    }
    is("a file's mark", std::to_string(a.suite->mark("int x;\n/* { dg-do compile } */\n")) + " " + std::to_string(a.suite->mark("int main() {}\n")), "1 -1");
}

// ISO C's and other suites': a shared folder's files belong to each tool whose script names it.
static void test_shared_folder() {
    const std::vector<TestCase> t = dejagnu_adapter().list(
        "blit-root /s\nblit-suite gcc check-gcc\nblit-exp gcc.dg/dg.exp\nblit-run gcc.dg/dg.exp\nblit-any gcc.dg/README\nblit-ref gcc.dg/dg.exp c-c++-common\nc-c++-common/x.c\n"
        "blit-suite g++ check-g++\nblit-exp g++.dg/dg.exp\nblit-ref g++.dg/dg.exp c-c++-common\nc-c++-common/x.c\n"
        "blit-suite libstdc++ check-DEJAGNU\nblit-exp libstdc++-dg/conformance.exp\n21_strings/a.cc\n");
    std::string all;
    for (const TestCase& c : t) all += c.id + " [" + c.group + "]; ";
    is("a folder two tools share", all, "gcc c-c++-common/x.c [c-c++-common (gcc)]; g++ c-c++-common/x.c [c-c++-common (g++)]; libstdc++ 21_strings/a.cc [21_strings (libstdc++)]; ");
}

// ---------------------------------------------------------------- what they share

static void test_nearest() {
    const std::vector<CheckLine> asm_lines = {{1, "add3:"}, {2, "\taddiw\ta0,a0,3"}, {3, "\tret"}};
    is("the nearest line", std::to_string(nearest_line(asm_lines, "\\taddi\\ta0,a0,3")), "1");
    is("nothing like it", std::to_string(nearest_line(asm_lines, "vsetvli zero")), "-1");
    is("a pattern of Tcl's", std::to_string(pattern_in("\\taddiw?\\ta0", asm_lines[1].text)) + std::to_string(pattern_in("\\mret\\M", asm_lines[2].text)) + std::to_string(pattern_in("\\mre\\M", asm_lines[2].text)), "110");
}

static void test_page() {
    CheckFailure c;
    c.path = "/s/add3.c", c.line = 10, c.check = "scan-assembler", c.expected = "addi", c.why = "it is not there", c.output_name = "add3.s";
    c.output = {{1, "add3:"}, {2, "\taddiw"}};
    c.actual = 2;
    CheckPage p = check_page("add3.c", c, 0, 2);
    has("a page's head", p.text, "scan-assembler at add3.c:10 \xC2\xB7 1 of 2 checks that failed\nit is not there\n");
    has("expected right above actual", p.text, "     expected  addi\n  2  actual    \taddiw\n");
    is("a style for each piece", std::to_string(p.off.size() == p.style.size()), "1");
    c.output.clear(), c.actual = 0;
    has("with no output", check_page("add3.c", c, 0, 1).text, "no output to show");
    c.unwanted = true, c.output = {{1, "\taddi"}}, c.actual = 1;
    has("what must not be there", check_page("add3.c", c, 0, 1).text, "     not wanted  addi\n  1  actual      \taddi\n");
}

static void test_line() {
    CheckFailure c;
    c.check = "scan-assembler", c.expected = "addi", c.why = "it is not there", c.runs = "-O0, -O1";
    is("a check in a line", check_line(c), "scan-assembler: it is not there: addi (-O0, -O1)");
    c.runs = "-O0, -O1, -O2, -O3 -g, -Os, -O2 -flto -flto-partition=none", c.in_words = true;
    is("without words of blit's own, its runs counted", check_line(c), "scan-assembler: it is not there (in 6 runs)");
}

static void test_builds() {
    const std::string sh = suite_builds_sh({"/b/one", "it's"}, "echo \"$@\"");
    has("builds named in the settings", sh, "/b/one");
    has("quoted", sh, "'it'\\''s'");
}

// ---------------------------------------------------------------- an output's results

static std::string scanned(const std::string& text, std::string* summary = nullptr) {
    BuildScan s("/p");
    s.feed(text);
    std::string out;
    for (const BuildScan::TestResult& r : s.test_results()) out += r.program + "=" + std::to_string(r.result) + "; ";
    if (summary) *summary = BuildScan::summary_of(s.outcome());
    return out;
}

static void test_output() {
    std::string sum;
    is("lit's results in an output",
       scanned("-- Testing: 3 tests, 3 workers --\nPASS: LLVM :: a/x.ll (1 of 3)\nFAIL: LLVM :: b/y.ll (2 of 3)\nUNSUPPORTED: LLVM :: z.ll (3 of 3)\n\nTotal Discovered Tests: 3\n  Unsupported: 1 (33.33%)\n  Passed     : 1 (33.33%)\n  Failed     : 1 (33.33%)\n", &sum),
       "LLVM :: a/x.ll=1; LLVM :: b/y.ll=2; LLVM :: z.ll=3; ");
    has("lit's count", sum, "1 failed");
    is("DejaGnu's: a file fails once one of its results has",
       scanned("\t\t=== g++ tests ===\n\nPASS: g++.dg/a.C (test for excess errors)\nFAIL: g++.dg/a.C execution test\nPASS: g++.dg/a.C scan-assembler ret\nPASS: g++.dg/b.C (test for excess errors)\n\n\t\t=== g++ Summary ===\n\n# of expected passes\t\t3\n# of unexpected failures\t1\n", &sum),
       "g++ g++.dg/a.C=1; g++ g++.dg/a.C=2; g++ g++.dg/b.C=1; ");
    has("DejaGnu's count", sum, "3 passed, 1 failed");
    is("another tool's FAIL is not one", scanned("FAIL: x\nPASS: y/z.c\n"), "");
}

int main(int argc, char** argv) {
    folder = argc > 1 ? argv[1] : "tests/suites";
    test_lit();
    test_verify();
    test_dejagnu();
    test_shared_folder();
    test_nearest();
    test_page();
    test_line();
    test_builds();
    test_output();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("compilers' test suites: all passed\n");
    return failed ? 1 : 0;
}
