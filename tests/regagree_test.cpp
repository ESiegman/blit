// Whether the register maps, the RTL and the firmware agree (regagree.hpp),
// and what it is worked out with (bitlogic.hpp, rtleval.hpp): one PWM
// channel in Verilog and VHDL, with a C header, C code and Rust, all of
// which agree; then an error planted in each at a time, which is to be
// found; what generators write, which is to raise nothing; and logic that
// cannot be followed, which is to be said to be unchecked.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bitlogic.hpp"
#include "regagree.hpp"
#include "rtleval.hpp"
#include "svreg.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static std::string at(const HdlPlace& p) { return p.file.substr(p.file.rfind('/') + 1) + ":" + std::to_string(p.line); }

// "7 agree; pwm.period reset pwm.v:96 pwm.rdl:18 +1; ? pwm.id" (+1: as true of one more register)
static std::string brief(const RegSide& s) {
    std::string out = std::to_string(s.agree.size()) + " agree";
    for (const RegDiffer& d : s.differ) out += "; " + d.reg + " " + reg_differ_word(d.what) + " " + at(d.at) + " " + at(d.map) + (d.also.empty() ? "" : " +" + std::to_string(d.also.size()));
    for (const RegUnread& u : s.unread) out += "; ? " + u.reg;
    return out;
}
static std::string told(const RegSide& s) {
    std::string out;
    for (const RegDiffer& d : s.differ) out += (out.empty() ? "" : "; ") + d.message;
    for (const RegUnread& u : s.unread) out += (out.empty() ? "? " : "; ? ") + u.reg + ": " + u.why;
    return out;
}

struct Plant {
    const char* was;
    const char* now;
    const char* found;  // brief()'s
};

static std::string planted(std::string text, const Plant& p) {
    const size_t i = text.find(p.was);
    if (i == std::string::npos) return check("the text a plant is for", "not there", p.was), text;
    return text.replace(i, std::string_view(p.was).size(), p.now);
}

