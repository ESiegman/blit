// Firmware against the simulated RTL (cosim.hpp), nothing started: the
// project's configurations read and written, a module's bus found by its
// ports' names, the bench made for it, what the firmware's sources say
// (main, handlers, bases), the scripts of a run, a time as it is said, and
// the loads and stores carried out by hand on a Mac (blit_cosim_arm64.h).
// "blit_cosim_test write ..." writes a run's folder, for cosim_runs.py,
// which runs them.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "cosim.hpp"
#include "cosim/blit_cosim_arm64.h"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }
static void has(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    no \"%s\" in\n%s\n", what, part.c_str(), text.c_str());
    ++failed;
}
static void has_not(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) == std::string::npos) return;
    std::printf("FAIL: %s\n    \"%s\" is in\n%s\n", what, part.c_str(), text.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

template <class T, class F>
static std::string join(const std::vector<T>& v, F f) {
    std::string o;
    for (const T& x : v) o += (o.empty() ? "" : " ") + f(x);
    return o;
}
static std::string join(const std::vector<std::string>& v) {
    return join(v, [](const std::string& s) { return s; });
}
static std::string names(const std::vector<CosimPort>& v) {
    return join(v, [](const CosimPort& p) { return p.name + (p.width == 1 ? "" : ":" + std::to_string(p.width)); });
}

static HdlModule module_of(const std::string& text, const std::string& name) {
    for (HdlModule& m : hdl_index_file("m.sv", text).modules)
        if (m.name == name) return std::move(m);
    std::printf("FAIL: no module %s\n", name.c_str());
    ++failed;
    return {};
}
static CosimPorts ports_of(const std::string& text, const std::string& name) {
    CosimPorts p;
    if (!cosim_ports(module_of(text, name), &p)) std::printf("FAIL: no bus in %s\n", name.c_str()), ++failed;
    return p;
}
// The bus's signals and the ports they are, "awaddr=s_axi_awaddr:12".
static std::string wires(const CosimPorts& p) {
    std::string o;
    for (const auto& [n, c] : p.signals) o += (o.empty() ? "" : " ") + std::string(n) + "=" + c.name + (c.width == 1 ? "" : ":" + std::to_string(c.width)) + (c.known ? "" : "?");
    return o;
}

static const char* const kConfig = R"({ "active": "wb",
  "configs": [
    { "name": "axi", "design": { "simulator": "verilator", "files": ["rtl/timer.sv", "cosim/axi.sv"], "top": "axi", "stop": "dut.count == 3" },
      "firmware": { "sources": ["fw/main.c", "fw/timer.c"], "incdirs": ["fw"], "defines": ["__WFI=cosim_wait"], "compiler": "clang" },
      "registers": [{ "base": "0x40000000", "size": "0x1000" }, { "base": 1073807360, "size": 256 }],
      "interrupts": [{ "line": 0, "handler": "timer_isr" }, { "line": 3, "handler": "uart_isr", "edge": true }] },
    { "name": "wb", "design": { "simulator": "iverilog", "filelists": ["rtl/files.f"], "top": "wb" },
      "firmware": { "build": "make sim CFLAGS='{cflags}' LIBS='{libs}'", "program": "out/fw", "args": "-v" } } ] })";

