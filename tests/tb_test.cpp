// Testbenches written from a module's ports, and from a dump (tbgen.hpp,
// tbreplay.hpp), nothing started: the plan of a module (its clocks, its
// resets, the parameters and packages its ports' types need), the sources
// it needs, a replay's steps from a dump written here, and what cannot be
// replayed. "blit_tb_test write ..." writes them for tb_runs.py, which runs
// them in the simulators there are.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "tbgen.hpp"
#include "tbreplay.hpp"
#include "wave.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    no \"%s\" in\n%s\n", what, part.c_str(), text.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : " ") + x;
    return s;
}

static std::string names(const std::vector<HdlPort>& v) {
    std::vector<std::string> n;
    for (const HdlPort& p : v) n.push_back(p.name);
    return joined(n);
}

// A plan in a line: its clocks, its resets (+ high, - low), and the rest.
static std::string said(const TbPlan& p) {
    std::string s = "clocks " + joined(p.clocks) + "; resets";
    for (const TbReset& r : p.resets) s += std::string(r.high ? " +" : " -") + r.name;
    s += "; in " + names(p.inputs) + "; out " + names(p.outputs);
    if (!p.inouts.empty()) s += "; inout " + names(p.inouts);
    if (!p.imports.empty()) s += "; imports " + joined(p.imports);
    if (!p.interface.empty()) s += "; interface " + p.interface;
    return s;
}

static TbPlan plan_of(const std::string& path, const std::string& text, const std::string& module) {
    const HdlIndex ix = hdl_index({{path, text}});
    return tb_plan(ix.modules.at(module), text, ix);
}

