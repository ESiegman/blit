// A design as yosys gives it, read for its clock domains (cdc.hpp) and
// written into yosys's own scripts (hdlyosys.hpp): a net found by its bit
// as the module says it, the report of a design of many flip-flops in no
// time, and names in a script as one word or refused.
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "cdc.hpp"
#include "hdlyosys.hpp"
#include "netlist.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// `n` registers of two flip-flops in clk_a, each read by a two-flop
// synchronizer in clk_b, as yosys's JSON has them (flattened, $dff cells).
static std::string design(u32 n) {
    std::string cells, nets = R"("clk_a": {"hide_name": 0, "bits": [2]}, "clk_b": {"hide_name": 0, "bits": [3]})";
    u32 bit = 4;
    const auto flop = [&](const std::string& name, u32 clk, u32 d, u32 q) {
        cells += (cells.empty() ? "" : ",\n") + std::string("\"") + name + R"(": {"hide_name": 0, "type": "$dff", "parameters": {"WIDTH": 1, "CLK_POLARITY": 1}, "attributes": {"src": "t.v:1.1-1.9"}, )" +
                 R"("port_directions": {"CLK": "input", "D": "input", "Q": "output"}, "connections": {"CLK": [)" + std::to_string(clk) + R"(], "D": [)" + std::to_string(d) + R"(], "Q": [)" + std::to_string(q) + "]}}";
    };
    for (u32 i = 0; i < n; ++i) {
        const std::string r = std::to_string(i);
        const u32 d = bit, q = bit + 1, m = bit + 2, s = bit + 3;
        bit += 4;
        nets += ", \"d" + r + R"(": {"hide_name": 0, "bits": [)" + std::to_string(d) + "]}, \"req" + r + R"(": {"hide_name": 0, "bits": [)" + std::to_string(q) + "]}, \"meta" + r + R"(": {"hide_name": 0, "bits": [)" +
                std::to_string(m) + "]}, \"sync" + r + R"(": {"hide_name": 0, "bits": [)" + std::to_string(s) + "]}";
        flop("a" + r, 2, d, q), flop("m" + r, 3, q, m), flop("s" + r, 3, m, s);
    }
    return R"({"creator": "a test", "modules": {"top": {"attributes": {"top": "1"}, "ports": {"clk_a": {"direction": "input", "bits": [2]}, "clk_b": {"direction": "input", "bits": [3]}}, "cells": {)" + cells + "}, \"netnames\": {" + nets + "}}}}";
}

static std::string said(const CdcReport& r) {
    std::string s = r.why;
    for (const CdcDomain& d : r.domains) s += d.clock + " " + std::to_string(d.flops) + "; ";
    for (const CdcCrossing& c : r.crossings) s += c.from_reg + " (" + c.from_domain + ") to " + c.to_reg + " (" + c.to_domain + ") " + (c.kind == CdcCrossing::kTwoFlop ? std::to_string(c.stages) + " flops" : "?") + "; ";
    return s;
}