static void configs() {
    Cosims c;
    std::string why;
    check("cosim.json read", cosims_read(kConfig, &c, &why), 1);
    check("two of them", static_cast<long long>(c.configs.size()), 2);
    if (c.configs.size() != 2) return;
    check("the active one", cosim_find(c)->name, "wb");
    check("by name", cosim_find(c, "axi")->name, "axi");
    check("none of that name", cosim_find(c, "x") == nullptr, 1);
    const Cosim& a = c.configs[0];
    check("its simulator", a.design.tool, "verilator");
    check("its other name", c.configs[1].design.tool, "icarus");
    check("the stop condition", a.stop, "dut.count == 3");
    check("sources", join(a.sources), "fw/main.c fw/timer.c");
    check("a base in text", static_cast<long long>(a.registers[0].base), 0x40000000);
    check("a base as a number", static_cast<long long>(a.registers[1].base), 0x40010000);
    check("edge", a.interrupts[1].edge && !a.interrupts[0].edge, 1);
    Cosims again;
    check("written and read", cosims_read(cosims_text(c), &again, &why), 1);
    check("the same", cosims_text(again), cosims_text(c));
    has("what is usual is left out", cosims_text(c), "\"compiler\": \"clang\"");
    has_not("what is usual is left out", cosims_text(c), "\"c++\"");
    check("an empty one", cosims_read(cosims_text({}), &again, &why), 1);

    auto wrong = [&](const char* what, const char* text, const char* want) {
        Cosims o;
        why.clear();
        check(what, cosims_read(text, &o, &why), 0);
        has(what, why, want);
    };
    wrong("not JSON", "{", "not JSON");
    wrong("no list", "{}", "no \"configs\"");
    wrong("no name", R"({"configs": [{}]})", "without its \"name\"");
    wrong("a name that is a path", R"({"configs": [{"name": "../x"}]})", "folder");
    wrong("no simulator", R"({"configs": [{"name": "a", "design": {"top": "t"}}]})", "a: the design's \"simulator\"");
    wrong("no top", R"({"configs": [{"name": "a", "design": {"simulator": "vcs"}}]})", "no \"top\"");
    wrong("no firmware", R"({"configs": [{"name": "a", "design": {"simulator": "vcs", "top": "t"}}]})", "its \"sources\", or a \"build\"");
    wrong("a build of what?", R"({"configs": [{"name": "a", "design": {"simulator": "vcs", "top": "t"}, "firmware": {"build": "make"}}]})", "\"program\"");
    wrong("no size", R"({"configs": [{"name": "a", "design": {"simulator": "vcs", "top": "t"}, "firmware": {"sources": ["a.c"]}, "registers": [{"base": "0x10"}]}]})", "registers are");
    wrong("a handler that is no name", R"({"configs": [{"name": "a", "design": {"simulator": "vcs", "top": "t"}, "firmware": {"sources": ["a.c"]}, "interrupts": [{"line": 1, "handler": "a(); b"}]}]})", "interrupts are");
}

