// A SystemVerilog source as its compiler sees it (svpre.hpp): macros written
// out with their arguments and defaults, one arm of each `ifdef, `include
// files put in, and every line with the place it came from.
#include "svpre.hpp"

#include <cstdio>
#include <map>
#include <string>

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Without the lines and the spaces between words more than one.
static std::string flat(const std::string& s) {
    std::string o;
    for (const char c : s) {
        if (c == ' ' || c == '\n' || c == '\t') {
            if (!o.empty() && o.back() != ' ') o += ' ';
        } else {
            o += c;
        }
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

static const std::map<std::string, std::string> kFiles = {
    {"/p/inc/defs.svh", "`define WIDTH 8\nlogic from_include;\n"},
    {"/p/rtl/near.svh", "logic near;\n"},
    {"/p/rtl/again.svh", "`include \"again.svh\"\n"},
};

static SvPre run(const std::string& text, SvMacros* macros, std::string* why) {
    SvPreIo io;
    io.read = [](const std::string& p, std::string* out) {
        const auto it = kFiles.find(p);
        return it != kFiles.end() && (*out = it->second, true);
    };
    io.incdirs = {"/p/inc"};
    SvPre out;
    why->clear();
    if (!sv_preprocess("/p/rtl/a.sv", text, io, macros, &out, why) && why->empty()) *why = "?";
    return out;
}
static std::string made(const std::string& text, SvMacros macros = {}) {
    std::string why;
    const SvPre p = run(text, &macros, &why);
    return why.empty() ? flat(p.text) : "no: " + why;
}
// "file:line" of the line of the result that has `part`.
static std::string place(const std::string& text, const std::string& part) {
    SvMacros m;
    std::string why;
    const SvPre p = run(text, &m, &why);
    size_t line = 0, at = p.text.find(part);
    if (at == std::string::npos) return "not there: " + why;
    for (size_t i = 0; i < at; ++i) line += p.text[i] == '\n';
    if (line >= p.lines.size()) return "no place";
    const SvPre::Place& l = p.lines[line];
    return p.files[l.file] + ":" + std::to_string(l.line);
}

int main() {
    // Macros.
    check("a constant", made("`define W 8\nlogic [`W-1:0] a;"), "`define W 8 logic [8-1:0] a;");
    check("arguments", made("`define MAX(a, b) ((a) > (b) ? (a) : (b))\nx = `MAX(f(1, 2), {y, z});"), "`define MAX(a, b) ((a) > (b) ? (a) : (b)) x = ((f(1, 2)) > ({y, z}) ? (f(1, 2)) : ({y, z}));");
    check("a default, and an argument left out", made("`define N(x, by=1) x+by\na = `N(q); b = `N(q, 2); c = `N(q,);"), "`define N(x, by=1) x+by a = q+1; b = q+2; c = q+1;");
    check("one in another", made("`define A `B+1\n`define B 2\nx = `A;"), "`define A `B+1 `define B 2 x = 2+1;");
    check("names pasted together", made("`define FF(n) n``_q <= n``_d;\n`FF(cnt)"), "`define FF(n) n``_q <= n``_d; cnt_q <= cnt_d;");
    check("a string made of an argument", made("`define S(n) `\"n is `\\`\"n`\\`\"`\"\nx = `S(a);"), "`define S(n) `\"n is `\\`\"n`\\`\"`\" x = \"a is \\\"a\\\"\";");
    check("a body of several lines", made("`define TWO(a) \\\n  a = 1; \\\n  a = 2;\n`TWO(x)\ny"), "`define TWO(a) \\ a = 1; \\ a = 2; x = 1; x = 2; y");
    check("not in a string or a comment", made("`define X 1\ns = \"`X\"; // `X\n"), "`define X 1 s = \"`X\";");
    check("undefined again", made("`define X 1\n`undef X\n`ifdef X\na\n`else\nb\n`endif").substr(0, 2) == "no" ? "no" : "yes", "yes");
    check("a macro there is none of", made("x = `NOPE;"), "no: a.sv:1: `NOPE is not defined");
    check("what is no macro", made("`timescale 1ns/1ps\n`default_nettype none\nmodule a; endmodule"), "`timescale 1ns/1ps `default_nettype none module a; endmodule");
    // The arms.
    {
        SvMacros m;
        sv_define("FPGA", &m);
        sv_define("DEPTH=16", &m);
        const std::string text = "`ifdef FPGA\nfpga\n`elsif SIM\nsim\n`else\nasic\n`endif\n`ifndef FPGA\nx\n`endif\nd = `DEPTH;";
        check("the arm that holds", made(text, m), "fpga d = 16;");
        SvMacros sim;
        sv_define("SIM", &sim);
        sv_define("DEPTH=1", &sim);
        check("an `elsif", made(text, sim), "sim x d = 1;");
        check("inside one left out, nothing is read", made("`ifdef NO\n`ifdef FPGA\n`NOPE\n`else\n`endif\n`include \"none\"\n`endif\nok"), "ok");
        check("no `endif", made("`ifdef A\nx").substr(0, 3), "no:");
    }
    // Other files.
    check("an `include, and its macros after it", made("`include \"defs.svh\"\nlogic [`WIDTH-1:0] a;"), "`define WIDTH 8 logic from_include; logic [8-1:0] a;");
    check("one beside the source", made("`include \"near.svh\"\n"), "logic near;");
    check("one that is nowhere", made("a\n`include \"none.svh\"\n").substr(0, 3), "no:");
    check("one that includes itself", made("`include \"again.svh\"\n").substr(0, 3), "no:");
    // The places.
    const std::string src = "`include \"defs.svh\"\n`define TWO(a) \\\n  a = 1; \\\n  a = 2;\nbegin\n  `TWO(x)\n  y = `WIDTH; z = 3;\nend\n";
    check("a line of an `include", place(src, "from_include"), "/p/inc/defs.svh:2");
    check("a line after it", place(src, "begin"), "/p/rtl/a.sv:5");
    check("a macro's, where it is used", place(src, "x = 2"), "/p/rtl/a.sv:6");
    check("a line after a macro of several", place(src, "z = 3"), "/p/rtl/a.sv:7");
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
