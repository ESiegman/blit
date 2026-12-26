// Requirements and what cites them (src/editor/reqtrace.hpp): ids found in
// the comments and strings of C++, Python, SystemVerilog, VHDL and others,
// and nowhere else in the code; which files are tests; a requirement with
// no test listed as such; ids in no note, and ids in two; the report.
#include "reqtrace.hpp"

#include <cstdio>
#include <string>

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:\n%s\n  want:\n%s\n", what.c_str(), got.c_str(), want.c_str());
}

const std::set<std::string> kPrefixes = {"REQ-", "SYS-RX-"};

std::string cites(const std::string& path, const std::string& lang, const std::string& text) {
    std::string out;
    for (const ReqCite& c : req_cites(path, lang, text, kPrefixes)) out += (out.empty() ? "" : " ") + c.id + "@" + std::to_string(c.line) + ":" + std::to_string(c.col) + (c.test ? "t" : "");
    return out;
}

void test_cites() {
    check("C++", cites("src/a.cpp", "cpp", "// REQ-1, REQ-2: here\nint x = REQ-3;\n/* a\n   REQ-4 (REQ-4) */ log(\"REQ-5\");\n// XREQ-1 REQ-12x3 SYS-RX-7. FOO-1 req-1\n"),
          "REQ-1@0:3 REQ-2@0:10 REQ-4@3:3 REQ-5@3:25 SYS-RX-7@4:19");
    check("Python", cites("tests/test_a.py", "python", "def test_a():\n    \"\"\"REQ-1 holds.\n\n    And REQ-2.\n    \"\"\"\n    x = 1  # REQ-3\n    y = REQ-4\n"), "REQ-1@1:7t REQ-2@3:8t REQ-3@5:13t");
    check("SystemVerilog", cites("rtl/rx.sv", "systemverilog", "// REQ-1\nassign x = 8'hFF; /* REQ-2 */\nassert (x) else $error(\"REQ-3\");\n"), "REQ-1@0:3 REQ-2@1:21 REQ-3@2:24");
    check("VHDL", cites("rtl/rx.vhd", "vhdl", "x <= '1'; -- REQ-1\n"), "REQ-1@0:13");
    check("a testbench", cites("sim/rx_tb.sv", "systemverilog", "// REQ-1\n"), "REQ-1@0:3t");
    check("tests in the file they test", cites("src/lib.rs", "rust", "// REQ-1\nfn a() {}\n#[cfg(test)]\nmod tests {\n    // REQ-1\n}\n"), "REQ-1@0:3 REQ-1@4:7t");
    check("no comments known", cites("a.bin", "", "REQ-1"), "");
    check("at the cursor, else the first", req_at("// REQ-1 and REQ-2.1", 15) + " " + req_at("// REQ-1 and REQ-2", 0) + " " + req_at("x", 0) + ".", "REQ-2.1 REQ-1 .");
}

void test_report() {
    std::vector<Requirement> written = req_read("/n/Spec.md", note_read("- Samples at **16x** ^REQ-10\n- Drops | noise (9 of 16) ^REQ-2\n- See [[Bus|the bus]] ^REQ-3\n- a ^other\n").blocks);
    for (Requirement& r : req_read("/n/Old one.md", note_read("Again. ^REQ-2\n").blocks)) written.push_back(std::move(r));
    std::vector<ReqCite> found;
    for (const auto& [path, text] : {std::pair<const char*, const char*>{"src/rx.cpp", "// REQ-2\n\n// REQ-2 REQ-10 REQ-77\n"}, {"tests/rx_test.cpp", "// REQ-10\n"}})
        for (ReqCite& c : req_cites(path, "cpp", text, kPrefixes)) found.push_back(std::move(c));
    const ReqTrace t = req_trace(std::move(written), std::move(found));
    check("in words", req_sum(t), "3 requirements, 2 without a test");
    check("the report", req_report(t, "uart", "/p/my uart"),
          "# Requirements of uart\n\n3 requirements in 2 notes: 1 with a test, 1 only in the code, 1 in neither.\n"
          "\n## Without a test\n\n| Name | What it asks | Code |\n|---|---|---|\n"
          "| [REQ-2](/n/Spec.md#L2) | Drops \\| noise (9 of 16) | [src/rx.cpp:1](</p/my uart/src/rx.cpp#L1>), [3](</p/my uart/src/rx.cpp#L3>) |\n"
          "| [REQ-3](/n/Spec.md#L3) | See the bus | none |\n"
          "\n## With a test\n\n| Name | What it asks | Code | Tests |\n|---|---|---|---|\n"
          "| [REQ-10](/n/Spec.md#L1) | Samples at 16x | [src/rx.cpp:3](</p/my uart/src/rx.cpp#L3>) | [tests/rx\\_test.cpp:1](</p/my uart/tests/rx_test.cpp#L1>) |\n"
          "\n## Named in the code, in no note\n\n- **REQ-77**: [src/rx.cpp:3](</p/my uart/src/rx.cpp#L3>)\n"
          "\n## Written more than once\n\nThe first is the one that counts.\n\n- **REQ-2**: [Spec.md:2](/n/Spec.md#L2), then [Old one.md:1](</n/Old one.md#L1>)\n");
}

void test_projects() {
    const auto is = [](const char* code) { return req_code_is(code, "/home/me/Dev/uart", "/home/me") ? "yes " : "no "; };
    check("the project a note is for", std::string(is("~/Dev/uart")) + is("/home/me/Dev/uart/") + is("uart") + is("~/uart") + is("art") + is("") + is("Dev/uart"), "yes yes yes no no no no ");
}

}  // namespace

int main() {
    test_cites();
    test_report();
    test_projects();
    if (failures) std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
