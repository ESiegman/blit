// Timing and pin constraints linked to a design's clocks and ports
// (constraints.hpp), in SDC, XDC and Lattice's LPF and PDC: what covers each
// clock, those nothing covers, and names the design has not got.
#include <cstdio>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "constraints.hpp"
#include "hdlindex.hpp"
#include "pins.hpp"
#include "rtlmodel.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& all, const std::string& part) {
    if (all.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    wanted %s\n    in     %s\n", what.c_str(), part.c_str(), all.c_str());
    ++failed;
}

using Files = std::vector<std::pair<std::string, std::string>>;

struct Read {
    HdlIndex ix;
    Constraints c;
    ConLinks l;
};
static Read read(const Files& hdl, const Files& constraints) {
    Read r;
    r.ix = hdl_index(hdl);
    std::vector<CdcSourceFile> all;
    for (const auto& [path, text] : hdl) all.push_back({path, std::make_shared<const RtlFile>(vhdl_source_name(path) ? rtl_read_vhdl(text, &r.ix) : rtl_read_verilog(text))});
    for (const auto& [path, text] : constraints) constraints_read(path, text, &r.c);
    const std::string top = constraint_top(r.ix, r.c, "");
    r.l = constraint_links(r.ix, top, cdc_clocks(r.ix, all, top), r.c);
    return r;
}
static std::string clocks(const Read& r) {
    std::string s;
    for (const ConClock& k : r.l.clocks) {
        char period[32] = "";
        if (k.period > 0) std::snprintf(period, sizeof period, " %.4g", k.period);
        s += (s.empty() ? "" : " | ") + k.name + (k.state == ConClock::kNone ? " NONE" : k.state == ConClock::kFollows ? " follows" : k.state == ConClock::kOutside ? " outside" : "") + period + ": " + k.why;
    }
    return s;
}
static std::string ports(const Read& r) {
    std::string s;
    for (const ConPort& p : r.l.ports) s += (s.empty() ? "" : " ") + p.name + ":" + std::to_string(p.pinned) + "/" + std::to_string(p.timed) + "/" + std::to_string(p.bits) + (p.clock ? "c" : "");
    return s;
}
static std::string problems(const Read& r) {
    std::string s;
    for (const ConProblem& p : r.l.problems) s += (s.empty() ? "" : " | ") + p.file.substr(p.file.rfind('/') + 1) + ":" + std::to_string(p.line) + " " + p.message;
    return s;
}

// A top of two clocks, one divided, one from a PLL.
static const Files kSv = {{"/p/top.sv",
                           "module top (input clk, input clk_usb, input rst_n, input [3:0] sw, output logic [3:0] led, output logic tx);\n"  // 1
                           "  logic slow, fast;\n"
                           "  pll u_pll (.clkin(clk), .clkout(fast));\n"
                           "  always_ff @(posedge clk) slow <= ~slow;\n"
                           "  always_ff @(posedge slow) led <= sw;\n"
                           "  always_ff @(posedge fast) tx <= sw[0];\n"
                           "  logic [7:0] u;\n"
                           "  always_ff @(posedge clk_usb) u <= u + 1;\n"
                           "endmodule\n"},
                          {"/p/pll.v", "(* blackbox *) module pll (input clkin, output clkout); endmodule\n"}};
static const Files kVhdl = {{"/p/top.vhd",
                             "library ieee; use ieee.std_logic_1164.all;\n"
                             "entity top is port (clk, clk_usb : in std_logic; d : in std_logic; q, u : out std_logic); end entity;\n"
                             "architecture rtl of top is begin\n"
                             "  process (clk) begin if rising_edge(clk) then q <= d; end if; end process;\n"
                             "  process (clk_usb) begin if rising_edge(clk_usb) then u <= d; end if; end process;\n"
                             "end architecture;\n"}};

static const std::string kLost = "slow NONE: divided from clk by a register, and wants a constraint of its own";