static void ports(const std::string& timer) {
    CosimPorts p = ports_of(timer, "timer_axi");
    check("AXI", std::string(p.bus->title), "AXI");
    check("its prefix", p.prefix, "s_axi_");
    check("its signals", wires(p),
          "awvalid=s_axi_awvalid awready=s_axi_awready awaddr=s_axi_awaddr:12 wvalid=s_axi_wvalid wready=s_axi_wready wdata=s_axi_wdata:32 wstrb=s_axi_wstrb:4 bvalid=s_axi_bvalid "
          "bready=s_axi_bready bresp=s_axi_bresp:2 arvalid=s_axi_arvalid arready=s_axi_arready araddr=s_axi_araddr:12 rvalid=s_axi_rvalid rready=s_axi_rready rdata=s_axi_rdata:32 rresp=s_axi_rresp:2");
    check("its clock", names(p.clocks), "aclk");
    check("its reset, low", p.resets.size() == 1 && p.resets[0].first.name == "aresetn" && !p.resets[0].second, 1);
    check("its interrupt", names(p.irqs), "irq");
    p = ports_of(timer, "timer_wb");
    check("Wishbone", wires(p), "cyc=wb_cyc_i stb=wb_stb_i we=wb_we_i adr=wb_adr_i:12 sel=wb_sel_i:4 dat_w=wb_dat_i:32 dat_r=wb_dat_o:32 ack=wb_ack_o err=wb_err_o");
    check("its reset, high", p.resets.size() == 1 && p.resets[0].second, 1);
    check("its interrupt", names(p.irqs), "irq_o");
    check("bytes counted", p.words || p.stalls, 0);
    p = ports_of(timer, "timer_apb");
    check("APB", wires(p), "psel=psel penable=penable pwrite=pwrite paddr=paddr:12 pstrb=pstrb:4 pwdata=pwdata:32 prdata=prdata:32 pready=pready pslverr=pslverr");

    // Widths worked out from parameters, words counted, a stall, more than
    // one interrupt, other ports; another bus the module is the master of.
    p = ports_of(R"(module dma #(parameter AW = 12, DW = 64, parameter SW = DW / 8) (
        input i_clk, i_reset, output m_axi_awvalid, output [31:0] m_axi_awaddr,
        input i_wb_cyc, i_wb_stb, i_wb_we, input [AW-1:3] i_wb_addr, input [DW-1:0] i_wb_data, input [SW-1:0] i_wb_sel,
        output o_wb_stall, o_wb_ack, output [DW-1:0] o_wb_data,
        output o_rx_int, output [1:0] o_tx_irq, input [3:0] i_mode, output o_busy);
    endmodule)", "dma");
    check("a stall and words", wires(p), "cyc=i_wb_cyc stb=i_wb_stb we=i_wb_we adr=i_wb_addr:9 sel=i_wb_sel:8 dat_w=i_wb_data:64 dat_r=o_wb_data:64 ack=o_wb_ack stall=o_wb_stall");
    check("both told", p.words && p.stalls && p.data == 64, 1);
    check("two interrupt ports", names(p.irqs), "o_rx_int o_tx_irq:2");
    check("the others in", names(p.inputs), "i_mode:4");
    check("the others out", names(p.outputs), "m_axi_awvalid m_axi_awaddr:32 o_busy");
    check("a clock and a reset by their names", names(p.clocks) + " " + p.resets[0].first.name, "i_clk i_reset");
    // LiteX's and SpinalHDL's names, and AXI4 with IDs.
    p = ports_of("module spinal (input clk, reset, input bus_aw_valid, output bus_aw_ready, input [7:0] bus_aw_payload_addr, input [3:0] bus_aw_payload_id, input [7:0] bus_aw_payload_len, "
                 "input bus_w_valid, output bus_w_ready, input [31:0] bus_w_payload_data, input bus_w_payload_last, output bus_b_valid, input bus_b_ready, "
                 "input bus_ar_valid, output bus_ar_ready, input [7:0] bus_ar_payload_addr, output bus_r_valid, input bus_r_ready, output [31:0] bus_r_payload_data); endmodule", "spinal");
    has("a generator's names", wires(p), "awid=bus_aw_payload_id:4 awlen=bus_aw_payload_len:8 wlast=bus_w_payload_last");
    p = ports_of("module litex (input sys_clk, sys_rst, input [29:0] wb_adr, input [31:0] wb_dat_w, output [31:0] wb_dat_r, input [3:0] wb_sel, input wb_cyc, wb_stb, output wb_ack, input wb_we); endmodule", "litex");
    check("30 bits of address: words", p.words, 1);
    CosimPorts none;
    check("no bus", cosim_ports(module_of(timer, "timer_core"), &none), 0);
    check("a master is not one", cosim_ports(module_of("module m (output cyc, stb, we, output [31:0] adr, dat_w, input [31:0] dat_r, input ack); endmodule", "m"), &none), 0);
}

