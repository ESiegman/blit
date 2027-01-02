// A design as yosys gives it, read for its clock domains (cdc.hpp) and
// written into yosys's own scripts (hdlyosys.hpp): a net found by its bit
// as the module says it, the report of a design of many flip-flops in no
// time, and names in a script as one word or refused. And the report held
// against what Problems says of the same design (cdcsource.hpp): the same
// crossings and resets Gray-coded, waived and wrong.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "accepted.hpp"
#include "cdc.hpp"
#include "cdcsource.hpp"
#include "hdlindex.hpp"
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

// A Gray bus by name (grey), one made by hand in a module of its own, two
// buses as they are, and one reset let go into both clocks.
static const char kDesign[] = R"sv(module count(input logic clk, input logic rst_n, output logic [3:0] code);
  logic [3:0] n;
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) begin n <= 0; code <= 0; end
    else begin n <= n + 1; code <= n ^ (n >> 1); end
endmodule

module top(input logic clk_a, input logic clk_b, input logic rst_n, input logic [3:0] din,
           output logic [3:0] grey_b, output logic [3:0] code_b, output logic [3:0] mode_b, output logic [3:0] raw_b);
  logic [3:0] ptr_grey, code_a, mode_a, raw_a;
  count u_count(.clk(clk_a), .rst_n(rst_n), .code(code_a));
  always_ff @(posedge clk_a or negedge rst_n)
    if (!rst_n) begin ptr_grey <= 0; mode_a <= 0; raw_a <= 0; end
    else begin ptr_grey <= din; mode_a <= din; raw_a <= din; end
  logic [3:0] g1, c1;
  always_ff @(posedge clk_b or negedge rst_n)
    if (!rst_n) begin g1 <= 0; grey_b <= 0; c1 <= 0; code_b <= 0; end
    else begin g1 <= ptr_grey; grey_b <= g1; c1 <= code_a; code_b <= c1; end
  always_ff @(posedge clk_b) mode_b <= mode_a;
  always_ff @(posedge clk_b) raw_b <= raw_a;
endmodule
)sv";
// yosys 0.72's netlist of it ("proc; flatten; opt_clean"), what nothing here reads left out.
static const char kDesignFlat[] = R"js({"modules":{"top":{"attributes":{"top":"1"},"ports":{},"cells":{
"c0":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:3.3-5.53"},"connections":{"ARST":[4],"CLK":[2],"D":[25,26,27,28],"Q":[29,30,31,32]}},
"c1":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:3.3-5.53"},"connections":{"ARST":[4],"CLK":[2],"D":[33,34,35,36],"Q":[37,38,39,40]}},
"c2":{"type":"$add","port_directions":{"A":"input","B":"input","Y":"output"},"attributes":{"src":"top.sv:5.21-5.26"},"connections":{"A":[37,38,39,40],"B":["1","0","0","0"],"Y":[33,34,35,36]}},
"c3":{"type":"$xor","port_directions":{"A":"input","B":"input","Y":"output"},"attributes":{"src":"top.sv:5.36-5.48"},"connections":{"A":[37,38,39,40],"B":[38,39,40,"0"],"Y":[25,26,27,28]}},
"c4":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:20.3-20.45"},"connections":{"CLK":[3],"D":[69,70,71,72],"Q":[21,22,23,24]}},
"c5":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:19.3-19.47"},"connections":{"CLK":[3],"D":[73,74,75,76],"Q":[17,18,19,20]}},
"c6":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:16.3-18.77"},"connections":{"ARST":[4],"CLK":[3],"D":[77,78,79,80],"Q":[9,10,11,12]}},
"c7":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:16.3-18.77"},"connections":{"ARST":[4],"CLK":[3],"D":[81,82,83,84],"Q":[13,14,15,16]}},
"c8":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:16.3-18.77"},"connections":{"ARST":[4],"CLK":[3],"D":[85,86,87,88],"Q":[77,78,79,80]}},
"c9":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:16.3-18.77"},"connections":{"ARST":[4],"CLK":[3],"D":[29,30,31,32],"Q":[81,82,83,84]}},
"c10":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:12.3-14.65"},"connections":{"ARST":[4],"CLK":[2],"D":[5,6,7,8],"Q":[85,86,87,88]}},
"c11":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:12.3-14.65"},"connections":{"ARST":[4],"CLK":[2],"D":[5,6,7,8],"Q":[73,74,75,76]}},
"c12":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"top.sv:12.3-14.65"},"connections":{"ARST":[4],"CLK":[2],"D":[5,6,7,8],"Q":[69,70,71,72]}}
},"netnames":{
"c1":{"hide_name":0,"bits":[81,82,83,84]},
"clk_a":{"hide_name":0,"bits":[2]},
"clk_b":{"hide_name":0,"bits":[3]},
"code_a":{"hide_name":0,"bits":[29,30,31,32]},
"code_b":{"hide_name":0,"bits":[13,14,15,16]},
"din":{"hide_name":0,"bits":[5,6,7,8]},
"g1":{"hide_name":0,"bits":[77,78,79,80]},
"grey_b":{"hide_name":0,"bits":[9,10,11,12]},
"mode_a":{"hide_name":0,"bits":[73,74,75,76]},
"mode_b":{"hide_name":0,"bits":[17,18,19,20]},
"ptr_grey":{"hide_name":0,"bits":[85,86,87,88]},
"raw_a":{"hide_name":0,"bits":[69,70,71,72]},
"raw_b":{"hide_name":0,"bits":[21,22,23,24]},
"rst_n":{"hide_name":0,"bits":[4]},
"u_count.clk":{"hide_name":0,"bits":[2]},
"u_count.code":{"hide_name":0,"bits":[29,30,31,32]},
"u_count.n":{"hide_name":0,"bits":[37,38,39,40]},
"u_count.rst_n":{"hide_name":0,"bits":[4]}
}}}})js";

