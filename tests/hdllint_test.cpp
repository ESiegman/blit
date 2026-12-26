// An HDL's lint read (hdllint.hpp): slang's, GHDL's and svlint's lines,
// Verilator's and verible's, each its file, line, column, message and code.
#include <cstdio>
#include <string>
#include <vector>

#include "hdllint.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Each problem as path:line:col severity [code] message, one a line.
static std::string flat(const std::vector<BuildProblem>& v) {
    std::string out;
    for (const BuildProblem& b : v)
        out += b.path + ":" + std::to_string(b.line) + ":" + std::to_string(b.col) + " " + std::to_string(b.severity) + " [" + b.code + "] " +
               b.message + "\n";
    return out;
}

int main() {
    check("slang", flat(lint_gcc_lines("rtl/top.sv:12:5: error: unknown module 'foo' [-Wunknown-module]\n"
                                       "rtl/top.sv:12:5: note: declared here\n"
                                       "/abs/b.sv:3:1: warning: implicit net\n",
                                       "/p")),
          "/p/rtl/top.sv:12:5 1 [unknown-module] unknown module 'foo'\n/abs/b.sv:3:1 2 [] implicit net\n");
    check("ghdl", flat(lint_gcc_lines("alu.vhd:7:10:error: no declaration for \"x\"\n", "/d")), "/d/alu.vhd:7:10 1 [] no declaration for \"x\"\n");
    check("svlint", flat(lint_gcc_lines("Fail: src/a.sv:4:2 keyword_forbidden_always hint: use always_ff\n", "/q")),
          "/q/src/a.sv:4:2 2 [] keyword_forbidden_always hint: use always_ff\n");
    check("a folder with a space", flat(lint_gcc_lines("/home/u/My Designs/top.sv:12:5: error: no foo\nIn file included from my rtl/top.sv:3:\n  my rtl/a.sv:4:2: warning: x\nFail: my rtl/b.sv:4:2 rule\nerror: rtl/c.sv:1:1: y\n", "/p")),
          "/home/u/My Designs/top.sv:12:5 1 [] no foo\n/p/my rtl/a.sv:4:2 2 [] x\n/p/my rtl/b.sv:4:2 2 [] rule\n/p/rtl/c.sv:1:1 2 [] y\n");
    check("not a file's line", flat(lint_gcc_lines("Elaborating design\nnothing.txt:3:1: error: x\n", "/p")), "");
    check("verilator",
          flat(lint_lines("%Warning-WIDTHEXPAND: rtl/core.sv:30:14: Operator ADD expects 8 bits\n"
                          "                     : ... note\n"
                          "%Error: /abs/x.v:2:1: syntax error\n",
                          "/p", true)),
          "/p/rtl/core.sv:30:14 2 [WIDTHEXPAND] Operator ADD expects 8 bits\n/abs/x.v:2:1 1 [] syntax error\n");
    check("verible",
          flat(lint_lines("rtl/a.sv:5:1-10: Line length exceeds max [Style: line-length] [line-length]\n", "/p", false)),
          "/p/rtl/a.sv:5:1 2 [line-length] Line length exceeds max\n");
    check("AMD's primitives and macros, by name", std::string(amd_primitive("BUFGCE") && amd_primitive("MMCME2_BASE") && amd_primitive("FDRE") && amd_primitive("xpm_fifo_sync") ? "all" : "not") +
                                                      (amd_primitive("fifo") || amd_primitive("FDREX") || amd_primitive("bufg") || amd_primitive("") ? " more" : ""), "all");
    const std::string missing = "blit-lint: core fifo_0\n%Error: top.sv:3:3: Cannot find file containing module: 'fifo_0'\n%Error: top.sv:4:3: Cannot find file containing module: 'BUFG'\n";
    const auto kept = [&](const std::string& said) {
        std::vector<BuildProblem> found = lint_lines(said, "/p", true);
        lint_vendor(said, "/p", &found);
        return flat(found);
    };
    check("a project that is not AMD's: a primitive of its is missing", kept(missing), "/p/top.sv:4:3 1 [] Cannot find file containing module: 'BUFG'\n");
    check("one that is", kept(missing + "blit-lint: amd\n"), "");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("hdllint: all passed\n");
    return failed ? 1 : 0;
}
