// A Verilator warning waived (lintwaive.hpp): comments around its line,
// indented as it is; an entry in a .vlt, the header in a new one, none
// twice; each with its reason, and none made without one.
#include <cstdio>
#include <string>

#include "lintwaive.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const LintAround a = lint_waive_around("module m;\n    assign x = y + 1;\nendmodule\n", 2, "WIDTHEXPAND", "y is never above 7");
    check("before", a.before, "    // Waived: y is never above 7\n    // verilator lint_off WIDTHEXPAND\n");
    check("after", a.after, "    // verilator lint_on WIDTHEXPAND\n");
    check("tabs", lint_waive_around("\tx;\n", 1, "UNUSED", "later").before, "\t// Waived: later\n\t// verilator lint_off UNUSED\n");
    check("with an end", lint_waive_around("x;\n", 1, "UNUSED", "later", "2027-06-30").before, "// Waived until 2027-06-30: later\n// verilator lint_off UNUSED\n");
    const LintAround bare = lint_waive_around("x;\n", 1, "UNUSED", "");
    check("with no reason, none", bare.before + bare.after, "");
    const std::string fresh = lint_waive_vlt("", "WIDTHEXPAND", "rtl/core.sv", 12, "never above 7");
    check("a new file", fresh, "`verilator_config\n// Waived: never above 7\nlint_off -rule WIDTHEXPAND -file \"*rtl/core.sv\" -lines 12\n");
    check("not twice", lint_waive_vlt(fresh, "WIDTHEXPAND", "rtl/core.sv", 12, "again"), fresh);
    check("another", lint_waive_vlt("`verilator_config\nlint_off -rule UNUSED", "WIDTHEXPAND", "a.sv", 3, "r", "2027-01-02"),
          "`verilator_config\nlint_off -rule UNUSED\n// Waived until 2027-01-02: r\nlint_off -rule WIDTHEXPAND -file \"*a.sv\" -lines 3\n");
    check("with no reason, the file as it was", lint_waive_vlt(fresh, "WIDTHEXPAND", "a.sv", 3, ""), fresh);
    const auto may = [](const char* what, std::string_view path, std::string_view code, bool want) { check(what, lint_waivable(path, code) ? "yes" : "no", want ? "yes" : "no"); };
    may("Verilator's", "rtl/core.sv", "WIDTHEXPAND", true);
    may("on a header", "rtl/defs.svh", "UNUSEDPARAM", true);
    may("GCC's", "src/a.cpp", "-Wunused-variable", false);
    may("a code of capitals, on a C++ file", "src/a.cpp", "UNUSED", false);
    may("Vivado's", "rtl/core.sv", "Synth 8-3331", false);
    may("none", "rtl/core.sv", "", false);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("lintwaive: all passed\n");
    return failed ? 1 : 0;
}