// The value of a module's `o` with its inputs held at these, as rtleval.hpp
// works it out ("x": not known).
static std::string worked(const std::string& name, const std::string& text, std::map<std::string, u64> held, bool after = false) {
    const HdlIndex ix = hdl_index({{name, text}});
    const RtlFile f = vhdl_source_name(name) ? rtl_read_vhdl(text, &ix) : rtl_read_verilog(text);
    if (f.modules.empty()) return "no module";
    RtlLogic l(ix, {&f}, f, f.modules.back());
    l.hold(std::move(held));
    u64 v = 0;
    const RtlLogic::Bits& bits = after ? l.next("o") : l.value("o");
    for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i] > BitLogic::kOne) return "x";
        v |= u64{bits[i]} << i;
    }
    return std::to_string(v) + "/" + std::to_string(bits.size());
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/regagree";
    {
        BitLogic l;
        const BitLogic::Bit a = l.var(0), b = l.var(1), c = l.var(2);
        check("the same function, however written", l.no(l.both(a, b)) == l.either(l.no(a), l.no(b)) ? "same" : "not", "same");
        check("what it depends on", std::to_string(l.of(l.choose(a, b, l.both(b, c))).size()), "3");
        check("not on what cancels", std::to_string(l.of(l.differ(l.differ(a, b), b)).size()), "1");
        check("held", l.held(l.choose(a, b, c), 0, true) == b ? "b" : "not", "b");
        check("a variable", std::to_string(l.is_var(l.no(l.no(c)))), "2");
        check("a constant", l.either(a, l.no(a)) == BitLogic::kOne ? "1" : "not", "1");
        BitLogic small(8);
        BitLogic::Bit x = BitLogic::kZero;
        for (u32 i = 0; i < 20; ++i) x = small.differ(x, small.var(i));
        check("no room", small.full() ? "full" : "not", "full");
    }

    {
        const auto verilog = [](const std::string& body, std::map<std::string, u64> held, bool after = false) {
            return worked("m.sv", "module m #(parameter W = 8, parameter N = 0) (input clk, input [7:0] a, input [7:0] b, output logic [7:0] o);\n" + body + "\nendmodule\n", std::move(held), after);
        };
        check("a sum", verilog("assign o = a + b;", {{"a", 200}, {"b", 100}}), "44/8");
        check("precedence", verilog("assign o = a & 8'h0f | b << 4;", {{"a", 0x35}, {"b", 7}}), "117/8");
        check("a part, an index", verilog("assign o = {a[3:0], a[7 -: 3], b[a[1:0]]};", {{"a", 0xa6}, {"b", 4}}), "107/8");
        check("a loop", verilog("always_comb begin o = 0; for (int i = 0; i < 8; i++) if (a[i]) o[7 - i] = 1'b1; end", {{"a", 0x13}}), "200/8");
        check("a function", verilog("function automatic [7:0] twice(input [7:0] x); twice = x << 1; endfunction\nassign o = twice(a) + twice(b);", {{"a", 3}, {"b", 4}}), "14/8");
        check("one that returns", verilog("function automatic logic [7:0] f(input logic [7:0] x); if (x[0]) return 8'd1; return x; endfunction\nassign o = f(a);", {{"a", 6}}), "6/8");
        check("a case with others", verilog("always_comb case (a) 8'd1, 8'd2: o = 5; default: o = b; endcase", {{"a", 2}}), "5/8");
        check("a case with its x's", verilog("always_comb casez (a) 8'b1??????? : o = 5; default: o = 6; endcase", {{"a", 0x91}}), "5/8");
        check("a parameter's width", verilog("wire [W-1:0] t = ~a;\nassign o = t;", {{"a", 1}}), "254/8");
        check("a struct", verilog("typedef struct packed { logic [3:0] hi; logic [3:0] lo; } t;\nt s;\nassign s = a;\nassign o = {s.lo, s.hi};", {{"a", 0x12}}), "33/8");
        check("a register after the edge", verilog("always_ff @(posedge clk) if (b[0]) o <= a; else o <= o & 8'h00;", {{"a", 9}, {"b", 1}}, true), "9/8");
        check("a compound assignment", verilog("always_comb begin o = a; o |= b; o ^= 8'h01; end", {{"a", 8}, {"b", 3}}), "10/8");
        check("what is not followed", verilog("black u(.i(a), .o(o));", {{"a", 1}}), "x");

        const auto vhdl = [](const std::string& in, const std::string& body, std::map<std::string, u64> held, bool after = false) {
            return worked("m.vhd",
                          "library ieee;\nuse ieee.std_logic_1164.all;\nuse ieee.numeric_std.all;\nentity m is\n  generic (n : natural := 0);\n  port (clk : in std_logic; a, b : in std_logic_vector(7 downto 0); o : out std_logic_vector(7 downto 0));\n"
                          "end entity;\narchitecture rtl of m is\n" + in + "begin\n" + body + "\nend architecture;\n",
                          std::move(held), after);
        };
        check("VHDL's sum", vhdl("", "o <= std_logic_vector(unsigned(a) + unsigned(b));", {{"a", 200}, {"b", 100}}), "44/8");
        check("characters after else and when", vhdl("", "o <= (others => '1') when a(0) = '1' else (7 => '1', others => '0');", {{"a", 0}}), "128/8");
        check("with ... select", vhdl("", "with a select o <= b when x\"01\" | x\"02\", x\"ff\" when others;", {{"a", 2}, {"b", 4}}), "4/8");
        check("a loop over a range", vhdl("", "process (all) begin o <= x\"00\"; for i in a'range loop if a(i) = '1' then o(7 - i) <= '1'; end if; end loop; end process;", {{"a", 0x13}}), "200/8");
        check("a function of any width", vhdl("function any(x : std_logic_vector) return std_logic is variable r : std_logic := '0'; begin for i in x'range loop r := r or x(i); end loop; return r; end function;\n",
                                               "o <= (0 => any(a), 1 => any(b), others => '0');", {{"a", 0}, {"b", 64}}), "2/8");
        check("a null range takes nothing", vhdl("signal none : std_logic_vector(n - 1 downto 0);\n", "o <= none & a;", {{"a", 5}}), "5/8");
        check("rising_edge", vhdl("", "process (clk) begin if rising_edge(clk) then if b(0) = '1' then o <= a; end if; end if; end process;", {{"a", 9}, {"b", 1}}, true), "9/8");

        std::map<std::string, std::string, std::less<>> defines;
        verilog_defines("`define A 4'h1 // one\n`define B (`A + 1)\n`define F(x) x\n", &defines);
        check("the defines", std::to_string(defines.size()), "2");
        check("written out, line for line", verilog_expanded("x = `A;\ny = `B;\nz = `F(1);\n", defines), "x = 4'h1;\ny = (4'h1 + 1);\nz = `F(1);\n");
        const HdlIndex ix = hdl_index({{"a.vhd", "package p is\n  constant c : natural := 1;\nend package;\npackage body p is\n  constant d : natural := 2;\nend package body;\nentity after_it is\n  port (clk : in bit);\nend entity;\n"}});
        check("an entity after a package's body", ix.modules.contains("after_it") ? "there" : "not", "there");
    }

    const std::string rdl = slurp(dir + "/pwm.rdl");
    RegConfig c;
    c.maps = {{"pwm.rdl", "pwm", 0x40002000}};
    const RegSpace map({{"/p/pwm.rdl", rdl}}, c);
    const auto lines = [&](RegSide s) {
        reg_map_lines(map, [&](const std::string&) { return rdl; }, &s);
        return s;
    };

    // The RTL.
    const std::string v = slurp(dir + "/rtl/pwm.v"), vhd = slurp(dir + "/rtl/pwm.vhd");
    const auto in_v = [&](const std::string& text) { return lines(regs_in_rtl(map, {{"/p/rtl/pwm.v", text}})); };
    const auto in_vhd = [&](const std::string& text) { return lines(regs_in_rtl(map, {{"/p/rtl/pwm.vhd", text}})); };
    check("Verilog behind AXI4-Lite", brief(in_v(v)), "9 agree");
    check("VHDL behind Wishbone", brief(in_vhd(vhd)), "9 agree");
    for (const Plant& p : std::initializer_list<Plant>{
             {"4'h1:\n", "4'h9:\n", "8 agree; pwm.period address pwm.v:115 pwm.rdl:18"},
             {"16'd1000;", "16'd100;", "8 agree; pwm.period reset pwm.v:96 pwm.rdl:18"},
             {"reg [15:0] duty_reg;", "reg [11:0] duty_reg;", "8 agree; pwm.duty width pwm.v:118 pwm.rdl:23"},
             {"status_reg & ~S_AXI", "status_reg | S_AXI", "8 agree; pwm.status access pwm.v:128 pwm.rdl:34; pwm.status access pwm.v:129 pwm.rdl:34"},
             {"4'h3: reg_data_out = {16'd0, count_reg}", "4'h3: reg_data_out = {16'd0, duty_reg}", "8 agree; pwm.count address pwm.v:148 pwm.rdl:28"},
             {"irq_set_reg | S_AXI_WDATA[1:0]", "S_AXI_WDATA[1:0]", "8 agree; pwm.irq_set access pwm.v:120 pwm.rdl:40; pwm.irq_set access pwm.v:120 pwm.rdl:40"},
             {"ctrl_div <= S_AXI_WDATA[15:8]", "ctrl_div <= S_AXI_WDATA[23:16]", "8 agree; pwm.ctrl width pwm.v:111 pwm.rdl:13"},
             {"50574d31;", "50574d32;", "8 agree; pwm.id reset pwm.v:148 pwm.rdl:55"},
             {"4'h5: reg_data_out = {30'd0, irq_set_reg}", "4'h5: reg_data_out = 0", "8 agree; pwm.irq_set access pwm.v:148 pwm.rdl:40; pwm.irq_set access pwm.v:148 pwm.rdl:40"},
             {"4'h6: if (S_AXI_WSTRB[0])", "4'h3: if (S_AXI_WSTRB[0])", "8 agree; pwm.trigger address pwm.v:122 pwm.rdl:45"},
             {"period_reg  <= 16'd1000;", "", "8 agree; pwm.period reset pwm.v:45 pwm.rdl:18"},
             {"default: ;\n", "4'h3: count_reg <= S_AXI_WDATA[15:0];\n default: ;\n", "8 agree; pwm.count access pwm.v:125 pwm.rdl:28"},
             {"== 4'h7) periods_reg <=", "== 4'hb) periods_reg <=", "8 agree; pwm.periods access pwm.v:148 pwm.rdl:50"},
             {"4'h7: reg_data", "4'h6: reg_data", "8 agree; pwm.periods access pwm.v:148 pwm.rdl:50"},
             {"4'h4: if (S_AXI_WSTRB[0]) status_reg", "4'h5: if (S_AXI_WSTRB[0]) status_reg", "7 agree; pwm.status address pwm.v:128 pwm.rdl:34; pwm.irq_set address pwm.v:128 pwm.rdl:40"},
             {"irq_set_reg <= irq_set_reg | S_AXI_WDATA[1:0]", "irq_set_reg <= irq_set_reg & S_AXI_WDATA[1:0]", "8 agree; pwm.irq_set access pwm.v:120 pwm.rdl:40; pwm.irq_set access pwm.v:120 pwm.rdl:40"},
             {"{ctrl_invert, ctrl_en} <=", "{ctrl_en, ctrl_invert} <=", "8 agree; pwm.ctrl width pwm.v:110 pwm.rdl:13; pwm.ctrl width pwm.v:110 pwm.rdl:13"},
             {"{16'd0, ctrl_div, 6'd0, ctrl_invert, ctrl_en}", "{15'd0, ctrl_div, 7'd0, ctrl_invert, ctrl_en}", "8 agree; pwm.ctrl width pwm.v:148 pwm.rdl:13; pwm.ctrl width pwm.v:148 pwm.rdl:13"},
         })
        check(std::string("Verilog: ") + p.was + " -> " + p.now, brief(in_v(planted(v, p))), p.found);
    for (const Plant& p : std::initializer_list<Plant>{
             {"\"000100\"", "\"001001\"", "8 agree; pwm.period access pwm.vhd:42 pwm.rdl:18"},
             {"to_unsigned(1000, 16)", "to_unsigned(100, 16)", "8 agree; pwm.period reset pwm.vhd:68 pwm.rdl:18"},
             {"irq_set or dat_i", "dat_i", "8 agree; pwm.irq_set access pwm.vhd:90 pwm.rdl:40; pwm.irq_set access pwm.vhd:90 pwm.rdl:40"},
             {"status(i) <= '0'", "status(i) <= '1'", "8 agree; pwm.status access pwm.vhd:124 pwm.rdl:34; pwm.status access pwm.vhd:127 pwm.rdl:34"},
             {"div => x\"10\"", "div => x\"01\"", "8 agree; pwm.ctrl reset pwm.vhd:67 pwm.rdl:13"},
             {"6x\"14\"", "6x\"24\"", "8 agree; pwm.irq_set address pwm.vhd:90 pwm.rdl:40"},
             {"dat_o(15 downto 0) <= std_ulogic_vector(count)", "dat_o(15 downto 0) <= std_ulogic_vector(duty)", "8 agree; pwm.count address pwm.vhd:151 pwm.rdl:28"},
             {"dat_o(7 downto 0) <= std_ulogic_vector(periods)", "dat_o(6 downto 0) <= std_ulogic_vector(periods(6 downto 0))", "8 agree; pwm.periods width pwm.vhd:154 pwm.rdl:50"},
             {"dat_i(15 downto 8)", "dat_i(23 downto 16)", "8 agree; pwm.ctrl width pwm.vhd:80 pwm.rdl:13"},
             {"            duty    <= to_unsigned(500, 16);\n", "", "8 agree; pwm.duty reset pwm.vhd:43 pwm.rdl:23"},
             {"signal trigger : std_ulogic_vector(7 downto 0)", "signal trigger : std_ulogic_vector(3 downto 0)", "8 agree; pwm.trigger width pwm.vhd:93 pwm.rdl:45"},
             {"x\"50574d31\"", "x\"50574d30\"", "8 agree; pwm.id reset pwm.vhd:155 pwm.rdl:55"},
         })
        check(std::string("VHDL: ") + p.was + " -> " + p.now, brief(in_vhd(planted(vhd, p))), p.found);
    // The firmware.
    const std::string header = slurp(dir + "/fw/pwm.h"), main_c = slurp(dir + "/fw/main.c"), rust = slurp(dir + "/fw/pwm.rs");
    const auto in_fw = [&](const std::string& h, const std::string& m) { return lines(regs_in_firmware(map, {{"/p/fw/main.c", m, "c"}, {"/p/fw/pwm.h", h, "c"}})); };
    const auto in_rust = [&](const std::string& text) { return lines(regs_in_firmware(map, {{"/p/fw/pwm.rs", text, "rust"}})); };
    check("C", brief(in_fw(header, main_c)), "9 agree");
    check("Rust", brief(in_rust(rust)), "9 agree");
    for (const Plant& p : std::initializer_list<Plant>{
             {"0x08\n", "0x09\n", "8 agree; pwm.duty address pwm.h:9 pwm.rdl:23"},
             {"PWM_DUTY_OFFSET     0x08", "PWM_DUTY_OFFSET     0x0c", "8 agree; pwm.duty address pwm.h:9 pwm.rdl:23"},
             {"PWM_BASE 0x40002000u", "PWM_BASE 0x40003000u", "9 agree; pwm address pwm.h:5 pwm.rdl:13"},
             {"CTRL_EN         (1u << 0)", "CTRL_EN         (1u << 2)", "8 agree; pwm.ctrl width pwm.h:17 pwm.rdl:13"},
             {"INVERT     (1u << 1)", "INVERT     (1u << 4)", "8 agree; pwm.ctrl width pwm.h:18 pwm.rdl:13"},
             {"DIV_SHIFT  8", "DIV_SHIFT  9", "8 agree; pwm.ctrl width pwm.h:19 pwm.rdl:13; pwm.ctrl width pwm.h:20 pwm.rdl:13"},
             {"(0xffu <<", "(0x7fu <<", "8 agree; pwm.ctrl width pwm.h:20 pwm.rdl:13"},
             {"DIV_WIDTH  8", "DIV_WIDTH  7", "8 agree; pwm.ctrl width pwm.h:21 pwm.rdl:13"},
             {"CTRL_RESET      0x1000", "CTRL_RESET      0x100", "8 agree; pwm.ctrl reset pwm.h:22 pwm.rdl:13"},
             {"PERIOD_RESET    1000", "PERIOD_RESET    100", "8 agree; pwm.period reset pwm.h:23 pwm.rdl:18"},
             {"enum { PWM_STATUS_WRAP_BIT,", "enum { PWM_STATUS_WRAP_BIT = 1,", "8 agree; pwm.status width pwm.h:27 pwm.rdl:34; pwm.status width pwm.h:27 pwm.rdl:34"},
             {"    volatile uint32_t DUTY;\n", "", "3 agree; pwm.count address pwm.h:32 pwm.rdl:28 +5"},
             {"volatile uint32_t DUTY;", "volatile uint8_t DUTY;", "8 agree; pwm.duty width pwm.h:32 pwm.rdl:23"},
             {"    volatile uint32_t STATUS;", "    const volatile uint32_t STATUS;", "8 agree; pwm.status access pwm.h:34 pwm.rdl:34"},
             {"uint32_t WRAP : 1", "uint32_t WRAP : 2", "8 agree; pwm.irq_set width pwm.h:38 pwm.rdl:40; pwm.irq_set width pwm.h:39 pwm.rdl:40"},
             {"    volatile uint32_t PERIOD;\n    volatile uint32_t DUTY;", "    volatile uint32_t DUTY;\n    volatile uint32_t PERIOD;", "7 agree; pwm.duty address pwm.h:31 pwm.rdl:23; pwm.period address pwm.h:32 pwm.rdl:18"},
         })
        check(std::string("pwm.h: ") + p.was + " -> " + p.now, brief(in_fw(planted(header, p), main_c)), p.found);
    for (const Plant& p : std::initializer_list<Plant>{
             {"PWM->DUTY = duty", "PWM->COUNT = duty", "8 agree; pwm.count access main.c:8 pwm.rdl:28"},
             {"PWM->COUNT < 10", "PWM->TRIGGER < 10", "8 agree; pwm.trigger access main.c:23 pwm.rdl:45"},
             {"_OFFSET) = status", "_OFFSET) |= status", "8 agree; pwm.status access main.c:17 pwm.rdl:34"},
             {"PWM_TRIGGER_OFFSET, 0xa5", "PWM_ID_OFFSET, 0xa5", "8 agree; pwm.id access main.c:11 pwm.rdl:55"},
             {"PWM->PERIOD = period", "*(volatile uint64_t *)(PWM_BASE + 4) = period", "8 agree; pwm.period width main.c:7 pwm.rdl:18"},
             {"PWM->CTRL |= PWM_CTRL_EN", "PWM->TRIGGER |= 1", "8 agree; pwm.trigger access main.c:10 pwm.rdl:45"},
         })
        check(std::string("main.c: ") + p.was + " -> " + p.now, brief(in_fw(header, planted(main_c, p))), p.found);
    for (const Plant& p : std::initializer_list<Plant>{
             {"= 0x08", "= 0x04", "8 agree; pwm.duty address pwm.rs:4 pwm.rdl:23"},
             {"0xff << 8", "0xff << 4", "8 agree; pwm.ctrl width pwm.rs:5 pwm.rdl:13"},
             {"count: RO", "count: WO", "8 agree; pwm.count access pwm.rs:12 pwm.rdl:28"},
             {"pub duty: RW<u32>", "pub duty: RW<u64>", "2 agree; pwm.duty width pwm.rs:11 pwm.rdl:23; pwm.count address pwm.rs:12 pwm.rdl:28 +5"},
             {"    pub period: RW<u32>,\n", "", "1 agree; pwm.duty address pwm.rs:10 pwm.rdl:23 +6; ? pwm.period"},
         })
        check(std::string("pwm.rs: ") + p.was + " -> " + p.now, brief(in_rust(planted(rust, p))), p.found);

    // What generators write of the same map: nothing is said of it.
    check("PeakRDL's RTL", brief(regs_in_rtl(map, {{"/p/gen/pwm_pkg.sv", slurp(dir + "/gen/pwm_pkg.sv")}, {"/p/gen/pwm.sv", slurp(dir + "/gen/pwm.sv")}})), "9 agree");
    check("PeakRDL's C header", brief(regs_in_firmware(map, {{"/p/gen/pwm_peakrdl.h", slurp(dir + "/gen/pwm_peakrdl.h"), "c"}})), "9 agree");
    RegMap read;
    std::string why;
    check("the map read", reg_read("pwm.rdl", rdl, &read, &why) ? "read" : why, "read");
    check("blit's C header", brief(regs_in_firmware(map, {{"/p/gen/pwm_regs.h", reg_c_header(read), "c"}})), "9 agree");
    const RegSpace soc({{"/p/csr.json", R"({"csr_bases": {"ctrl": 0, "leds": 4096}, "csr_registers": {
        "ctrl_scratch": {"addr": 4, "size": 1, "type": "rw"}, "ctrl_bus_errors": {"addr": 8, "size": 1, "type": "ro"},
        "leds_out": {"addr": 4096, "size": 1, "type": "rw"}}, "constants": {"config_csr_data_width": 32}, "memories": {}})"}}, {});
    const std::string litex = slurp(dir + "/gen/litex.v");
    check("LiteX's RTL", brief(regs_in_rtl(soc, {{"/p/gateware/soc.v", litex}})), "3 agree");
    check("LiteX's RTL, a bank moved", brief(regs_in_rtl(soc, {{"/p/gateware/soc.v", planted(litex, {"[13:9] == 2'd2", "[13:9] == 2'd3", ""})}})), "2 agree; leds.out address soc.v:39 csr.json:0");
    const std::string csr_h =
        "#ifndef CSR_BASE\n#define CSR_BASE 0x0L\n#endif\n"
        "#define CSR_CTRL_SCRATCH_ADDR (CSR_BASE + 0x4L)\n#define CSR_CTRL_SCRATCH_SIZE 1\n"
        "#define CSR_CTRL_BUS_ERRORS_ADDR (CSR_BASE + 0x8L)\n#define CSR_LEDS_OUT_ADDR (CSR_BASE + 0x1000L)\n"
        "static inline uint32_t ctrl_scratch_read(void) {\n\treturn csr_read_simple((CSR_BASE + 0x4L));\n}\n"
        "static inline void ctrl_scratch_write(uint32_t v) {\n\tcsr_write_simple(v, (CSR_BASE + 0x4L));\n}\n"
        "static inline uint32_t ctrl_bus_errors_read(void) {\n\treturn csr_read_simple((CSR_BASE + 0x8L));\n}\n"
        "static inline void leds_out_write(uint32_t v) {\n\tcsr_write_simple(v, (CSR_BASE + 0x1000L));\n}\n";
    check("LiteX's header", brief(regs_in_firmware(soc, {{"/p/csr.h", csr_h, "c"}})), "3 agree");
    check("LiteX's, a register moved", brief(regs_in_firmware(soc, {{"/p/csr.h", planted(csr_h, {"CSR_LEDS_OUT_ADDR (CSR_BASE + 0x1000L)", "CSR_LEDS_OUT_ADDR (CSR_BASE + 0x1800L)", ""}), "c"}})), "2 agree; leds.out address csr.h:7 csr.json:0");
    check("a write of what is read only, by its accessor", brief(regs_in_firmware(soc, {{"/p/csr.h", csr_h, "c"}, {"/p/main.c", "void f(void) {\n  csr_write_simple(0, CSR_CTRL_BUS_ERRORS_ADDR);\n}\n", "c"}})), "2 agree; ctrl.bus_errors access main.c:2 csr.json:0");
    check("Xilinx's", brief(regs_in_firmware(map, {{"/p/pwm.h", header, "c"}, {"/p/main.c", "void f(void) {\n  Xil_Out32(PWM_BASE + PWM_COUNT_OFFSET, 1);\n  (void)Xil_In32(PWM_BASE + PWM_TRIGGER_OFFSET);\n}\n", "c"}})), "7 agree; pwm.count access main.c:2 pwm.rdl:28; pwm.trigger access main.c:3 pwm.rdl:45");

    // Two of one map, one module: what is found is as true of both.
    RegConfig two = c;
    two.maps.push_back({"pwm.rdl", "pwm_b", 0x40003000});
    const RegSpace pair({{"/p/pwm.rdl", rdl}}, two);
    const RegSide both = regs_in_rtl(pair, {{"/p/rtl/pwm.v", planted(v, {"16'd1000;", "16'd100;", ""})}});
    check("one map used twice", brief(both), "16 agree; pwm.period reset pwm.v:96 pwm.rdl:18 +1");
    check("counted", std::to_string(reg_counts(both).differ) + " " + std::to_string(reg_counts(both).agree), "2 16");

    // Addresses that are `define`s of another file.
    std::string by_name = v;
    const char* const words[] = {"CTRL", "PERIOD", "DUTY", "COUNT", "STATUS", "IRQ_SET", "TRIGGER", "PERIODS", "ID"};
    std::string defs;
    for (int i = 0; i < 9; ++i) {
        const std::string was = "4'h" + std::to_string(i);
        defs += "`define PWM_" + std::string(words[i]) + " " + was + "\n";
        for (size_t p = 0; (p = by_name.find(was, p)) != std::string::npos;) by_name.replace(p, was.size(), "`PWM_" + std::string(words[i]));
    }
    const auto defined = [&](const std::string& d) { return brief(lines(regs_in_rtl(map, {{"/p/rtl/pwm_defs.vh", d}, {"/p/rtl/pwm.v", by_name}}))); };
    check("offsets by `define", defined(defs), "9 agree");
    check("one of them wrong", defined(planted(defs, {"DUTY 4'h2", "DUTY 4'h9", ""})), "8 agree; pwm.duty address pwm.v:118 pwm.rdl:23");

    // What cannot be followed is said, and nothing claimed of it.
    const char* const kPorts = "  input wire clk, input wire rst, input wire we, input wire [5:0] addr, input wire [31:0] wdata, output wire [31:0] rdata";
    const std::string fifo = std::string("module pwm(") + kPorts + ");\n  blackbox u_regs(.clk(clk), .we(we), .a(addr), .d(wdata), .q(rdata));\nendmodule\n";
    check("registers in a module that is not there", told(regs_in_rtl(map, {{"/p/pwm.v", fifo}})), "? pwm: nothing in pwm is named for its registers");
    check("a peripheral no module is named for", told(regs_in_rtl(map, {{"/p/uart.v", "module uart(input wire clk);\nendmodule\n"}})), "? pwm: no signal of the design is named for its registers");
    check("registers no firmware names", told(regs_in_firmware(map, {{"/p/main.c", "#define PWM_CTRL_OFFSET 0x00\nint main(void) { return 0; }\n", "c"}})), "? pwm.period and 7 more: nothing in the firmware names it");

    // The page.
    const RegSide rtl = in_v(planted(v, {"16'd1000;", "16'd100;", ""})), firmware = in_fw(header, main_c);
    const std::string page = reg_agreement_page(map, &rtl, &firmware, [](const std::string& p) { return p.substr(3); }, [](const HdlPlace& p) { return p.file + "#L" + std::to_string(p.line); });
    check("the page's start", page.substr(0, page.find("## Not checked")), "# Registers: map, RTL and firmware\n\n9 registers in [pwm.rdl](/p/pwm.rdl#L1).\n\n- RTL: 1 differs, 8 agree, 0 not checked\n- Firmware: 0 differ, 9 agree, 0 not checked\n\n## What differs\n\n### RTL\n\n- **pwm.period**, reset: pwm.period.cycles resets to 0x64 in period\\_reg; the map gives it 0x3e8 [rtl/pwm.v:96](/p/rtl/pwm.v#L96), map [pwm.rdl:18](/p/pwm.rdl#L18)\n\n");
    check("and with no firmware", reg_agreement_page(map, &rtl, nullptr, [](const std::string& p) { return p; }, [](const HdlPlace&) { return std::string(); }).contains("- Firmware: none in this project\n") ? "said" : "not", "said");

    if (!failed) std::printf("maps, RTL and firmware: ok\n");
    return failed ? 1 : 0;
}