static void each_format() {
    const std::string usb = kLost + " | clk_usb NONE: an input no constraint says the speed of";
    check("SDC", clocks(read(kSv, {{"/p/t.sdc", "create_clock -name sys -period 10 [get_ports clk]\n"}})), usb + " | clk 10: by t.sdc:1 | fast follows: from clk through u_pll (pll)");
    check("XDC", clocks(read(kSv, {{"/p/t.xdc", "create_clock -period 8.000 -name sys -waveform {0 4} [get_ports { clk }];\nset_property -dict { PACKAGE_PIN E3 IOSTANDARD LVCMOS33 } [get_ports clk]\n"}})), usb + " | clk 8: by t.xdc:1 | fast follows: from clk through u_pll (pll)");
    check("LPF", clocks(read(kSv, {{"/p/t.lpf", "# a comment\nLOCATE COMP \"clk\" SITE \"P3\";\nFREQUENCY PORT \"clk\" 25 MHZ;\n"}})), usb + " | clk 40: by t.lpf:3 | fast follows: from clk through u_pll (pll)");
    check("PDC", clocks(read(kSv, {{"/p/t.pdc", "create_clock -name {sys} -period 83.333 [get_ports clk]\nldc_set_location -site {35} [get_ports clk]\n"}})), usb + " | clk 83.33: by t.pdc:1 | fast follows: from clk through u_pll (pll)");
    check("PCF", clocks(read(kSv, {{"/p/t.pcf", "set_io clk 35\nset_frequency clk 12\n"}})), usb + " | clk 83.33: by t.pcf:2 | fast follows: from clk through u_pll (pll)");
    check("VHDL", clocks(read(kVhdl, {{"/p/t.xdc", "create_clock -period 10 [get_ports clk]\n"}})), "clk_usb NONE: an input no constraint says the speed of | clk 10: by t.xdc:1");
    check("none at all", clocks(read(kVhdl, {})), "clk NONE: an input no constraint says the speed of | clk_usb NONE: an input no constraint says the speed of");
}

static void covered() {
    const std::string all = "create_clock -name sys -period 10 [get_ports clk]\ncreate_clock -name usb -period 20.833 [get_ports clk_usb]\n";
    check("a divided clock's own", clocks(read(kSv, {{"/p/t.sdc", all + "create_generated_clock -name slow_ck -source [get_ports clk] -divide_by 2 [get_pins slow_reg/Q]\n"}})),
          "clk 10: by t.sdc:1 | slow 20: by t.sdc:3 | fast follows: from clk through u_pll (pll) | clk_usb 20.83: by t.sdc:2");
    check("by its net, in an LPF", clocks(read(kSv, {{"/p/t.lpf", "FREQUENCY PORT \"clk\" 100 MHz;\nFREQUENCY PORT \"clk_usb\" 48 MHz;\nPERIOD NET \"slow\" 20 ns;\n"}})),
          "clk 10: by t.lpf:1 | slow 20: by t.lpf:3 | fast follows: from clk through u_pll (pll) | clk_usb 20.83: by t.lpf:2");
    check("a clock outside the chip", clocks(read(kVhdl, {{"/p/t.sdc", all + "create_clock -name virt -period 5\nset_input_delay -clock virt 1 [get_ports d]\n"}})),
          "clk 10: by t.sdc:1 | clk_usb 20.83: by t.sdc:2 | virt outside 5: outside the chip: the delays are from it");
    check("a PLL's input not said", clocks(read(kSv, {{"/p/t.sdc", "create_clock -name usb -period 20 [get_ports clk_usb]\n"}})),
          "clk NONE: an input no constraint says the speed of | " + kLost + " | fast NONE: made through u_pll (pll) from clk, which no constraint says the speed of | clk_usb 20: by t.sdc:1");
    check("ports", ports(read(kSv, {{"/p/t.xdc", all + "set_property PACKAGE_PIN E3 [get_ports clk]\nset_property PACKAGE_PIN A1 [get_ports {led[0]}]\nset_property PACKAGE_PIN A2 [get_ports {led[1]}]\nset_output_delay -clock sys 2 [get_ports {led[*]}]\nset_input_delay -clock sys 1 [get_ports {sw[0]}]\nset_false_path -from [get_ports rst_n]\n"}})),
          "clk:1/1/1c clk_usb:0/1/1c rst_n:0/1/1 sw:0/1/4 led:2/4/4 tx:0/0/1");
    // (VHDL's names are the same in any case, and the design's here are in lower case: RsRx is rsrx)
    const Read uart = read({{"/p/top.vhd", "entity Echo is port (Clk, RsRx : in bit; LED : out bit_vector(1 downto 0)); end entity;\narchitecture r of Echo is begin process (Clk) begin if rising_edge(Clk) then LED(0) <= RsRx; end if; end process; end;\n"}},
                           {{"/p/t.xdc", "create_clock -period 10 [get_ports Clk]\nset_property PACKAGE_PIN B18 [get_ports RsRx]\nset_property PACKAGE_PIN U16 [get_ports {LED[0]}]\nset_output_delay 1 -clock Clk [get_ports LED]\n"}});
    check("a VHDL top's, named as written", uart.l.top + " " + ports(uart), "echo clk:0/1/1c rsrx:1/0/1 led:1/2/2");
    check("all inputs but one", ports(read(kSv, {{"/p/t.sdc", all + "set_input_delay 1 -clock sys [remove_from_collection [all_inputs] [get_ports rst_n]]\n"}})), "clk:0/1/1c clk_usb:0/1/1c rst_n:0/0/1 sw:0/4/4 led:0/0/4 tx:0/0/1");
}