// Names that are not the register's own: an instance's with "gray" in it, a
// struct's fields, a reset and a clock behind an inverter (which yosys's proc
// folds into the flip-flop: put back here by hand, as a reader may leave them).
static const char kNames[] = R"sv(typedef struct packed { logic [1:0] op; logic [1:0] len; } req_t;

module gray_box(input logic clk, input logic [3:0] d, output logic [3:0] q);
  always_ff @(posedge clk) q <= d;
endmodule

module top(input logic clk_a, input logic clk_b, input logic rst_n, input logic [3:0] din,
           output logic [3:0] plain_b, output req_t req_b, output logic on_a, output logic on_b);
  wire rst = ~rst_n, late_b = ~clk_b;
  logic [3:0] plain;
  req_t req_a;
  gray_box u_gray(.clk(clk_a), .d(din), .q(plain));
  always_ff @(posedge clk_a) begin req_a.op <= din[3:2]; req_a.len <= din[1:0]; end
  always_ff @(posedge clk_a or posedge rst) if (rst) on_a <= 0; else on_a <= din[0];
  logic [3:0] p1;
  always_ff @(posedge clk_b) begin p1 <= plain; plain_b <= p1; end
  always_ff @(posedge clk_b) begin req_b.op <= req_a.op; req_b.len <= req_a.len; end
  always_ff @(posedge late_b or posedge rst) if (rst) on_b <= 0; else on_b <= ~on_b;
endmodule
)sv";
static const char kNamesFlat[] = R"js({"modules":{"top":{"attributes":{"top":"1"},"ports":{},"cells":{
"c0":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:4.3-4.35"},"connections":{"CLK":[2],"D":[5,6,7,8],"Q":[19,20,21,22]}},
"c1":{"type":"$not","port_directions":{"A":"input","Y":"output"},"attributes":{"src":"names.sv:18.79-18.84"},"connections":{"A":[14],"Y":[23]}},
"c2":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:18.3-18.85"},"connections":{"ARST":[50],"CLK":[51],"D":[23],"Q":[14]}},
"n0":{"type":"$not","port_directions":{"A":"input","Y":"output"},"attributes":{"src":"names.sv:9.14-9.20"},"connections":{"A":[4],"Y":[50]}},
"n1":{"type":"$not","port_directions":{"A":"input","Y":"output"},"attributes":{"src":"names.sv:9.31-9.37"},"connections":{"A":[3],"Y":[51]}},
"c3":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:17.3-17.85"},"connections":{"CLK":[3],"D":[24,25,26,27],"Q":[15,16,17,18]}},
"c4":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:16.3-16.67"},"connections":{"CLK":[3],"D":[28,29,30,31],"Q":[9,10,11,12]}},
"c5":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:16.3-16.67"},"connections":{"CLK":[3],"D":[19,20,21,22],"Q":[28,29,30,31]}},
"c6":{"type":"$adff","port_directions":{"ARST":"input","CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:14.3-14.85"},"connections":{"ARST":[4],"CLK":[2],"D":[5],"Q":[13]}},
"c7":{"type":"$dff","port_directions":{"CLK":"input","D":"input","Q":"output"},"attributes":{"src":"names.sv:13.3-13.84"},"connections":{"CLK":[2],"D":[5,6,7,8],"Q":[24,25,26,27]}}
},"netnames":{
"clk_a":{"hide_name":0,"bits":[2]},
"clk_b":{"hide_name":0,"bits":[3]},
"din":{"hide_name":0,"bits":[5,6,7,8]},
"on_a":{"hide_name":0,"bits":[13]},
"on_b":{"hide_name":0,"bits":[14]},
"p1":{"hide_name":0,"bits":[28,29,30,31]},
"plain":{"hide_name":0,"bits":[19,20,21,22]},
"plain_b":{"hide_name":0,"bits":[9,10,11,12]},
"req_a":{"hide_name":0,"bits":[24,25,26,27]},
"req_b":{"hide_name":0,"bits":[15,16,17,18]},
"rst":{"hide_name":0,"bits":[50]},
"late_b":{"hide_name":0,"bits":[51]},
"rst_n":{"hide_name":0,"bits":[4]},
"u_gray.clk":{"hide_name":0,"bits":[2]},
"u_gray.d":{"hide_name":0,"bits":[5,6,7,8]},
"u_gray.q":{"hide_name":0,"bits":[19,20,21,22]}
}}}})js";

