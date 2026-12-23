// A register's signals in a design, and a signal's registers
// (regrtl.hpp): SystemVerilog written by hand, behind AXI4-Lite and
// Wishbone, a LiteX SoC's one flat module, and VHDL.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "regrtl.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static std::string signals(const HdlIndex& ix, const RegSpace& s, const char* reg) {
    std::string out;
    for (const RegSignal& r : reg_signals(ix, s.named(reg))) out += r.module + "." + r.name + (r.field ? "(" + r.field->name + ")" : "") + ":" + std::to_string(r.at.line) + " ";
    return out;
}

static std::string registers(const HdlIndex& ix, const RegSpace& s, const char* module, const char* signal, const char* path = "") {
    std::string out;
    for (const RegSpace::At& a : reg_of_signal(ix, s, module, signal, path)) out += reg_full(a) + " ";
    return out;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/busregs";
    RegConfig c;
    c.maps = {{"timer.rdl", "timer0", 0x40000000}, {"timer.rdl", "timer1", 0x40001000}};
    const RegSpace s({{"/p/timer.rdl", slurp(dir + "/timer.rdl")}}, c);
    const char* const other = "module uart(input clk);\n  logic [31:0] ctrl_q;\nendmodule\n";
    const HdlIndex ix = hdl_index({{"timer.sv", slurp(dir + "/rtl/timer.sv")}, {"timer_axil.sv", slurp(dir + "/rtl/timer_axil.sv")}, {"timer_wb.sv", slurp(dir + "/rtl/timer_wb.sv")}, {"uart.sv", other}});
    check("ctrl's, not the UART's of that name", signals(ix, s, "timer0.ctrl"), "timer.ctrl_q:12 ");
    check("a field's own flip-flop", signals(ix, s, "timer1.status"), "timer.status_expired_q(expired):15 ");
    check("a signal of either timer", registers(ix, s, "timer", "ctrl_q"), "timer0.ctrl timer1.ctrl ");
    check("of the one whose instance it is in", registers(ix, s, "timer", "ctrl_q", "tb_axil.dut.u_timer1"), "timer1.ctrl ");
    check("a field's", registers(ix, s, "timer", "status_expired_q", "tb_axil.dut.u_timer0"), "timer0.status ");
    check("named for none", registers(ix, s, "timer", "mask"), "");

    const RegSpace litex({{"/p/csr.json", slurp(dir + "/csr.json")}}, {});
    const HdlIndex soc = hdl_index({{"soc.v",
                                     "module soc(input wire sys_clk);\n"
                                     "reg [31:0] main_timer0_en_storage = 32'd0;\n"
                                     "reg main_timer0_en_re = 1'd0;\n"
                                     "wire [63:0] main_timer0_uptime_status;\n"
                                     "reg [7:0] leds_out_storage;\n"
                                     "endmodule\n"}});
    check("LiteX's", signals(soc, litex, "timer0.en"), "soc.main_timer0_en_storage:2 ");
    check("one of two words", signals(soc, litex, "timer0.uptime[63:32]"), "soc.main_timer0_uptime_status:4 ");
    check("and back", registers(soc, litex, "soc", "leds_out_storage"), "leds.out ");

    const HdlIndex vhdl = hdl_index({{"timer.vhd",
                                      "entity Timer is\n port (clk : in std_logic);\nend entity;\n"
                                      "architecture rtl of Timer is\n signal r_ctrl : std_logic_vector(31 downto 0);\nbegin\nend architecture;\n"}});
    check("VHDL's", signals(vhdl, s, "timer0.ctrl"), "timer.r_ctrl:5 ");
    if (!failed) std::printf("registers in the RTL: ok\n");
    return failed ? 1 : 0;
}