static void lost() {
    check("names the design has not got", problems(read(kVhdl, {{"/p/t.sdc", "create_clock -name sys -period 10 [get_ports clk]\ncreate_clock -name usb -period 20 [get_ports clk_usb]\ncreate_clock -name old -period 5 [get_ports clk_old]\nset_clock_groups -asynchronous -group sys -group gone\nset_output_delay 1 -clock sys [get_ports led]\n"}})),
          "t.sdc:3 create_clock: the design has no port clk_old (its top is top) | t.sdc:4 set_clock_groups: the design has no clock gone | t.sdc:5 set_output_delay: the design has no port led (its top is top)");
    check("an uncovered clock, at its place", problems(read(kVhdl, {{"/p/t.sdc", "create_clock -name sys -period 10 [get_ports clk]\n"}})), "top.vhd:2 No constraint says how fast clock clk_usb is (1 register): an input no constraint says the speed of");
    has("a constraint it cannot follow is said", problems(read(kVhdl, {{"/p/t.sdc", "create_clock -name sys -period 10 [get_ports clk]\ncreate_clock -period 5 [get_ports $nope]\n"}})), "A clock constraint blit cannot follow may be its");
    check("a testbench is no top", read({kVhdl[0], {"/p/tb.sv", "module tb; logic clk; top dut(.clk(clk)); endmodule\n"}}, {{"/p/t.sdc", "create_clock -period 10 [get_ports clk]\n"}}).l.top, "top");
}