static void benches(const std::string& timer) {
    HdlModule m = module_of(timer, "timer_wb");
    CosimPorts p;
    if (!cosim_ports(m, &p)) return;
    std::string b = cosim_bench(m, p, "timer_wb_cosim");
    has("the module", b, "timer_wb dut (");
    has("its clock and reset", b, ".clk_i(clk), .rst_i(rst)");
    has("its interrupt", b, ".irq({31'b0, irq_o})");
    has("blit's master", b, "blit_cosim_wb #(.DATA(32), .ADDR(12)) firmware (");
    has("the stop condition", b, "`include \"blit_cosim_stop.vh\"");
    has("what the module has not, told", b, ".stall(1'b0)");
    has("the bench is a module blit reads", hdl_index_file("b.sv", b).modules.empty() ? "" : hdl_index_file("b.sv", b).modules[0].name, "timer_wb_cosim");
    m = module_of(timer, "timer_axi");
    if (!cosim_ports(m, &p)) return;
    b = cosim_bench(m, p, "t");
    has("a low reset", b, ".aresetn(!rst)");
    has("what the module does not take, left open", b, ".awprot()");
    m = module_of("module two (input clk, rst, input [7:0] paddr, input psel, penable, pwrite, input [31:0] pwdata, output [31:0] prdata, output a_irq, output [2:0] b_irq, input [3:0] mode, output led); endmodule", "two");
    if (!cosim_ports(m, &p)) return;
    b = cosim_bench(m, p, "t");
    has("the lines in their order", b, ".irq({28'b0, b_irq, a_irq})");
    has("which is which", b, "a_irq 0, b_irq 1 to 3");
    has("always ready", b, ".pready(1'b1)");
    has("an input held", b, ".mode('0)");
    has("an output open", b, ".led()");
}

static void sources() {
    check("a main", cosim_has_main("static int x;\nint main(void)\n{\n}"), 1);
    check("not one: a call, a comment, another name", cosim_has_main("// int main(void) {\nint domain(void) { return main(); }\nint main(void);"), 0);
    check("handlers", join(cosim_handlers("void timer_isr(void) { }\nvoid UART0_IRQHandler() {\n}\n/* void old_isr(void) { } */\nvoid enable_irq(void) {}\nint set_handler(int n) { }\nvoid spi_irq(void);\n")),
          "timer_isr UART0_IRQHandler");
    const std::vector<u64> bases = cosim_bases("#define SPI_ADDR 0x50000000\n#define TIMER_BASE (0x40000000u)\n# define UART_BASE 0x4001'0000\n#define IRQ_BASE 0x10\n// #define X_BASE 0x60000000\n");
    check("bases first", bases.empty() ? 0 : static_cast<long long>(bases.front()), 0x40000000);
    check("then other addresses", bases.empty() ? 0 : static_cast<long long>(bases.back()), 0x50000000);
    auto match = [](const std::vector<std::string>& irqs, const std::vector<std::string>& handlers) {
        std::vector<CosimPort> p;
        for (const std::string& i : irqs) p.push_back({.name = i});
        return join(cosim_match(p, handlers), [](int n) { return std::to_string(n); });
    };
    check("one of each", match({"irq"}, {"timer_isr"}), "0");
    check("by their names", match({"uart_irq", "timer0_int", "spi_irq"}, {"TIMER0_IRQHandler", "UART_IRQHandler"}), "1 0 -1");
    check("none told", match({"irq"}, {"a_isr", "b_isr"}), "-1");
    std::vector<CosimWindow> w;
    auto windows = [&] { return join(w, [](const CosimWindow& x) { char b[64]; std::snprintf(b, sizeof b, "%llx+%llx", static_cast<unsigned long long>(x.base), static_cast<unsigned long long>(x.size)); return std::string(b); }); };
    check("a base, a size, a range", cosim_windows_read("0x40000000, 0x40010000+0x100, 0x40020000-0x40020fff", &w), 1);
    check("they are", windows(), "40000000+1000 40010000+100 40020000+1000");
    check("not one", cosim_windows_read("timer", &w), 0);
    check("nothing", cosim_windows_read(" ", &w), 0);
    const RegSpace space({{"m.rdl", "addrmap m { external reg { field { sw=rw; } a; } r @0x40000000; reg { field { sw=rw; } a; } s @0x40000010; };"}}, {});
    w = cosim_windows(space);
    check("a register map's", windows(), "40000000+1000");
}

