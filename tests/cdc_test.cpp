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
    check("nets by their bits", by_bit, "none $auto bus bus none ");

    Netlist two, many;
    check("the crossings", netlist_parse(design(2), &two, &why) ? said(cdc_report(two)) : why, "clk_a 2; clk_b 4; req0 (clk_a) to meta0 (clk_b) 2 flops; req1 (clk_a) to meta1 (clk_b) 2 flops; ");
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