// The line that gives a clock its speed: in which of the files, and as that kind has it.
static void constrained() {
    const auto line = [](const Files& hdl, const Files& constraints, const std::string& clock, double period) {
        const Read r = read(hdl, constraints);
        std::vector<std::string> files;
        for (const auto& [path, text] : constraints) files.push_back(path);
        for (size_t i = 0; i < r.l.clocks.size(); ++i) {
            if (r.l.clocks[i].name != clock) continue;
            const std::string file = constraint_clock_file(r.l, r.c, i, files);
            if (file.empty()) return std::string("no file");
            std::string why;
            const std::string said = constraint_clock_line(r.l, r.c, i, file, period, &why);
            if (said.empty()) return why;
            // (Read back, the clock has that speed.)
            Files with = constraints;
            for (auto& [path, text] : with)
                if (path == file) text += said + "\n";
            const Read after = read(hdl, with);
            for (const ConClock& k : after.l.clocks)
                if (k.name == clock && (k.state != ConClock::kSet || k.period < period * 0.999 || k.period > period * 1.001)) return "not read back: " + said;
            return file.substr(3) + ": " + said;
        }
        return std::string("no such clock");
    };
    for (const char* e : {"xdc", "sdc", "pdc", "fdc", "ldc"}) check(e, line(kSv, {{std::string("/p/t.") + e, ""}}, "clk", 10), std::string("t.") + e + ": create_clock -name clk -period 10.000 [get_ports clk]");
    check("LPF", line(kSv, {{"/p/t.lpf", ""}}, "clk_usb", 1000.0 / 48), "t.lpf: FREQUENCY PORT \"clk_usb\" 48 MHZ;");
    check("LPF, a net", line(kSv, {{"/p/t.lpf", ""}}, "slow", 20), "t.lpf: FREQUENCY NET \"slow\" 50 MHZ;");
    check("PCF", line(kSv, {{"/p/t.pcf", ""}}, "clk", 1000.0 / 12), "t.pcf: set_frequency clk 12");
    check("one a register divides, in an XDC", line(kSv, {{"/p/t.xdc", ""}}, "slow", 20), "slow is divided from clk by a register: it wants a create_generated_clock that says by how much, not a create_clock");
    check("pins alone", line(kSv, {{"/p/t.cst", ""}, {"/p/t.qsf", ""}}, "clk", 20), "no file");
    check("Quartus's: its .sdc", line(kSv, {{"/p/t.qsf", "set_location_assignment PIN_R8 -to clk\n"}, {"/p/t.sdc", ""}}, "clk", 20), "t.sdc: create_clock -name clk -period 20.000 [get_ports clk]");
    const std::string usb_pin = "set_property PACKAGE_PIN W5 [get_ports clk_usb]\n", sys = "create_clock -name clk_usb -period 10 [get_ports clk]\n";
    check("where its pin is, a name that is taken", line(kSv, {{"/p/a.xdc", sys}, {"/p/b.xdc", usb_pin}}, "clk_usb", 5), "b.xdc: create_clock -name clk_usb_clk -period 5.000 [get_ports clk_usb]");
    check("no pin: where the other clocks are", line(kSv, {{"/p/a.xdc", ""}, {"/p/b.xdc", sys}}, "clk_usb", 5), "b.xdc: create_clock -name clk_usb_clk -period 5.000 [get_ports clk_usb]");
    check("VHDL: as the file that places it writes it", line({{"/p/top.vhd", kVhdl[0].second}}, {{"/p/t.xdc", "set_property PACKAGE_PIN W5 [get_ports CLK]\n"}}, "clk", 10), "t.xdc: create_clock -name CLK -period 10.000 [get_ports CLK]");
    std::string typed;
    for (const char* s : {"10", " 20.833 ns", "0.5us", "500 ps", "48 MHz", "1ghz", "32.768 kHz", "", "fast", "0", "-3", "10 parsecs", "inf", "nan"}) {
        const std::optional<double> v = clock_period_typed(s);
        char b[32] = "no";
        if (v) std::snprintf(b, sizeof b, "%.5g", *v);
        typed += std::string(b) + " ";
    }
    check("a period as it is typed", typed, "10 20.833 500 0.5 20.833 1 30518 no no no no no no no ");
}

