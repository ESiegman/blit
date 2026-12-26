// What "Fuzz the design" drives (src/editor/rtlfuzz.cpp): a module's inputs
// told apart by name into its clocks, its reset and the rest.
#include <cstdio>
#include <string>

#include "rtlfuzz.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string plan(const std::vector<std::pair<std::string, int>>& inputs) {
    const FuzzPlan p = fuzz_plan("top", inputs);
    std::string out = "clocks";
    for (const std::string& c : p.clocks) out += " " + c;
    out += "; reset " + p.reset + (p.reset_low ? " (low)" : "") + "; driven";
    for (const FuzzPort& i : p.inputs) out += " " + i.name;
    return out;
}

int main() {
    check("a clock's enable and select are driven", plan({{"clk", 1}, {"clk_en", 1}, {"clk_sel", 1}, {"clk_en_i", 1}, {"i_clk_enable", 1}, {"clk_en0", 1}, {"clk_gate", 1}}),
          "clocks clk; reset ; driven clk_en clk_sel clk_en_i i_clk_enable clk_en0 clk_gate");
    check("numbered clocks", plan({{"clk0", 1}, {"clk1", 1}, {"clk_2", 1}, {"clock3", 1}, {"CLK100MHZ", 1}, {"clk_25m", 1}}), "clocks clk0 clk1 clk_2 clock3 CLK100MHZ clk_25m; reset ; driven");
    check("those it knew before", plan({{"clk", 1}, {"clock", 1}, {"aclk", 1}, {"i_clk", 1}, {"clk_i", 1}, {"clk_a", 1}, {"sys_clk", 1}, {"bus_clock", 1}}),
          "clocks clk clock aclk i_clk clk_i clk_a sys_clk bus_clock; reset ; driven");
    check("no clocks: a wide one, words that only begin so", plan({{"clk_div", 4}, {"clken", 1}, {"clocked", 1}, {"clkm", 1}}), "clocks; reset ; driven clk_div clken clocked clkm");
    check("a clock's own reset", plan({{"clk", 1}, {"clk_rst_n", 1}, {"d", 8}}), "clocks clk; reset clk_rst_n (low); driven d");
    // The harness's constants: a first one of 0 is one like the others; none, none.
    const auto line = [](const std::vector<u64>& constants) {
        const std::string h = fuzz_harness(fuzz_plan("top", {{"clk", 1}, {"d", 8}}), constants);
        const size_t at = h.find("kConstantCount = ");
        return at == std::string::npos ? h : h.substr(at + 17, h.find(';', at) - at - 17) + (h.find("if (!kConstantCount) break;") != std::string::npos ? "" : ", not asked") + (h.find("!kConstants[0]") != std::string::npos ? ", the first asked" : "");
    };
    check("a zero first", line({0, 0x42}), "2");
    check("no constants", line({}), "0");
    if (!failed) std::puts("rtlfuzz_test: ok");
    return failed ? 1 : 0;
}
