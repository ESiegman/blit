// ESP-IDF's ULP programs (ulp.hpp): the exports' linker script, the kind
// from sdkconfig, the FSM's 16-bit reads, and the checks.
#include <cstdio>
#include <string>

#include "ulp.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::string got;
    for (const auto& [n, a] : ulp_exports("/* ULP */\nPROVIDE ( ulp_entry = 0x50000000 );\nPROVIDE ( ulp_counter = 0x50000060 );\nPROVIDE(ulp_edge_count=0x50000064);\n"))
        got += n + "@" + std::to_string(a) + " ";
    check("the exports", got, "ulp_entry@1342177280 ulp_counter@1342177376 ulp_edge_count@1342177380 ");
    got.clear();
    // (ESP-IDF 6.1's esp32ulp_mapgen.py, for an ESP32-S3's FSM program)
    for (const auto& [n, a] : ulp_exports("/* ULP variable definitions for the linker.\n * This file is generated automatically by esp32ulp_mapgen.py utility; a = 1;\n */\nulp_entry = 0x50000000;\nulp_limit = 0x50000018;\nulp_counted = 0x50000014;\n"))
        got += n + "@" + std::to_string(a) + " ";
    check("the exports with no PROVIDE", got, "ulp_entry@1342177280 ulp_limit@1342177304 ulp_counted@1342177300 ");
    check("what is none", std::to_string(ulp_exports("a-b = 1; = 2; c = d; e =; f = 3").size()), "0");
    check("kind: off", ulp_kind("CONFIG_IDF_TARGET=\"esp32\"\n"), "");
    check("kind: FSM", ulp_kind("CONFIG_ULP_COPROC_ENABLED=y\nCONFIG_ULP_COPROC_TYPE_FSM=y\n"), "FSM");
    check("kind: RISC-V", ulp_kind("CONFIG_ULP_COPROC_ENABLED=y\nCONFIG_ULP_COPROC_TYPE_RISCV=y\n"), "RISC-V");
    check("kind: LP core", ulp_kind("CONFIG_ULP_COPROC_ENABLED=y\nCONFIG_ULP_COPROC_TYPE_LP_CORE=y\n"), "LP core");

    auto unmasked = [](const char* line) { return ulp_unmasked_read(line, "ulp_counter") ? std::string("unmasked") : std::string("fine"); };
    check("a read, whole", unmasked("    printf(\"%u\\n\", ulp_counter);"), "unmasked");
    check("a read, masked", unmasked("    uint32_t n = ulp_counter & UINT16_MAX;"), "fine");
    check("a read, masked in hex", unmasked("    n = (ulp_counter & 0xffff);"), "fine");
    check("a write", unmasked("    ulp_counter = 0;"), "fine");
    check("a declaration", unmasked("extern uint32_t ulp_counter;"), "fine");
    check("a comparison reads it", unmasked("    if (ulp_counter == 3) {"), "unmasked");
    check("another name", unmasked("    x = ulp_counter_max;"), "fine");
    check("in a comment", unmasked("    // ulp_counter counts edges"), "fine");

    UlpReport r;
    r.kind = "FSM";
    r.reserved = 512;
    UlpProgram p;
    p.name = "ulp_main";
    p.image = 600;
    p.image_known = true;
    p.vars.push_back({"ulp_counter", 0x50000060, 0, {}});
    p.vars.push_back({"ulp_spare", 0x50000064, 4, {}});
    r.programs.push_back(p);
    ulp_check(&r, {{"main/main.c", "#include \"ulp_main.h\"\nextern uint32_t ulp_counter;\nvoid f(void) {\n    ulp_counter = 0;\n    printf(\"%u\", ulp_counter);\n}\n"}});
    check("too big for what is reserved", r.problems.empty() ? "" : r.problems[0], "ulp_main takes 600 bytes of RTC memory, more than the 512 CONFIG_ULP_COPROC_RESERVE_MEM reserves for it.");
    check("the unmasked read", r.warnings.empty() ? "" : r.warnings[0].substr(0, 37), "main/main.c:5 reads ulp_counter whole");
    const std::string md = ulp_markdown(r);
    check("the page: where each is used", md.find("| ulp_counter | 0x50000060 |  | main/main.c:4, main/main.c:5 |") != std::string::npos && md.find("| ulp_spare | 0x50000064 | 4 | not used |") != std::string::npos
              ? "rows" : md, "rows");
    check("the page: its first line", md.substr(0, md.find('\n', 20)), "# ULP programs\n\nThe FSM ULP coprocessor, 512 bytes of RTC memory reserved for it.");
    UlpReport none;
    ulp_check(&none, {});
    check("none built", none.problems.empty() ? "" : none.problems[0].substr(0, 31), "No ULP program in the build: bu");

    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("ulp: all passed\n");
    return 0;
}