static void page() {
    const std::string sdc = "create_clock -name sys -period 10 [get_ports clk]\nset_input_delay 1 -clock sys [get_ports d]\n";
    const Read r = read(kVhdl, {{"/p/t.sdc", sdc}});
    const DiagramPage p = constraint_page(r.l, r.c, "/p", "/p/t.sdc", 1, "");
    check("the page", p.title + ": " + p.heading + ", " + p.diagrams[0].name + ", " + p.diagrams[1].name, "Constraints: What the constraints of top cover, Clocks, Ports");
    check("the line's constraint is chosen", p.chosen < 0 ? "none" : p.nodes[static_cast<size_t>(p.chosen)].file + ":" + std::to_string(p.nodes[static_cast<size_t>(p.chosen)].line), "/p/t.sdc:1");
    has("an uncovered clock is listed", p.details, "| clock clk\\_usb | [top.vhd:2](/p/top.vhd#L2) |");
    const DiagramPage q = constraint_page(r.l, r.c, "/p", "", 0, "clk_usb");
    has("the name at the cursor is chosen", q.chosen < 0 ? "none" : q.nodes[static_cast<size_t>(q.chosen)].about, "clk_usb: ");
}

// The clocks a script makes, in the options' any order (pins_clocks).
static void made() {
    std::string got;
    for (const PinClock& k : pins_clocks("# create_clock -period 1 -name off [get_ports x]\n"
                                         "create_clock -add -name sys_clk_pin -period 10.00 -waveform {0 5} [get_ports clk]\n"
                                         "create_clock -period 8 [get_ports { eth_clk }]; create_clock -name virt -period 5\n"
                                         "create_clock -name v -period $p [get_ports a]\n")) {
        char b[32];
        std::snprintf(b, sizeof b, " %g, ", k.period);
        got += k.name + b;
    }
    check("the clocks made", got, "sys_clk_pin 10, eth_clk 8, virt 5, v 0, ");
}

static void broken() {
    const Files texts = {{"/p/t.xdc", "set p 10\nforeach c {clk clk_usb} { create_clock -period $p [get_ports $c] }\nset_clock_groups -asynchronous -group [get_clocks {a b}] -group {c}\nset_property -dict {PACKAGE_PIN A1} [get_ports {led[0]}]\nset_false_path -from [get_clocks -of_objects [get_pins u/x]] -to [all_outputs]"},
                         {"/p/t.lpf", "FREQUENCY NET \"clk\" 25.0 MHZ PAR_ADJ 5;\nLOCATE COMP \"led[0]\" SITE \"A1\";\nIOBUF PORT \"clk\" IO_TYPE=LVCMOS33;\nBLOCK PATH FROM CLKNET \"a\" TO CLKNET \"b\";\nINPUT_SETUP PORT \"d\" 1 ns CLKNET \"clk\"; # c"}};
    std::mt19937 rnd(3);
    for (const auto& [path, whole] : texts)
        for (size_t n = 0; n <= whole.size(); ++n) {
            std::string t = whole.substr(0, n);
            for (int round = 0; round < 2; ++round) {
                const Read r = read(kSv, {{path, t}});
                (void)constraint_page(r.l, r.c, "/p", path, 2, "clk");
                if (t.size() > 1) std::swap(t[rnd() % t.size()], t[rnd() % t.size()]);
            }
        }
}

// A port's pin changed on its line: the keyword's value, whatever the port is called.
void pin_changed() {
    auto line = [](const char* file, const std::string& text, const char* port) { return pins_assign(file, text, port, "B7").text; };
    check("LPF: a port named after the keyword", line("t.lpf", "LOCATE COMP \"site_led\" SITE \"A1\";", "site_led"), "LOCATE COMP \"site_led\" SITE \"B7\";");
    check("LPF: named as the keyword", line("t.lpf", "LOCATE COMP \"SITE\" SITE \"A1\";", "SITE"), "LOCATE COMP \"SITE\" SITE \"B7\";");
    check("XDC", line("t.xdc", "set_property PACKAGE_PIN A1 [get_ports loc_led]", "loc_led"), "set_property PACKAGE_PIN B7 [get_ports loc_led]");
    check("XDC, in a dict", line("t.xdc", "set_property -dict { PACKAGE_PIN A1 IOSTANDARD LVCMOS33 } [get_ports clk]", "clk"), "set_property -dict { PACKAGE_PIN B7 IOSTANDARD LVCMOS33 } [get_ports clk]");
    check("PDC", line("t.pdc", "ldc_set_location -site {A1} [get_ports my-site]", "my-site"), "ldc_set_location -site {B7} [get_ports my-site]");
    check("QSF", line("t.qsf", "set_location_assignment PIN_A1 -to \"PIN_led\"", "PIN_led"), "set_location_assignment PIN_B7 -to \"PIN_led\"");
}