static void runs() {
    Cosims c;
    std::string why;
    if (!cosims_read(kConfig, &c, &why)) return;
    FileList fl;
    fl.files = {"/p/rtl/timer.sv", "/p/cosim/axi.sv"};
    CosimRun r;
    check("a run", cosim_run(c.configs[0], "/p", "/p/.blit/cosim/axi", fl, c.configs[0].registers, &r, &why), 1);
    auto file = [&](const char* name) {
        for (const CosimFile& f : r.files)
            if (f.name == name) return f.text;
        return std::string();
    };
    check("the firmware", r.program, "/p/.blit/cosim/axi/firmware");
    has("its sources, each by its compiler", file("build.sh"), "$CC $BLIT_COSIM_CFLAGS -g -Ifw -D__WFI=cosim_wait -c fw/main.c -o \"$D/0-main.c.o\"");
    has("DPI", file("build.sh"), "/p/.blit/cosim/axi/blit_cosim_sim.c");
    has("waves", file("build.sh"), "--trace");
    has("the master last", file("files.f"), "/p/cosim/axi.sv\n/p/.blit/cosim/axi/blit_cosim.sv");
    has("the condition", file("blit_cosim_stop.vh"), "assign stop = (dut.count == 3);");
    has("the registers", file("cosim_config.c"), "{{0x40000000, 0x00001000}, {0x40010000, 0x00000100}, {0, 0}}");
    has("the handlers", file("cosim_config.c"), "{3, 1, uart_isr, \"uart_isr\"}");
    has("the waves' path, the run's own", file("run.sh"), "\"+blit_waves=$W\"");
    has_not("every mark put in", file("run.sh"), "BLIT_WAVES_HERE");
    has("the firmware's source", file("blit_cosim.c"), "__tsan_volatile_read");
    check("the project's own build", cosim_run(c.configs[1], "/p", "/p/.blit/cosim/wb", fl, c.configs[0].registers, &r, &why), 1);
    check("its program", r.program, "/p/out/fw");
    has("what it is given", file("build.sh"), "make sim CFLAGS='$BLIT_COSIM_CFLAGS' LIBS='$BLIT_COSIM_LIBS'");
    has("Icarus: VPI", file("build.sh"), "-DBLIT_COSIM_VPI");
    has("its argument", file("run.sh"), "/p/out/fw -v\n");
    c.configs[0].design.tool = "xsim";
    check("xsim", cosim_run(c.configs[0], "/p", "/d", fl, c.configs[0].registers, &r, &why), 1);
    has("its waves", file("run.sh"), "\"blit_waves=$W\"");
    c.configs[0].design.tool = "ghdl";
    check("VHDL alone", cosim_run(c.configs[0], "/p", "/d", fl, c.configs[0].registers, &r, &why), 0);
    has("says so", why, "GHDL reads VHDL alone");
    c.configs[0].design.tool = "vcs";
    check("no registers", cosim_run(c.configs[0], "/p", "/d", fl, {}, &r, &why), 0);
    has("says so", why, "no registers");
    check("a folder with a space", cosim_run(c.configs[0], "/a b", "/a b/d", fl, c.configs[0].registers, &r, &why), 0);
    has("says so", why, "a space in it: /a b/d");
    has("GCC's flags", cosim_flags("gcc (GCC) 16.2"), "--param tsan-distinguish-volatile=1");
    has("clang's", cosim_flags("Apple clang version 21"), "-mllvm -tsan-distinguish-volatile=1");

    check("gdb's answer", static_cast<long long>(cosim_time_read("$1 = 215000")), 215000);
    check("lldb's", static_cast<long long>(cosim_time_read("(unsigned long long) 1250000\n")), 1250000);
    check("none", static_cast<long long>(cosim_time_read("No symbol \"blit_cosim_sync\" in current context.")), 0);
    check("ns", cosim_time_text(215000), "215 ns");
    check("us", cosim_time_text(1250000), "1.25 us");
    check("ps", cosim_time_text(7), "7 ps");
    check("nothing", cosim_time_text(0), "0 ps");
}

// ---- arm64's loads and stores ----

static unsigned char bytes[64];
static unsigned char* shadow(uint64_t at, unsigned size) { return at >= 0x40000000 && at + size <= 0x40000040 ? bytes + (at - 0x40000000) : nullptr; }