static void plans() {
    check("a clock and a reset by what the processes run on, whatever their names", said(plan_of("a.sv", R"(module a (input logic tick, input logic clear, input logic d, output logic q);
    always_ff @(posedge tick or posedge clear) if (clear) q <= 0; else q <= d;
endmodule)", "a")), "clocks tick; resets +clear; in d; out q");
    check("by their names where only instances use them", said(plan_of("b.sv", R"(module b (input clk_a, clk_b, clk_en, rst_ni, input [3:0] clk_sel, input reset, output q, inout sda); endmodule)", "b")),
          "clocks clk_a clk_b; resets -rst_ni +reset; in clk_en clk_sel; out q; inout sda");
    check("a function's and a task's arguments are no ports", said(plan_of("f.sv", R"(module f (a, q); input a;
    import "DPI-C" function int c(input int x); function [3:0] g(input [3:0] y, input z); g = y; endfunction
    task h; input i; output o; begin o = i; end endtask output q; endmodule)", "f")),
          "clocks ; resets; in a; out q");
    const std::string typed = R"(package p; typedef enum logic [1:0] {A, B = 2, C} op_t; endpackage
import q_pkg::word_t;
module other import not_mine::*; (input x); endmodule
module c import p::*, r_pkg::*; #(parameter int W = 8, parameter type T = logic [3:0], localparam int N = $clog2(W), localparam int UNUSED = 1)
  (input wire logic clk, input op_t op, input var logic signed [W-1:0][N:0] a, input p::op_t b [2], input T t, output reg [N-1:0] q);
  localparam int INSIDE = 3;
endmodule)";
    const TbPlan c = plan_of("c.sv", typed, "c");
    check("its header's packages, and the file's", said(c), "clocks clk; resets; in op a b t; out q; imports q_pkg::word_t p::* r_pkg::*");
    check("the parameters its ports need", tb_params_text(c, ""), "localparam W      = 8;\nlocalparam type T = logic [3:0];\nlocalparam N      = $clog2(W);\n");
    std::string types;
    for (const HdlPort& p : c.ports) types += p.name + ": " + tb_type(p) + (p.array.empty() ? "" : " " + p.array) + "; ";
    check("its ports' types", types, "clk: logic; op: op_t; a: logic signed [W-1:0][N:0]; b: p::op_t [2]; t: T; q: logic [N-1:0]; ");
    std::string choices;
    for (const auto& [n, v] : c.choices) {
        choices += n + ":";
        for (const u64 x : v) choices += " " + std::to_string(x);
        choices += "; ";
    }
    check("an enumeration's values", choices, "op: 0 2 3; ");
    check("a list of names shares its type", said(plan_of("d.sv", "module d (input logic [7:0] a, b, output logic y); endmodule", "d")), "clocks ; resets; in a b; out y");
    check("an interface", said(plan_of("e.sv", "interface bus_if; logic v; endinterface\nmodule e (input clk, bus_if.slave bus, output y); endmodule", "e")), "clocks clk; resets; in ; out y; interface bus");
    check("Verilog of 1995", said(plan_of("f.v", "module f (clk, a, y); input clk; input [3:0] a; output [3:0] y; reg [3:0] y; endmodule", "f")), "clocks clk; resets; in a; out y");
}

static void sources() {
    const std::vector<TbSource> all = {{"a_top.sv", "module top; import p::*; mid u (); endmodule"},     {"b_mid.sv", "module mid; q::t x; endmodule"}, {"other.sv", "module other; endmodule"},
                                       {"other_tb.sv", "module other_tb; top t(); endmodule"},              {"p.sv", "package p; import q::*; endpackage"}, {"q.sv", "package q; typedef int t; endpackage"},
                                       {"defs.sv", "`define X 1\ntypedef int loose_t;"}};
    check("in the order needed, no more than is", joined(tb_sources(all, false, "top")), "defs.sv q.sv b_mid.sv p.sv a_top.sv");
    check("in a list's own order", joined(tb_sources(all, true, "mid")), "b_mid.sv q.sv defs.sv");
    const std::vector<TbSource> vhdl = {{"e.vhd", "use work.k.all; entity E is end entity; "}, {"e_rtl.vhd", "architecture rtl of e is begin u : entity work.sub; end;"},
                                        {"k.vhd", "package K is end;"}, {"kb.vhd", "package body k is end;"}, {"sub.vhd", "entity sub is end;"}, {"tb.vhd", "entity tb is end;"}};
    check("VHDL's: an entity, its architecture, its packages and their bodies", joined(tb_sources(vhdl, false, "e")), "k.vhd kb.vhd e.vhd sub.vhd e_rtl.vhd");
}

static std::shared_ptr<Wave> read_vcd(const std::string& text) {
    auto w = std::make_shared<Wave>();
    VcdReader r(w.get());
    r.feed(text);
    r.finish();
    return w;
}

static const char* const kInvert = R"(module inv #(parameter W = 4) (input clk, input rst, input [W-1:0] d, output reg [W-1:0] q, output never, output gone);
  always @(posedge clk) if (rst) q <= 0; else q <= ~d;
endmodule
module tb; parameter X = 2; inv #(.W(X * 3)) dut (); endmodule)";

static const char* const kHead = R"($timescale 10 ps $end
$scope module tb $end
$scope module dut $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 6 # d [5:0] $end
$var reg 6 $ q [5:0] $end
$var wire 1 % never $end
$upscope $end
$upscope $end
$enddefinitions $end
)";

static void steps() {
    const std::string body = "#0\n0!\n1\"\nb0 #\nbx $\nx%\n#5\n1!\nb0 $\n0\"\n#10\n0!\nb1x0011 #\n#15\n1!\nb101100 $\n#16\nb1 #\n#20\n0!\n#25\n";
    const std::shared_ptr<Wave> w = read_vcd(std::string(kHead) + body);
    const HdlIndex ix = hdl_index({{"inv.v", kInvert}});
    const std::vector<ReplayInstance> all = replay_instances(*w, ix);
    check("the instances", all.size() == 1 ? all[0].path + " " + all[0].module : std::to_string(all.size()), "tb.dut inv");
    if (all.size() != 1) return;
    check("a variable's", std::to_string(replay_instance_of(all, *w, 3)), "0");
    const TbPlan p = tb_plan(ix.modules.at("inv"), kInvert, ix);
    Replay r;
    std::string why;
    check("made", replay_make(*w, ix, all[0], p, 0, 25, 1000, &r, &why) ? "yes" : why, "yes");
    check("its parameter, worked out in the module around it", r.params.empty() ? "" : r.params[0].first + "=" + r.params[0].second, "W=6");
    check("each step: how long, the inputs and what of them is not known, the outputs and what of them is", r.vectors,
          "5 40 00 00 00\n5 80 00 00 7e\n5 23 10 00 7e\n1 a3 10 58 7e\n4 81 00 58 7e\n5 01 00 58 7e\n");
    check("what is not compared", joined(r.not_in_dump) + "; " + joined(r.unknown), "gone; never");
    check("edges with inputs", std::to_string(r.with_clock), "2");
    const std::string sv = replay_bench(r, "inv_replay_tb", "");
    has("the timescale", sv, "`timescale 10ps / 10ps");
    has("the first values", sv, "logic [5:0] d = 6'b000000;");
    has("the clocks, and the rest", sv, "clk <= tb_step[7];\n    end\n\n    wire tb_inputs = INPUTS_FIRST ? tb_first : tb_second;\n    always @(posedge tb_inputs or negedge tb_inputs) begin\n        rst <= tb_step[6];\n");
    has("times as the dump's", sv, "%0h\", ($time + 64'd0) * 10, port");
    has("both orders", sv, "inv_replay_tb_run #(.INPUTS_FIRST(1)) inputs_first (");
    has("what is not in the dump", sv, ".gone ()");

    check("a stretch: the inputs from the start, the outputs in it", replay_make(*w, ix, all[0], p, 12, 20, 1000, &r, &why) ? r.vectors : why, "5 40 00 00 00\n5 80 00 00 00\n2 23 10 00 00\n3 23 10 00 7e\n1 a3 10 58 7e\n4 81 00 58 7e\n");
    // Too much before it: from the last reset, which holds from 0 to 5 here; else said.
    check("too long", replay_make(*w, ix, all[0], p, 12, 20, 3, &r, &why) ? r.vectors : why, "6 steps lead there from the start of the dump, more than the 3 a replay takes: choose an earlier or a shorter stretch");
    const std::shared_ptr<Wave> again = read_vcd(std::string(kHead) + body + "0\"\n1!\n#30\n0!\n1\"\n#35\n1!\nb0 $\n#40\n0\"\n0!\n#45\n1!\n#50\n");
    check("from the last reset", replay_make(*again, ix, all[0], p, 41, 50, 5, &r, &why) ? std::to_string(r.begin) + " " + std::to_string(r.steps) : why, "30 5");
    check("nothing known", replay_make(*w, ix, all[0], p, 0, 4, 1000, &r, &why) ? "made" : why, "every output of tb.dut is X or Z all through the stretch: there would be nothing to check");
    const std::shared_ptr<Wave> off = read_vcd(std::string(kHead) + "#0\n0!\n0\"\nb0 #\nb0 $\n0%\n#5\n$dumpoff\nx!\n$end\n#9\n$dumpon\n1!\n$end\n#20\n0!\n#30\n");
    has("the dump off", replay_make(*off, ix, all[0], p, 0, 25, 1000, &r, &why) ? "made" : why, "the dump is off ($dumpoff) from ");
    // The module's source alone, not the testbench's: known by its ports; its parameters the defaults if its ports are as wide.
    for (const char* wide : {"4", "6"}) {
        const std::string alone = std::string("module inv #(parameter W = ") + wide + ") (input clk, input rst, input [W-1:0] d, output reg [W-1:0] q, output never);\nendmodule\nmodule small (input clk, output q);\nendmodule\n";
        const HdlIndex only = hdl_index({{"inv.v", alone}});
        const std::vector<ReplayInstance> by_ports = replay_instances(*w, only);
        check("by its ports", by_ports.size() == 1 ? by_ports[0].path + " " + by_ports[0].module : std::to_string(by_ports.size()), "tb.dut inv");
        if (by_ports.size() != 1) continue;
        const bool made = replay_make(*w, only, by_ports[0], tb_plan(only.modules.at("inv"), alone, only), 0, 25, 1000, &r, &why);
        check("its parameters, not in the dump", made ? "made" : why,
              *wide == '6' ? "made" : "d has 6 bits in the dump and 4 in inv with its default parameters: the testbench that sets them has to be in the project's file list");
    }
    TbPlan io = p;
    io.inouts.emplace_back().name = "sda";
    has("an inout", replay_make(*w, ix, all[0], io, 0, 25, 1000, &r, &why) ? "made" : why, "a dump does not say who drives it");
    // A wait too long for one step is several.
    const std::shared_ptr<Wave> slow = read_vcd(std::string(kHead) + "#0\n0!\n0\"\nb0 #\nb0 $\n0%\n#3000000000\n1!\n#3000000001\n");
    check("a long wait", replay_make(*slow, ix, all[0], p, 0, 3000000001ull, 1000, &r, &why) ? r.vectors : why,
          "1073741824 00 00 00 7f\n1073741824 00 00 00 7f\n852516352 00 00 00 7f\n1 80 00 00 7f\n");
}

static void texts() {
    const TbPlan p = plan_of("k.sv", "module k (input clk, input [3:0] in, input _x, output class_, output y); endmodule", "k");
    const std::vector<TbFile> f = tb_cocotb(p, {"icarus", {"../rtl/k.sv", "/lib/j.vhd"}, {"../inc"}, {"A=1"}});
    has("the sources from the Makefile's folder, each language's own", f[0].text, "VHDL_SOURCES = \\\n    /lib/j.vhd\nVERILOG_SOURCES = \\\n    $(CURDIR)/../rtl/k.sv\nCOMPILE_ARGS += -I$(CURDIR)/../inc -DA=1\n");
    has("what the Tests tab looks for", f[0].text, "COCOTB_TEST_MODULES = test_k\n");
    has("no reset: none waited for", f[1].text, "async def starts(dut):");
    const std::vector<TbFile> u = tb_uvm(p);
    check("UVM's files", u[0].name + " " + u[1].name + " " + u[2].name, "k_if.sv k_uvm_pkg.sv k_uvm_tb.sv");
    std::string left;
    for (const TbFile& x : u)
        if (x.text.find("@M@") != std::string::npos || x.text.find("@DRIVE@") != std::string::npos) left += x.name;
    check("nothing left to fill in", left, "");
    check("Icarus runs no UVM", tb_uvm_tool("icarus") ? "yes" : "no", "no");
}

// write cocotb|uvm DIR MODULE SIM SOURCE... (each file written into DIR)
// write replay DIR MODULE DUMP FROM TO NAME SOURCE... (the dump's units; TO 0: its end)
static int write(int argc, char** argv) {
    const std::string kind = argv[2], dir = argv[3], module = argv[4];
    const bool replay = kind == "replay";
    std::vector<std::pair<std::string, std::string>> files;
    std::vector<TbSource> all;
    std::string source;
    for (int i = replay ? 9 : 6; i < argc; ++i) files.emplace_back(argv[i], slurp(argv[i])), all.push_back({argv[i], slurp(argv[i])});
    const HdlIndex ix = hdl_index(files);
    const HdlModule& m = ix.modules.at(module);
    for (const auto& [path, text] : files)
        if (path == m.at.file) source = text;
    const TbPlan p = tb_plan(m, source, ix);
    auto put = [&](const std::string& name, const std::string& text) { std::ofstream(dir + "/" + name, std::ios::binary) << text; };
    if (!replay) {
        const std::vector<TbFile> out = kind == "uvm" ? tb_uvm(p) : tb_cocotb(p, {argv[5], tb_sources(all, false, module), {}, {}});
        for (const TbFile& f : out) put(f.name, f.text);
        return 0;
    }
    auto w = std::make_shared<Wave>();
    const std::string dump = argv[5];
    u64 size = 0;
    std::string why;
    WaveLoad::ReadAt read;
    if (!WaveLoad::local_file(dump, &read, &size, &why)) return std::fprintf(stderr, "%s\n", why.c_str()), 1;
    WaveLoad load(w, read, size, 0);
    load.wait();
    for (const ReplayInstance& in : replay_instances(*w, ix)) {
        if (in.module != module) continue;
        Replay r;
        const u64 to = std::strtoull(argv[7], nullptr, 10);
        if (!replay_make(*w, ix, in, p, std::strtoull(argv[6], nullptr, 10), to ? to : w->end, 1000000, &r, &why)) return std::fprintf(stderr, "%s\n", why.c_str()), 1;
        r.dump = dump.substr(dump.rfind('/') + 1);
        const std::string name = argv[8], file = name + (r.vhdl ? ".vhd" : ".sv");
        put(file, replay_bench(r, name, dir + "/" + file + ".vec"));
        put(file + ".vec", r.vectors);
        return 0;
    }
    return std::fprintf(stderr, "no instance of %s in %s\n", module.c_str(), dump.c_str()), 1;
}

int main(int argc, char** argv) {
    if (argc > 6 && std::strcmp(argv[1], "write") == 0) return write(argc, argv);
    plans();
    sources();
    steps();
    texts();
    std::printf("%s\n", failed ? "failed" : "passed");
    return failed ? 1 : 0;
}