// The project's own constraint files, among those of Vivado's IP.
void project_files() {
    std::string all;
    for (const std::string& f : pins_project_files({"/w/constraints/basys3.xdc", "/w/ip/ila_0/ila_0_ooc.xdc", "/w/ip/ila_0/ila_v6_2/constraints/ila.xdc", "/w/ip/board.xdc", "/w/out/x_ooc.xdc", "/w/core/pins.xdc"},
                                                   {"/w/ip/ila_0/ila_0.xci", "/w/core/fifo.xci"}))
        all += f + " ";
    check("not an IP's", all, "/w/constraints/basys3.xdc /w/ip/board.xdc /w/core/pins.xdc ");
}

// A port as the bits constraints name.
void port_bits() {
    auto all = [](const std::string& path, const std::string& text, const std::vector<PinSetting>& settings) {
        const HdlIndex ix = hdl_index({{path, text}});
        const HdlModule& m = ix.modules.at("top");
        std::string s;
        for (const HdlPort& p : m.ports) {
            bool known = false;
            for (const PinPort& b : pins_of_port(m, p, settings, &known)) s += b.name + " ";
            s += known ? "| " : "? | ";
        }
        return s;
    };
    const std::vector<PinSetting> set{{"p[1]", "pin", "A1", "", 1}, {"p[1]", "iostd", "LVCMOS33", "", 1}, {"p[0]", "pin", "A2", "", 2}, {"m[1][0]", "pin", "A3", "", 3}, {"one", "pin", "A4", "", 4}, {"p[*]", "slew", "FAST", "", 5}};
    check("Verilog's", all("/p/top.sv", "module top #(parameter int W = 2, localparam int D = W * 2)(input logic clk, input logic [0:1] up, output logic [D-1:0] q, output logic [0:0] one,\n"
                                        "    input logic [k::N-1:0] p, input logic [1:0][3:0] m, input state_t s);\nendmodule\n", set),
          "clk | up[0] up[1] | q[3] q[2] q[1] q[0] | one | p[1] p[0] ? | m[1][0] ? | s ? | ");
    check("none named", all("/p/top.sv", "module top(input logic [k::N-1:0] p, output logic [0:0] one);\nendmodule\n", {}), "p ? | one[0] | ");
    check("VHDL's", all("/p/top.vhd", "entity top is generic (W : integer := 3); port (Clk : in std_logic; Led : out std_logic_vector(W-1 DOWNTO 0); Up : in bit_vector(0 to 1)); end entity;\n", {}),
          "clk | led[2] led[1] led[0] | up[0] up[1] | ");
    const Read r = read({{"/p/top.sv", "module top #(parameter int W = 2)(output logic [W-1:0] led);\nendmodule\n"}}, {{"/p/t.xdc", "set_property PACKAGE_PIN A1 [get_ports {led[0]}]\nset_false_path -to [get_ports {led[5]}]\n"}});
    check("the constraints graph's: one of its two bits", ports(r), "led:1/0/2");
    has("and a bit it has not", r.l.problems.empty() ? "" : r.l.problems[0].message, "no port led[5]");
}

int main() {
    port_bits();
    pin_changed();
    project_files();
    each_format();
    covered();
    lost();
    constrained();
    page();
    made();
    broken();
    if (failed == 0) std::puts("constraints_test: ok");
    return failed ? 1 : 0;
}
