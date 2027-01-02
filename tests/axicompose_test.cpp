// A system of blocks made into hardware (axicompose.hpp): the systems of
// tests/axi composed, each thing that can be wrong with one said at its line
// and nothing made of it, modules' signals found under other names, and the
// C header.
//   blit_axicompose_test                     the checks
//   blit_axicompose_test write DIR SYSTEM.blocks SOURCES...   what is made of one, in
//       DIR (tests/axi_runs.py simulates and builds it); its mistakes, and 1
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "axicompose.hpp"
#include "filewrite.hpp"
#include "sysblocks.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& want) {
    if (text.find(want) != std::string::npos) return;
    std::printf("FAIL: %s: no %s in\n%s\n", what.c_str(), want.c_str(), text.substr(0, 3000).c_str());
    ++failed;
}

static std::string file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static std::string said(const std::vector<ComposeNote>& v) {
    std::string out;
    for (const ComposeNote& n : v) out += (out.empty() ? "" : "\n          ") + std::to_string(n.line) + ": " + n.text;
    return out;
}

// Small modules with every port a block here needs.
static const char* const kLite = R"(
module slave #(parameter AW = 12) (input clk, input rst_n, input [AW-1:0] s_awaddr, input s_awvalid, output s_awready, input [31:0] s_wdata, input s_wvalid, output s_wready,
    output s_bvalid, input s_bready, input [AW-1:0] s_araddr, input s_arvalid, output s_arready, output [31:0] s_rdata, output s_rvalid, input s_rready);
endmodule
module wide (input aclk, input aresetn, input [31:0] bus_awaddr_i, input bus_awvalid_i, output bus_awready_o, input [63:0] bus_wdata_i, input bus_wvalid_i, output bus_wready_o, output bus_bvalid_o, input bus_bready_i);
endmodule
module two (input aclk, input aresetn, input s0_arvalid, output s0_arready, input [31:0] s0_araddr, output s0_rvalid, input s0_rready, output [31:0] s0_rdata,
    input s1_arvalid, output s1_arready, input [31:0] s1_araddr, output s1_rvalid, input s1_rready, output [31:0] s1_rdata, input [3:0] mode, output done);
endmodule
module narrow (input aclk, input aresetn, output [15:0] m_araddr, output m_arvalid, input m_arready, input m_rvalid, output m_rready, input [31:0] m_rdata);
endmodule
module old (input aclk, input aresetn, input s_arvalid, output s_arready, input [31:0] s_araddr, input [3:0] s_arlen, output s_rvalid, input s_rready, output [31:0] s_rdata, output s_rlast);
endmodule
module source (input aclk, input aresetn, output m_tvalid, input m_tready, output [31:0] m_tdata, output [2:0] m_tuser);
endmodule
module sink (input aclk, input areset, input s_tvalid, input [31:0] s_tdata, input [2:0] s_tuser, input [3:0] s_tstrb);
endmodule
module pll (input clk_in, output clk);
endmodule
)";

static Composed compose(const std::string& text, const std::string& name = "sys.blocks", const std::string& sources = kLite) {
    static HdlIndex ix;
    ix = hdl_index({{"/p/rtl.v", sources}});
    ComposeAsk ask;
    ask.text = text, ask.file = name, ask.index = &ix, ask.made_in = "/p/sys_hdl";
    ask.read = [](const std::string& path) -> std::optional<std::string> {
        if (path == "map.rdl") return file(std::string(BLIT_AXI) + "/timer.rdl");
        if (path == "text.rdl") return "no map";
        return std::nullopt;
    };
    return axi_compose(ask);
}

static std::string all_of(const Composed& c) {
    std::string out;
    for (const ComposeFile& f : c.files) out += "==== " + f.name + "\n" + f.text;
    return out;
}

static const std::string kCpu = "block cpu\n  external\n  out m axil[32]\n";

static void wrong(const std::string& what, const std::string& text, const std::string& want) {
    const Composed c = compose(text);
    check(what, said(c.mistakes), want);
    if (!c.files.empty()) check(what + ": files", "made", "none");
}