int main() {
    Netlist nl;
    std::string why;
    // A bit in several nets: the one net_of names, shown before hidden, whichever comes first.
    check("a netlist read", netlist_parse(R"({"modules": {"top": {"ports": {}, "cells": {}, "netnames": {"$auto": {"hide_name": 1, "bits": [5, 6]}, "bus": {"hide_name": 0, "bits": [6, 7, "0"]}, "same": {"hide_name": 0, "bits": [7]}}}}})", &nl, &why) ? "" : why, "");
    const NlModule& m = nl.modules.front();
    const NlNets nets(m);
    std::string by_bit;
    for (i64 b = 4; b < 9; ++b) {
        const NlNet* const n = nets.of(b);
        by_bit += (n ? n->name : "none") + (n == m.net_of(b) ? " " : "! ");
    }
    check("a register's statement, not its declaration", std::string(netlist_statement("t.v:1.55-1.56|t.v:2.3-2.32")), "t.v:2.3-2.32");
    check("a block of several lines", std::string(netlist_statement("t.v:9.3-11.6|t.v:2.3-2.80")), "t.v:9.3-11.6");
    check("equals: the first", std::string(netlist_statement("t.v:4.1-4.9|t.v:7.1-7.9")), "t.v:4.1-4.9");
    check("one place, no columns (GHDL), none", std::string(netlist_statement("t.v:4.1-4.9")) + " " + std::string(netlist_statement("t.vhd:4|t.vhd:9")) + " [" + std::string(netlist_statement("")) + "]", "t.v:4.1-4.9 t.vhd:4 []");
    Netlist reg;
    netlist_parse(R"({"modules": {"top": {"ports": {}, "cells": {"$1": {"type": "$dff", "attributes": {"src": "t.v:1.55-1.56|t.v:2.3-2.32"}, "connections": {}}}, "netnames": {}}}})", &reg, &why);
    check("a cell has it", reg.modules.size() == 1 && reg.modules[0].cells.size() == 1 ? reg.modules[0].cells[0].src : why, "t.v:2.3-2.32");
    check("nets by their bits", by_bit, "none $auto bus bus none ");

    Netlist two, many;
    check("the crossings", netlist_parse(design(2), &two, &why) ? said(cdc_report(two)) : why, "clk_a 2; clk_b 4; req0 (clk_a) to meta0 (clk_b) 2 flops; req1 (clk_a) to meta1 (clk_b) 2 flops; ");
    // A reset synchronizer in clk_a, its output used in clk_b too: that clock's name once.
    // Where clk_b has a synchronizer of its own behind it, nothing is wrong.
    const auto resets = [&](bool own) {
        const auto flop = [](const std::string& name, const std::string& clk, const std::string& d, const std::string& q, const std::string& arst) {
            return "\"" + name + R"(": {"hide_name": 0, "type": "$adff", "port_directions": {"CLK": "input", "ARST": "input", "D": "input", "Q": "output"}, "connections": {"CLK": [)" + clk + R"(], "ARST": [)" + arst +
                   R"(], "D": [)" + d + R"(], "Q": [)" + q + "]}}";
        };
        const std::string cells = flop("s0", "2", "\"1\"", "10", "4") + "," + flop("s1", "2", "10", "11", "4") + "," + flop("a", "2", "20", "21", "11") + "," + flop("b", "3", own ? "\"1\"" : "22", "23", "11");
        Netlist n;
        const std::string json = R"({"modules": {"top": {"attributes": {"top": "1"}, "ports": {}, "cells": {)" + cells +
                                 R"(}, "netnames": {"clk_a": {"bits": [2]}, "clk_b": {"bits": [3]}, "rst": {"bits": [4]}, "rst_a": {"bits": [11]}}}}})";
        if (!netlist_parse(json, &n, &why)) return why;
        std::string s;
        for (const CdcReset& x : cdc_report(n).resets)
            if (x.net == "rst_a") s += (x.flagged ? "flagged: " : "fine: ") + x.what;
        return s;
    };
    check("a reset used in another domain", resets(false), "flagged: from a reset synchronizer in clk_a; released asynchronously in clk_b (no reset synchronizer there): flip-flops can leave reset on different cycles");
    check("a synchronizer of its own there", resets(true), "fine: from a reset synchronizer in clk_a; it resets a reset synchronizer in clk_b");

    // (With a net looked for among all of them each time, this took minutes.)
    const bool ok = netlist_parse(design(20'000), &many, &why);
    const auto from = std::chrono::steady_clock::now();
    const CdcReport big = cdc_report(many);
    const auto took = std::chrono::steady_clock::now() - from;
    check("a design of 60,000 flip-flops", ok ? std::to_string(big.crossings.size()) : why, "20000");
    check("in little time", took < std::chrono::seconds(20) ? "yes" : "no", "yes");

    const auto word = [](const std::string& s) { return yosys_word(s).value_or("(none)"); };
    check("words", word("rtl/top.v") + " " + word("my rtl/top.v") + " " + word("a;b.v") + " " + word("-top.v") + " " + word("a\"b.v") + " " + word("a\nb.v") + " " + word(""),
          "rtl/top.v \"my rtl/top.v\" \"a;b.v\" \"-top.v\" (none) (none) (none)");
    const auto script = [&](const std::vector<std::string>& files, const std::vector<std::string>& incdirs, const std::vector<std::string>& defines, const std::string& top, bool slang) {
        why.clear();
        return hdl_yosys_read(files, incdirs, defines, top, slang, &why).value_or("no: " + why);
    };
    check("a script", script({"a.v", "my b.sv"}, {"inc"}, {"N=4"}, "top", false), "read_verilog -sv -Iinc -DN=4 a.v \"my b.sv\"; hierarchy -check -top top; ");
    check("slang's, no top", script({"a.v"}, {"my inc"}, {}, "", true), "read_slang --keep-hierarchy -I \"my inc\" a.v; hierarchy -check -auto-top; ");
    check("a file it cannot name", script({"a\"b.v"}, {}, {}, "top", false), "no: yosys's scripts cannot name a\"b.v (a quote, a space or a ; in it): rename it");
    check("a top it cannot name", script({"a.v"}, {}, {}, "t\"p", true), "no: yosys's scripts cannot name t\"p (a quote, a space or a ; in it): rename it");
    check("a folder read_verilog cannot take", script({"a.v"}, {"my inc"}, {}, "top", false), "no: yosys's scripts cannot name my inc (a quote, a space or a ; in it): rename it");
    check("a define it cannot take", script({"a.v"}, {}, {"X=1; Y"}, "top", false), "no: yosys's scripts cannot name X=1; Y (a quote, a space or a ; in it): rename it");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("cdc: all passed\n");
    return failed ? 1 : 0;
}