static void arm64() {
    struct Case {
        const char* what;
        u32 insn;
        u64 x1;            // (where the register is)
        int into;          // the register read into, -1 for a write
        u64 want;          // what it then holds, or the bytes written there (as `size` of them, little endian)
        unsigned at, size;
        u64 base_after;
    };
    const u64 B = 0x40000000;
    // (each encoding as clang's assembler gives it)
    const Case kCases[] = {
        {"ldr w0,[x1]", 0xb9400020, B, 0, 0x83828180, 0, 0, B},
        {"ldr w0,[x1,#16]", 0xb9401020, B, 0, 0x93929190, 0, 0, B},
        {"str w2,[x1,#4]", 0xb9000422, B, -1, 2, 4, 4, B},
        {"str wzr,[x1]", 0xb900003f, B, -1, 0, 0, 4, B},
        {"ldrb w3,[x1,#3]", 0x39400c23, B, 3, 0x83, 0, 0, B},
        {"strb w3,[x1,#1]", 0x39000423, B, -1, 0xf3, 1, 1, B},
        {"strh w3,[x1],#2", 0x78002423, B + 8, -1, 0xf2f3, 8, 2, B + 10},
        {"ldrsb w4,[x1]", 0x39c00024, B, 4, 0xffffff80, 0, 0, B},
        {"ldrsb x4,[x1]", 0x39800024, B, 4, 0xffffffffffffff80, 0, 0, B},
        {"ldrsw x4,[x1]", 0xb9800024, B, 4, 0xffffffff83828180, 0, 0, B},
        {"ldrsh w4,[x1]", 0x79c00024, B, 4, 0xffff8180, 0, 0, B},
        {"ldur w5,[x1,#-4]", 0xb85fc025, B + 8, 5, 0x87868584, 0, 0, B + 8},
        {"ldr w5,[x1,#4]!", 0xb8404c25, B, 5, 0x87868584, 0, 0, B + 4},
        {"ldr w5,[x1],#-8", 0xb85f8425, B + 8, 5, 0x8b8a8988, 0, 0, B},
        {"ldr w6,[x1,x2,lsl #2]", 0xb8627826, B, 6, 0x8b8a8988, 0, 0, B},
        {"ldr w6,[x1,w2,uxtw #2]", 0xb8625826, B, 6, 0x8b8a8988, 0, 0, B},
        {"ldr w6,[x1,w2,sxtw #2]", 0xb862d826, B, 6, 0x8b8a8988, 0, 0, B},
        {"ldr x7,[x1]", 0xf9400027, B, 7, 0x8786858483828180, 0, 0, B},
        {"str x7,[sp,#8]", 0xf90007e7, B, -1, 7, 24, 8, B},
        {"ldp w8,w9,[x1]", 0x29402428, B, 9, 0x87868584, 0, 0, B},
        {"stp w8,w9,[x1,#8]", 0x29012428, B, -1, 0x900000008, 8, 8, B},
        {"stp x8,x9,[x1],#16", 0xa8812428, B, -1, 9, 8, 8, B + 16},
        {"ldpsw x8,x9,[x1]", 0x69402428, B, 8, 0xffffffff83828180, 0, 0, B},
        {"ldar w10,[x1]", 0x88dffc2a, B, 10, 0x83828180, 0, 0, B},
        {"stlrb w10,[x1]", 0x089ffc2a, B, -1, 10, 0, 1, B},
    };
    auto fresh = [](u64 x1) {
        blit_arm64 r;
        for (unsigned i = 0; i < 31; ++i) r.x[i] = i;
        r.x[1] = x1, r.x[3] = 0xf1f2f3, r.sp = 0x40000010;
        for (unsigned i = 0; i < sizeof bytes; ++i) bytes[i] = static_cast<unsigned char>(0x80 + i);
        return r;
    };
    for (const Case& c : kCases) {
        blit_arm64 r = fresh(c.x1);
        check(c.what, blit_arm64_access(c.insn, &r, shadow), 1);
        u64 got = 0;
        if (c.into >= 0) got = r.x[c.into];
        else std::memcpy(&got, bytes + c.at, c.size);
        check(c.what, static_cast<long long>(got), static_cast<long long>(c.want));
        check((std::string(c.what) + ": its base").c_str(), static_cast<long long>(r.x[1]), static_cast<long long>(c.base_after));
    }
    // Not carried out: a vector's, an atomic, a prefetch, no load at all, an address that is no register's.
    for (const auto& [what, insn, x1] : {std::tuple<const char*, u32, u64>{"ldr q0,[x1]", 0x3dc00020, B}, {"ldadd w0,w1,[x1]", 0xb8200021, B}, {"prfm", 0xf9800020, B}, {"add x0,x1,x2", 0x8b020020, B},
                                         {"ldr w0,[x1] elsewhere", 0xb9400020, 0x50000000}}) {
        blit_arm64 r = fresh(x1);
        check(what, blit_arm64_access(insn, &r, shadow), 0);
        check(what, static_cast<long long>(r.x[0]), 0);
    }
}