static void mistakes() {
    // An overlap, in the ways there are; and slaves that no master has both of.
    const std::string two = kCpu + "block a\n  module slave\n  in s axil[32] at 0x4000_0000 64K\nblock b\n  module slave\n  in s axil[32] at 0x4000_8000 4K\nwire cpu.m -> a.s\n";
    wrong("an overlap", two + "wire cpu.m -> b.s\n", "9: b.s, 0x4000_8000 to 0x4000_8fff, overlaps a.s (line 6), 0x4000_0000 to 0x4000_ffff");
    const Composed apart = compose(two + "block dma\n  external\n  out m axil[32]\nwire dma.m -> b.s\n");
    check("the same addresses, a master each", said(apart.mistakes), "");
    has("two interconnects", all_of(apart), "sys_interconnect_2 u_interconnect_2");
    wrong("the same address", kCpu + "block a\n  module slave\n  in s axil[32] at 0 4K\nblock b\n  module slave\n  in s axil[32] at 0 4K\nwire cpu.m -> a.s\nwire cpu.m -> b.s\n",
          "9: b.s, 0x0000_0000 to 0x0000_0fff, overlaps a.s (line 6), 0x0000_0000 to 0x0000_0fff");
    auto one = [](const std::string& port, const std::string& module = "slave", const std::string& more = "") { return kCpu + "block a\n  module " + module + "\n  " + port + "\n" + more + "wire cpu.m -> a.s\n"; };
    wrong("a size", one("in s axil[32] at 0x1000 3K"), "6: a size is a power of two (4K, 64K, 1M): 3K");
    wrong("an address off its size", one("in s axil[32] at 0x1800 4K"), "6: an address is a multiple of its size: 0x0000_1800 is not one of 4K");
    wrong("no address", one("in s axil[32]"), "6: a.s has no address: in s axil[32] at 0x4000_0000 4K");
    wrong("a width", one("in s axil[64] at 0 4K"), "7: cpu.m and a.s: widths differ, 32 and 64 bits");
    wrong("a module's own width", one("in s axil at 0 4K", "wide"), "6: a.s has 64 bits of data, and cpu.m, on the same interconnect, 32");
    wrong("a module that is not there", one("in s axil[32] at 0 4K", "slaev"), "5: the project has no module slaev");
    wrong("a parameter it has not", one("in s axil[32] at 0 4K", "slave", "  param WIDTH 3\n"), "7: slave has no parameter WIDTH");
    wrong("two buses it might be", one("in s axil[32] at 0 4K", "two"), "6: two has no AXI slave named s: it has s0_*, s1_*");
    wrong("an input not said", kCpu + "block a\n  module two\n  in s0 axil[32] at 0 4K\n  in s1 axil[32] at 0x1000 4K\nwire cpu.m -> a.s0\nwire cpu.m -> a.s1\n",
          "4: two's input mode is not in the block: in mode bits[4]");
    wrong("a port it has not", one("in s axil[32] at 0 4K", "slave", "  out irq bits\n"),
          "7: slave has no port irq (clk, rst_n, s_awaddr, s_awvalid, s_awready, s_wdata, s_wvalid, s_wready, s_bvalid, s_bready, s_araddr, s_arvalid, s_arready, s_rdata, s_rvalid, s_rready)");
    wrong("a slave that is a master", "block a\n  module slave\n  out s axil[32]\nblock b\n  external\n  in s axil[32] at 0 4K\nwire a.s -> b.s\n", "3: slave's s_awvalid is an input: s is the slave there");
    wrong("an address past a master's", "block a\n  module narrow\n  out m axil[32]\nblock b\n  module slave\n  in s axil[32] at 0x4000_0000 4K\nwire a.m -> b.s\n", "6: a.m has 16 address bits, and does not reach b.s at 0x4000_0000");
    wrong("AXI3's bursts", "block cpu\n  external\n  out m axi4[32]\nblock a\n  module old\n  in s axi4[32] at 0 4K\nwire cpu.m -> a.s\n", "6: old takes bursts of 16 (AXI3's): it needs an AXI4 slave port");
    wrong("a slave a burst could leave", "block cpu\n  external\n  out m axi4[32]\nblock a\n  module slave\n  in s axil[32] at 0 1K\nwire cpu.m -> a.s\n", "6: a.s has less than 4K: with an AXI4 master or slave beside it, a burst could leave it");
    wrong("not AXI4", "block cpu\n  external\n  out m axi4[32]\nblock a\n  module slave\n  in s axi4[32] at 0 4K\nwire cpu.m -> a.s\n", "6: slave has no s_awlen: it may be axil, not axi4\n          6: slave has no s_wlast: it may be axil, not axi4\n          6: slave has no s_arlen: it may be axil, not axi4\n          6: slave has no s_rlast: it may be axil, not axi4");
    wrong("a clock made inside", "block pll\n  out clk clock\n  in clk_in clock\n", "2: pll.clk: a system's clock comes from outside it: make pll external");
    wrong("a stream to two", "block a\n  module source\n  out m axis[32]\nblock b\n  module sink\n  in s axis[32]\nblock c\n  module sink\n  in s axis[32]\nwire a.m -> b.s\nwire a.m -> c.s\n", "3: a.m is a stream, and goes to one block only");
    wrong("not wired", kCpu + "block a\n  module slave\n  in s axil[32] at 0 4K\n", "3: cpu.m is wired to no slave\n          6: a.s is wired to no master");
    wrong("nothing", "", "1: there are no blocks");
    wrong("a map that is not there", one("in s axil[32] at 0 4K", "slave", "  regs no.rdl\n"), "7: no register map no.rdl to read");
    wrong("a map too large", one("in s axil[32] at 0 4", "slave", "  regs map.rdl\n"), "7: map.rdl's load is at offset 0x0000_0004, past the 4 that a.s has");
    check("a system with a module's name", said(compose(one("in s axil[32] at 0 4K"), "slave.blocks").mistakes), "1: the project has a module slave already (/p/rtl.v): the system's would be named the same");
    check("a file whose name is no module's", said(compose(one("in s axil[32] at 0 4K"), "2nd try.blocks").mistakes).substr(0, 48), "1: the system's module is named for its file, an");
}