// What is wrong with a design and not accepted: as Problems has it, and as the report from its netlist has.
struct Verdicts {
    std::string problems, report, gray;
};
static Verdicts verdicts(const char* source, const char* flat, const char* accepted) {
    const HdlIndex ix = hdl_index({{"top.sv", source}});
    const CdcSources sources = cdc_sources(ix, {{"top.sv", std::make_shared<const RtlFile>(rtl_read_verilog(source))}});
    AcceptedStore store;
    store.list = accepted_read(accepted, AcceptedForm::kAll).list, store.today = "2026-12-31";
    Netlist nl;
    std::string why;
    if (!netlist_parse(flat, &nl, &why)) return {{}, why, {}};
    auto told = [](bool reset, const std::string& from, const std::string& to) { return from + (reset ? " in " : " -> ") + to; };
    auto one = [](const std::set<std::string>& all) {
        std::string s;
        for (const std::string& x : all) s += (s.empty() ? "" : " | ") + x;
        return s;
    };
    std::set<std::string> problems, report, gray;
    for (const CdcFound& f : sources.found)
        if (f.flagged && !cdc_accepted_by(store, f.reset, CdcNames{{f.from, f.to}})) problems.insert(told(f.reset, f.from, f.to));
    const CdcReport r = cdc_report(nl, &ix, &sources);
    auto add = [&](bool reset, const std::vector<CdcNames>& all) {
        for (const CdcNames& p : all)
            if (!cdc_accepted_by(store, reset, p)) report.insert(told(reset, p[0].first, p[0].second));
        if (cdc_accepted_by(store, reset, all).empty() != std::ranges::any_of(all, [&](const CdcNames& p) { return !cdc_accepted_by(store, reset, p); })) report.insert("(a row is accepted only if all of it is)");
    };
    for (const CdcCrossing& c : r.crossings) {
        if (c.kind == CdcCrossing::kNone) add(false, c.problems);
        if (c.kind == CdcCrossing::kGray) gray.insert(c.to_reg + ": " + c.what);
    }
    for (const CdcReset& x : r.resets)
        for (const CdcReset::Bare& b : x.bare) add(true, b.problems);
    return {one(problems), one(report), one(gray)};
}

static void same_as_problems() {
    Verdicts v = verdicts(kDesign, kDesignFlat, "");
    check("nothing accepted: Problems", v.problems, "top.mode_a -> top.mode_b | top.raw_a -> top.raw_b | top.rst_n in clk_a | top.rst_n in clk_b");
    check("nothing accepted: the report", v.report, v.problems);
    check("the Gray-coded", v.gray, "c1: Gray-coded (as it is made), through 2-flop synchronizers | g1: Gray-coded (by its name), through 2-flop synchronizers");
    v = verdicts(kDesign, kDesignFlat, "crossing top.mode_a -> top.mode_b: set once, before clk_b runs\nreset top.rst_n in clk_a: clk_a is stopped while it is held\n");
    check("a crossing and a reset accepted: Problems", v.problems, "top.raw_a -> top.raw_b | top.rst_n in clk_b");
    check("a crossing and a reset accepted: the report", v.report, v.problems);

    v = verdicts(kNames, kNamesFlat, "");
    check("other names: Problems", v.problems, "gray_box.q -> top.p1 | top.req_a.len -> top.req_b.len | top.req_a.op -> top.req_b.op | top.rst_n in clk_a | top.rst_n in clk_b");
    check("other names: the report", v.report, v.problems);
    check("an instance's name makes no Gray code", v.gray, "");
    v = verdicts(kNames, kNamesFlat, "crossing gray_box.q -> top.p1: still while it is read\ncrossing top.req_a.op -> top.req_b.op: the same\nreset top.rst_n in clk_b: in step\n");
    check("other names, some accepted: Problems", v.problems, "top.req_a.len -> top.req_b.len | top.rst_n in clk_a");
    check("other names, some accepted: the report", v.report, v.problems);
}

int main() {
    same_as_problems();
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
