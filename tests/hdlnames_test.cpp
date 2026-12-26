// Names in a design looked up in its sources' index (hdlindex.hpp): a
// signal called state_reg and Vivado's state_reg for state; and VHDL's
// declarations gone past to what comes after them.
#include "hdlblocks.hpp"
#include "hdlindex.hpp"

#include <cstdio>
#include <set>
#include <string>

using namespace blit;

static int failed = 0;
static void same(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAILED: %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static std::string place(const HdlIndex& ix, const char* path) {
    HdlPlace at;
    std::string what;
    return hdl_path_place(ix, path, &at, &what) ? std::to_string(at.line) + " " + what : "none";
}
static std::string signal(const HdlIndex& ix, const char* path) {
    std::string s;
    const HdlModule* m = hdl_path_signal(ix, path, &s);
    return m ? m->name + "." + s : "none";
}

int main() {
    // The module a constraint file's ports are of.
    {
        const HdlIndex b = hdl_index({{"/p/a_blink.sv", "module a_blink(input logic clk, output logic led);\nendmodule\n"},
                                      {"/p/board.sv", "module board(input logic clk, output logic [3:0] led, input logic [3:0] sw);\n  a_blink u(.clk(clk), .led(led[0]));\nendmodule\n"},
                                      {"/p/v.vhd", "entity Main is port (Clk : in bit; Btn : in bit); end entity;\narchitecture rtl of Main is begin end architecture;\n"}});
        const auto of = [&](const std::set<std::string>& ports) {
            const HdlModule* m = hdl_module_with_ports(b, ports);
            return m ? m->name + " " + m->at.file : std::string("none");
        };
        same("the module with most of the ports", of({"clk", "led", "sw"}), "board /p/board.sv");
        same("of two with them all, the one not inside the other", of({"clk", "led"}), "board /p/board.sv");
        same("VHDL's, whatever the case", of({"CLK", "btn"}), "main /p/v.vhd");
        same("none's", of({"reset"}) + " " + of({}), "none none");
    }
    // The top that goes on the chip.
    {
        const HdlIndex b = hdl_index({{"/p/top.sv", "module top(input logic clk, output logic [3:0] led);\n  blink u(.clk(clk), .led(led[0]));\nendmodule\n"},
                                      {"/p/blink.sv", "module blink(input logic clk, output logic led);\nendmodule\n"},
                                      {"/p/top_tb.sv", "module top_tb;\n  logic clk;\n  clock u_clk(.clk(clk));\n  top dut(.clk(clk), .led());\nendmodule\nmodule clock(output logic clk);\nendmodule\n"},
                                      {"/p/model.sv", "module model;\nendmodule\n"}});
        same("a simulation's top, its testbench: the design it tries", hdl_design_top(b, "top_tb"), "top");
        same("the design's own said: that one", hdl_design_top(b, "blink"), "blink");
        same("one with nothing in it, and one the sources do not have", hdl_design_top(b, "model") + " " + hdl_design_top(b, "other"), "model other");
        same("none said, none there", hdl_design_top({}, ""), "");
    }
    const HdlIndex v = hdl_index({{"/p/top.sv", "module top;\n"
                                                "  logic [3:0] state_reg;\n"
                                                "  logic count;\n"
                                                "  sub_reg u_reg();\n"
                                                "  sub_reg u_b();\n"
                                                "endmodule\n"
                                                "module sub_reg;\n"
                                                "  logic a, a_reg;\n"
                                                "endmodule\n"}});
    const std::string line = place(v, "top.state_reg").substr(0, place(v, "top.state_reg").find(' '));
    same("a signal called _reg", place(v, "top.state_reg"), line + " signal state_reg in top");
    same("a bit of it", place(v, "TOP.top.state_reg[2]"), line + " signal state_reg in top");
    same("its name for its values", signal(v, "top.state_reg[2]"), "top.state_reg");
    same("Vivado's register of a signal", signal(v, "top.count_reg"), "top.count");
    same("and its place", place(v, "top/count_reg[0]").substr(2), "signal count in top");
    same("an instance called _reg", signal(v, "top.u_reg.a"), "sub_reg.a");
    same("a module called _reg", signal(v, "sub_reg.a_reg"), "sub_reg.a_reg");
    same("of both, the one named", signal(v, "top.u_b.a_reg") + " " + signal(v, "top.u_b.a"), "sub_reg.a_reg sub_reg.a");

    for (const std::string type : {"record x : integer; end record", "record x : integer; end record p", "protected procedure go; end protected p"}) {
        const HdlIndex h = hdl_index({{"/p/a.vhd", "entity e is port (c : in bit); end entity;\n"
                                                   "architecture rtl of e is\n"
                                                   "  function f(n : integer) return integer is\n"
                                                   "    type p is " + type + ";\n"
                                                   "    variable v : integer;\n"
                                                   "  begin\n"
                                                   "    if n > 0 then return 1; end if;\n"
                                                   "    return 0;\n"
                                                   "  end function;\n"
                                                   "  signal after_it : bit;\n"
                                                   "begin\n"
                                                   "  u : entity work.later port map (c => c);\n"
                                                   "end architecture;\n"
                                                   "entity later is port (c : in bit); end entity;\n"}});
        const auto e = h.modules.find("e");
        same("VHDL after a function with a type: " + type,
             e == h.modules.end() ? "no e" : std::to_string(e->second.instances.size()) + (e->second.signals.contains("after_it") ? " signal" : "") + (h.modules.contains("later") ? " later" : ""),
             "1 signal later");
    }
    // VHDL's processes and blocks gone past, whatever their ends and heads say.
    for (const std::string part : {"process begin wait; end postponed process;", "postponed process (c) begin end postponed process p;", "b : block is begin end block;", "b : block (c = '1') is signal s : bit; begin end block b;",
                                   "b : block is begin process begin wait; end process; end block;"}) {
        const HdlIndex h = hdl_index({{"/p/a.vhd", "entity e is port (c : in bit); end entity;\narchitecture rtl of e is\nbegin\n" + part + "\n  u : entity work.later port map (c => c);\nend architecture;\n"
                                                   "entity later is port (c : in bit); end entity;\n"}});
        const auto e = h.modules.find("e");
        same("the instance after " + part, e == h.modules.end() ? "no e" : std::to_string(e->second.instances.size()) + (h.modules.contains("later") ? " later" : ""), "1 later");
    }
    // What only names an interface, or a class of that kind, is none.
    {
        const HdlIndex h = hdl_index({{"/p/drv.sv", "class drv;\n  virtual interface axi_if vif;\n  virtual axi_if w;\nendclass\ninterface class shape;\nendclass\nextern module far(input logic a);\nmodule real_one;\nendmodule\n"},
                                      {"/p/if.sv", "interface axi_if;\n  logic valid;\nendinterface\n"}});
        std::string all;
        for (const auto& [name, m] : h.modules) all += name + (m.is_interface ? "(interface) " : " ");
        same("the design units alone", all, "axi_if(interface) real_one ");
        same("the interface where it is written", h.modules.contains("axi_if") ? h.modules.find("axi_if")->second.at.file : "none", "/p/if.sv");
    }
    // A routine's arguments are no ports; an array of instances is no signal.
    {
        const HdlIndex h = hdl_index({{"/p/t.sv", "module t(input logic c);\n  function automatic logic f(input logic x);\n    return x;\n  endfunction\n  task go(output logic y);\n  endtask\n  rx u[3:0](.c(c));\nendmodule\nmodule rx(input logic c);\nendmodule\n"}});
        const HdlModule& m = h.modules.find("t")->second;
        same("ports, instances", std::to_string(m.ports.size()) + " " + (m.instances.empty() ? "none" : m.instances[0].name + ":" + m.instances[0].module) + (m.signals.contains("u") ? " signal" : ""), "1 u:rx");
    }
    // A case is full by its own module's widths.
    {
        const auto module = [](const char* name, const char* width) {
            return std::string("module ") + name + "(input logic " + width + " sel, output logic y);\n  always_comb\n    case (sel)\n      2'd0: y = 0;\n      2'd1: y = 1;\n      2'd2: y = 0;\n      2'd3: y = 1;\n    endcase\nendmodule\n";
        };
        auto latches = [](const std::string& text) {
            std::string out;
            for (const HdlCheck& c : hdl_checks(text)) out += (out.empty() ? "" : " ") + std::to_string(c.line);
            return out;
        };
        const std::string two = module("a", "[1:0]"), three = module("b", "[2:0]");
        const std::string only = latches(three);
        same("a full case", latches(two), "");
        same("one that leaves values out", only.empty() ? "none" : "said", "said");
        same("the wider one after", latches(two + three), std::to_string(std::stoi(only) + 9));
        same("the wider one before", latches(three + two), only);
    }
    // Two instances joined by an interface: an edge, also where its port comes after an input.
    for (const std::string before : {"", "input logic clk, "}) {
        const std::string clk = before.empty() ? "" : ".clk(clk), ";
        const HdlIndex h = hdl_index({{"/p/s.sv", "interface axi_if;\n  logic valid;\nendinterface\n"
                                                  "module src(" + before + "axi_if.master axi);\nendmodule\nmodule dst(" + before + "axi_if.slave axi);\nendmodule\n"
                                                  "module top(input logic clk);\n  axi_if bus();\n  src u_src(" + clk + ".axi(bus));\n  dst u_dst(" + clk + ".axi(bus.slave));\nendmodule\n"}});
        const HdlBlocks b = hdl_blocks(h, "top");
        std::string edges;
        for (const HdlEdge& e : b.edges) {
            edges += b.boxes[e.from].name + ">" + b.boxes[e.to].name + " " + e.protocol + " " + (e.width_known ? std::to_string(e.width) : "?") + " [";
            for (const std::string& n : e.nets) edges += n;
            edges += "]";
        }
        same("a block diagram's edge by an interface, " + before, edges, "u_src>u_dst interface axi_if ? [bus]");
    }
    // A clock's enable and a reset's request are connections like any other.
    {
        const HdlIndex h = hdl_index({{"/p/c.sv", "module ctl(input logic clk, output logic clk_en, output logic rst_req);\nendmodule\nmodule use_it(input logic clk_en, input logic clk_i, input logic rst_n, input logic rst_req);\nendmodule\n"
                                                  "module top(input logic clk, input logic rst_n);\n  logic en, rq;\n  ctl u_ctl(.clk(clk), .clk_en(en), .rst_req(rq));\n"
                                                  "  use_it u_use(.clk_en(en), .clk_i(clk), .rst_n(rst_n), .rst_req(rq));\nendmodule\n"}});
        const HdlBlocks b = hdl_blocks(h, "top");
        std::string got;
        for (const HdlBox& x : b.boxes) got += x.name + " " + x.clock + " " + x.reset + "|";
        for (const HdlEdge& e : b.edges)
            for (const std::string& n : e.nets) got += " " + n;
        same("what is a clock", got, "top clk rst_n|u_ctl clk |u_use clk rst_n| en rq");
    }
    if (!failed) std::puts("hdlnames: ok");
    return failed ? 1 : 0;
}