static void made() {
    const std::string text = kCpu + "block a \"First */ one\"\n  module slave\n  param AW 8\n  regs map.rdl\n  in s axil[32] at 0x1_0000_0000 4K\nblock b\n  module two\n  in s0 axil[32] at 0x2000 4K\n  in s1 axil[32] at 0x3000 4K\n  in mode bits[4]\n"
                             "wire cpu.m -> a.s\nwire cpu.m -> b.s0\nwire cpu.m -> b.s1\n";
    const Composed c = compose(text);
    check("made", said(c.mistakes), "");
    check("what goes nowhere is said", said(c.notes), "9: two's output done is not in the block, and goes nowhere");
    const std::string v = all_of(c);
    has("the address cut to the module's", v, "(s_awaddr[7:0])");
    has("a parameter", v, "slave #(.AW(8)) u_a (");
    has("33 address bits", v, ".AW(33)");
    has("a port not wired is the system's", v, "input  wire [3:0]  b_mode");
    has("a way a slave has not", v, ".WRITES({1'b1, 1'b0, 1'b0})");
    has("an answer it leaves out", v, "assign s_bresp = 2'd0;");
    has("a wide address in C", v, "#define A_BASE                                   0x100000000ull\n#define A_SIZE                                   0x1000u\n#define A_CTRL_OFFSET                            0x0u\n#define A_CTRL_RESET                             0x10u");
    has("a field", v, "#define A_CTRL_MODE_SHIFT                        4u\n#define A_CTRL_MODE_MASK                         0x30u");
    has("a comment's end in a label", v, "/* First * / one */");
    has("two slaves of a block", v, "#define B_S1_BASE                                0x3000u");
    // Made again with its own modules in the project's index, by another title: the same.
    const Composed again = compose(text);
    check("the same each time", all_of(again), v);
    const auto sealed = [](std::string_view made) { return file_seal_origin(file_sealed(made)) == FileOrigin::kOurs; };
    check("blit's own", sealed(c.files[0].text) && sealed(c.files[2].text) && sealed(compose_list(c, "sys.blocks", {}, {}, {})) && !sealed(kLite) ? "yes" : "no", "yes");
    check("the list", compose_list(c, "sys.blocks", {"../inc"}, {"X=1"}, {"../rtl.v"}).substr(153), "+define+X=1\n+incdir+../inc\n../rtl.v\nsys.v\nsys_axi.v\n");
    // Streams alone: no interconnect, and no header.
    const Composed s = compose("block a\n  module source\n  out m axis[32]\nblock b\n  module sink\n  in s axis[32]\nwire a.m -> b.s\n");
    check("streams", said(s.mistakes) + std::to_string(s.files.size()), "1");
    has("a reset of the other level", all_of(s), ".areset   (~aresetn)");
    has("tuser", all_of(s), "wire [2:0] a_m_tuser");
    has("ready where the sink has none", all_of(s), "assign s_tready = {1{1'b1}};");
}

int main(int argc, char** argv) {
    if (argc > 4 && std::string(argv[1]) == "write") {
        std::vector<std::pair<std::string, std::string>> sources;
        for (int k = 4; k < argc; ++k) sources.emplace_back(argv[k], file(argv[k]));
        const HdlIndex ix = hdl_index(sources);
        const std::string text = file(argv[3]), path = argv[3], dir = path.substr(0, path.rfind('/') + 1);
        ComposeAsk ask;
        ask.text = text, ask.file = path, ask.index = &ix;
        ask.read = [&](const std::string& f) { return std::optional<std::string>(file(dir + f)); };
        const Composed c = axi_compose(ask);
        for (const ComposeNote& n : c.mistakes) std::printf("%u: %s\n", n.line, n.text.c_str());
        for (const ComposeFile& f : c.files) std::ofstream(std::filesystem::path(argv[2]) / f.name, std::ios::binary) << f.text;
        return c.mistakes.empty() ? 0 : 1;
    }
    mistakes();
    made();
    if (!failed) std::printf("axicompose: ok\n");
    return failed ? 1 : 0;
}