// write SOURCE.sv MODULE SIMULATOR COMPILER ROOT DIR [STOP]: a run's folder,
// the bench made as "Set up a co-simulation" makes it; run.sh's path said.
static int write_run(int argc, char** argv) {
    if (argc < 8) return 2;
    const std::string source = argv[2], module = argv[3], root = argv[6], dir = argv[7];
    Cosim c;
    c.name = c.design.top = module + "_cosim";
    c.design.tool = argv[4];
    c.compiler = argv[5];
    c.sources = {"main.c", "timer.c"};
    c.interrupts = {{.line = 0, .handler = "timer_isr"}};
    if (argc > 8) c.stop = argv[8];
    const HdlModule m = module_of(slurp(source), module);
    CosimPorts p;
    if (!cosim_ports(m, &p)) return 1;
    std::ofstream(dir + "/bench.sv") << cosim_bench(m, p, c.design.top);
    FileList fl;
    fl.files = {source, dir + "/bench.sv"};
    CosimRun r;
    std::string why;
    if (!cosim_run(c, root, dir, fl, {{.base = 0x40000000, .size = 0x1000}}, &r, &why)) return std::printf("%s\n", why.c_str()), 1;
    for (const CosimFile& f : r.files) std::ofstream(dir + "/" + f.name) << f.text;
    return failed != 0;
}

// One thing changed in .blit/cosim.json by blit: the rest of its text as somebody wrote it.
static void kept() {
    const std::string had = R"({
  // Timer first: it is the quick one.
  "configs": [
    { "name": "a", "owner": "us",
      "design": { "simulator": "icarus", "top": "a_cosim", "files": ["a.sv"], "stop": "x == 1" },  // (ours)
      "firmware": { "sources": ["a.c"] },
      "registers": [{ "base": "0x40000000", "size": "0x1000" }], },
  ],
}
)";
    Cosims all;
    std::string why, text = had;
    check("comments and last commas", named_parse(kCosims, had, &all, &why) ? "read" : why, "read");
    const std::string was = cosims_text(all);
    all.configs.at(0).stop = "x == 2";
    const auto again = [](const std::string& t, std::string* out, std::string* bad) {
        Cosims back;
        return named_parse(kCosims, t, &back, bad) && (*out = cosims_text(back), true);
    };
    check("changed", named_change(kCosims.file, &text, was, cosims_text(all), again, &why) ? "done" : why, "done");
    std::string want = had;
    want.replace(want.find("x == 1"), 6, "x == 2");
    check("that alone", text, want);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "write") == 0) return write_run(argc, argv);
    const std::string timer = slurp(std::string(argc > 1 ? argv[1] : "tests/cosim") + "/timer.sv");
    configs();
    kept();
    ports(timer);
    benches(timer);
    sources();
    runs();
    arm64();
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
