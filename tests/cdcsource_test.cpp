// Clock-domain and reset crossings read from the sources (cdcsource.hpp),
// each kind with a good and a bad example in SystemVerilog and in VHDL; the
// waivers (cdcwaive.hpp); each signal's width (rtlwidth.hpp) and domain.
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cdcsource.hpp"
#include "cdcwaive.hpp"
#include "rtlwidth.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

using Files = std::vector<std::pair<std::string, std::string>>;

static CdcSources read(const Files& files) {
    const HdlIndex ix = hdl_index(files);
    std::vector<CdcSourceFile> all;
    for (const auto& [path, text] : files) all.push_back({path, std::make_shared<const RtlFile>(vhdl_source_name(path) ? rtl_read_vhdl(text, &ix) : rtl_read_verilog(text))});
    return cdc_sources(ix, all);
}

// Each thing found: line, what crosses, why; a problem's after a !.
static std::string flat(const CdcSources& s) {
    std::string out;
    for (const CdcFound& f : s.found)
        out += (out.empty() ? "" : " | ") + std::string(f.flagged ? "!" : "") + std::to_string(f.at.line) + " " + (f.reset ? "reset " + f.from + " in " + f.to : f.from + " -> " + f.to) + ": " + f.what;
    return out;
}

// A module of two clocks, its body from line 2.
static std::string sv(const std::string& body) {
    return flat(read({{"a.sv", "module m #(parameter W = 4) (input clk_a, clk_b, rst_n, rst2_n, input a, input [3:0] d, output logic q, output logic [3:0] v);\n" + body + "endmodule\n"}}));
}

// The same of an entity; its architecture's declarations from line 6, its statements after them.
static std::string vhdl(const std::string& decl, const std::string& body) {
    return flat(read({{"a.vhd", "library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;\n"
                                "entity m is port (clk_a, clk_b, rst_n, rst2_n, a : in std_logic; d : in std_logic_vector(3 downto 0);\n"
                                "  q : out std_logic; v : out std_logic_vector(3 downto 0)); end entity;\n"
                                "architecture rtl of m is\n"
                                "\n" + decl + "begin\n" + body + "end architecture;\n"}}));
}

static const std::string kA = "logic a1; always_ff @(posedge clk_a) a1 <= a;\n";                    // line 2
static const std::string kD = "logic [3:0] d1; always_ff @(posedge clk_a) d1 <= d;\n";
static const std::string kVa = "process (clk_a) begin if rising_edge(clk_a) then a1 <= a; d1 <= d; end if; end process;\n";
static const std::string kVs = "signal a1, s1, s2 : std_logic; signal s : std_logic_vector(1 downto 0); signal d1, g1, g2 : std_logic_vector(3 downto 0);\n";

static void bits() {
    check("sv: one flip-flop", sv(kA + "always_ff @(posedge clk_b) q <= a1;\n"), "!3 m.a1 -> m.q: one flip-flop, and no second");
    check("sv: two in a row", sv(kA + "logic s1;\nalways_ff @(posedge clk_b) begin s1 <= a1; q <= s1; end\n"), "4 m.a1 -> m.s1: 2 flip-flops in a row");
    check("sv: two in a row, reset, in a join", sv(kA + "logic s1;\nalways_ff @(posedge clk_b or negedge rst_n) if (!rst_n) {q, s1} <= '0; else {q, s1} <= {s1, a1};\n"), "4 m.a1 -> m.s1: 2 flip-flops in a row");
    check("sv: a shift register", sv(kA + "logic [2:0] s;\nalways_ff @(posedge clk_b) s <= {s[1:0], a1};\nassign q = s[2];\n"), "4 m.a1 -> m.s: 3 flip-flops in a row");
    check("sv: one shifted the other way", sv(kA + "logic [1:0] s;\nalways_ff @(posedge clk_b) s <= {a1, s[1]};\nassign q = s[0];\n"), "4 m.a1 -> m.s: 2 flip-flops in a row");
    check("sv: a loop's", sv(kA + "logic [W-1:0] s;\nalways_ff @(posedge clk_b) begin s[0] <= a1;\n for (int i = 1; i < W; i++) s[i] <= s[i-1]; end\nassign q = s[W-1];\n"), "4 m.a1 -> m.s: 2 flip-flops in a row");
    check("sv: an edge found after the second", sv(kA + "logic s1, s2, s3;\nalways_ff @(posedge clk_b) begin s1 <= a1; s2 <= s1; s3 <= s2; q <= s2 & ~s3; end\n"), "4 m.a1 -> m.s1: 2 flip-flops in a row");
    check("sv: the first flip-flop read too soon", sv(kA + "logic s1, s2;\nalways_ff @(posedge clk_b) begin s1 <= a1; s2 <= s1; q <= s1 & ~s2; end\n"), "!4 m.a1 -> m.s1: the first flip-flop is read by m.q too");
    check("sv: the first of a shift register read too soon", sv(kA + "logic [1:0] s;\nalways_ff @(posedge clk_b) begin s <= {s[0], a1}; q <= s[0] & ~s[1]; end\n"), "!4 m.a1 -> m.s: the first flip-flop is read by m.q too");
    check("sv: logic before the first", sv(kA + kD + "logic s1;\nalways_ff @(posedge clk_b) begin s1 <= a1 & d1[0]; q <= s1; end\n"),
          "!5 m.a1 -> m.s1: logic before the first flip-flop | !5 m.d1 -> m.s1: logic before the first flip-flop");
    check("sv: an inverse is no logic", sv(kA + "logic s1; wire n = ~a1;\nalways_ff @(posedge clk_b) begin s1 <= n; q <= s1; end\n"), "4 m.a1 -> m.s1: 2 flip-flops in a row");
    check("sv: through a combinational block", sv(kA + "logic n;\nalways_comb if (d[0]) n = a1; else n = 1'b0;\nalways_ff @(posedge clk_b) q <= n;\n"), "!5 m.a1 -> m.q: no synchronizer");
    check("sv: it decides", sv(kA + "always_ff @(posedge clk_b) if (a1) q <= d[0];\n"), "!3 m.a1 -> m.q: it decides what the register does, with no synchronizer");
    check("sv: one clock", sv(kA + "always_ff @(posedge clk_a) q <= a1;\nalways_ff @(negedge clk_a) v <= {4{a1}};\n"), "");
    check("sv: an input's clock is not known", sv("always_ff @(posedge clk_b) q <= a;\n"), "");

    check("vhdl: one flip-flop", vhdl(kVs, kVa + "process (clk_b) begin if rising_edge(clk_b) then q <= a1; end if; end process;\n"), "!9 m.a1 -> m.q: one flip-flop, and no second");
    check("vhdl: two in a row", vhdl(kVs, kVa + "process (clk_b) begin if rising_edge(clk_b) then s1 <= a1; q <= s1; end if; end process;\n"), "9 m.a1 -> m.s1: 2 flip-flops in a row");
    check("vhdl: a shift register", vhdl(kVs, kVa + "process (clk_b, rst_n) begin if rst_n = '0' then s <= \"00\"; elsif rising_edge(clk_b) then s <= s(0) & a1; end if; end process;\nq <= s(1);\n"),
          "9 m.a1 -> m.s: 2 flip-flops in a row");
    check("vhdl: the first read too soon", vhdl(kVs, kVa + "process (clk_b) begin if rising_edge(clk_b) then s <= s(0) & a1; end if; end process;\nq <= s(0);\n"), "!9 m.a1 -> m.s: the first flip-flop is read by m.q too");
    check("vhdl: it decides", vhdl(kVs, kVa + "process (clk_b) begin if rising_edge(clk_b) and a1 = '1' then q <= d(0); end if; end process;\n"), "!9 m.a1 -> m.q: it decides what the register does, with no synchronizer");
    check("vhdl: one clock", vhdl(kVs, kVa + "process (clk_a) begin if falling_edge(clk_a) then q <= a1; end if; end process;\n"), "");
}

static void buses() {
    const std::string two = "logic [3:0] s1;\nalways_ff @(posedge clk_b) begin s1 <= ";
    check("sv: a bus a bit at a time", sv(kD + two + "d1; v <= s1; end\n"), "!4 m.d1 -> m.s1: a bus through 2 flip-flops in a row, its bits free to arrive on different cycles");
    check("sv: Gray-coded by name", sv("logic [3:0] d_gray; always_ff @(posedge clk_a) d_gray <= d;\n" + two + "d_gray; v <= s1; end\n"), "4 m.d_gray -> m.s1: 2 flip-flops in a row, Gray-coded");
    check("sv: Gray-coded as it is made", sv("logic [3:0] n, p; always_ff @(posedge clk_a) begin n <= n + 1; p <= n ^ (n >> 1); end\n" + two + "p; v <= s1; end\n"), "4 m.p -> m.s1: 2 flip-flops in a row, Gray-coded");
    check("sv: and through a wire", sv("logic [3:0] n, p; wire [3:0] g = (n >> 1) ^ n; always_ff @(posedge clk_a) begin n <= n + 1; p <= g; end\n" + two + "p; v <= s1; end\n"), "4 m.p -> m.s1: 2 flip-flops in a row, Gray-coded");
    check("sv: a bus of one bit", sv("logic [W-4:0] x; always_ff @(posedge clk_a) x <= a;\nlogic [W-4:0] s1;\nalways_ff @(posedge clk_b) begin s1 <= x; q <= s1; end\n"), "4 m.x -> m.s1: 2 flip-flops in a row");
    const std::string sync = kA + kD + "logic [1:0] s;\nalways_ff @(posedge clk_b) s <= {s[0], a1};\n";
    check("sv: under a synchronized enable", sv(sync + "always_ff @(posedge clk_b) if (s[1]) v <= d1;\n"),
          "5 m.a1 -> m.s: 2 flip-flops in a row | 6 m.d1 -> m.v: taken in under an enable synchronized from clk_a");
    check("sv: chosen by one", sv(sync + "always_ff @(posedge clk_b) v <= s[1] ? d1 : v;\n"),
          "5 m.a1 -> m.s: 2 flip-flops in a row | 6 m.d1 -> m.v: taken in under an enable synchronized from clk_a");
    check("sv: under a pulse made of one", sv(sync + "logic was, go;\nalways_ff @(posedge clk_b) begin was <= s[1]; go <= s[1] ^ was; if (go) v <= d1; end\n"),
          "5 m.a1 -> m.s: 2 flip-flops in a row | 7 m.d1 -> m.v: taken in under an enable synchronized from clk_a");
    check("sv: under an enable of its own clock", sv(sync + "logic go;\nalways_ff @(posedge clk_b) begin go <= a; if (go) v <= d1; end\n"),
          "!7 m.d1 -> m.v: one flip-flop, and no second | 5 m.a1 -> m.s: 2 flip-flops in a row");
    const std::string mem = "logic [3:0] mem [0:15]; logic [3:0] wp, rp;\nalways_ff @(posedge clk_a) begin wp <= wp + 1; mem[wp] <= d; end\nalways_ff @(posedge clk_b) begin rp <= rp + 1; v <= mem[rp]; end\n";
    check("sv: a memory of two clocks", sv(mem), "!4 m.mem -> m.v: a memory of two clocks, and nothing synchronized says what is written");
    check("sv: a FIFO's", sv(mem + "logic [3:0] g, g1, g2;\nalways_ff @(posedge clk_a) g <= wp ^ (wp >> 1);\nalways_ff @(posedge clk_b) begin g1 <= g; g2 <= g1; end\n"),
          "4 m.mem -> m.v: a memory of two clocks, with something synchronized from clk_a to say what is written | 7 m.g -> m.g1: 2 flip-flops in a row, Gray-coded");

    check("vhdl: a bus a bit at a time", vhdl(kVs, kVa + "process (clk_b) begin if rising_edge(clk_b) then g1 <= d1; g2 <= g1; end if; end process;\n"),
          "!9 m.d1 -> m.g1: a bus through 2 flip-flops in a row, its bits free to arrive on different cycles");
    check("vhdl: Gray-coded as it is made", vhdl(kVs + "signal p : std_logic_vector(3 downto 0);\n", kVa + "process (clk_a) begin if rising_edge(clk_a) then p <= d1 xor ('0' & d1(3 downto 1)); end if; end process;\n"
                                                                                                       "process (clk_b) begin if rising_edge(clk_b) then g1 <= p; g2 <= g1; end if; end process;\n"),
          "11 m.p -> m.g1: 2 flip-flops in a row, Gray-coded");
    check("vhdl: under a synchronized enable", vhdl(kVs, kVa + "process (clk_b) begin if rising_edge(clk_b) then s <= s(0) & a1; if s(1) = '1' then v <= d1; end if; end if; end process;\n"),
          "9 m.a1 -> m.s: 2 flip-flops in a row | 9 m.d1 -> m.v: taken in under an enable synchronized from clk_a");
    check("vhdl: a memory of two clocks", vhdl("type mem_t is array (0 to 15) of std_logic_vector(3 downto 0); signal mem : mem_t; signal wp, rp : unsigned(3 downto 0);\n",
                                               "process (clk_a) begin if rising_edge(clk_a) then wp <= wp + 1; mem(to_integer(wp)) <= d; end if; end process;\n"
                                               "process (clk_b) begin if rising_edge(clk_b) then rp <= rp + 1; v <= mem(to_integer(rp)); end if; end process;\n"),
          "!9 m.mem -> m.v: a memory of two clocks, and nothing synchronized says what is written");
}

static void clocks() {
    check("sv: divided", sv(kA + "logic half;\nalways_ff @(posedge clk_a) half <= ~half;\nalways_ff @(posedge half) q <= a1;\n"), "");
    check("sv: gated, inverted, renamed", sv(kA + "wire g = clk_a & a; wire n = ~clk_a;\nalways_ff @(posedge g) q <= a1;\nalways_ff @(posedge n) v <= {4{a1}};\n"), "");
    check("sv: chosen from two", sv(kA + "wire g = d[0] ? clk_a : clk_b;\nalways_ff @(posedge g) q <= a1;\n"), "");
    check("sv: from one PLL", sv("wire c1, c2; pll u(.in(clk_a), .o1(c1), .o2(c2));\nlogic x; always_ff @(posedge c1) x <= a;\nalways_ff @(posedge c2) q <= x;\n"), "");
    check("sv: from two", sv("wire c1, c2; pll u1(.in(clk_a), .o(c1)); pll u2(.in(clk_b), .o(c2));\nlogic x; always_ff @(posedge c1) x <= a;\nalways_ff @(posedge c2) q <= x;\n"), "!4 m.x -> m.q: one flip-flop, and no second");
    check("sv: into a module with no source", sv(kA + "logic s1; always_ff @(posedge clk_b) s1 <= a1;\nFDRE u(.C(clk_b), .D(s1), .Q(q));\n"), "");

    // Through the hierarchy: a module's clock is the one its instance is given.
    const std::string sync = "module sync(input clk, d, output logic q);\nlogic m;\nalways_ff @(posedge clk) begin m <= d; q <= m; end\nendmodule\n";
    const std::string reg = "module r(input clk, d, output logic q);\nalways_ff @(posedge clk) q <= d;\nendmodule\n";
    const std::string top = "module top(input clk_a, clk_b, a, output q);\nwire x, y;\nr u1(.clk(clk_a), .d(a), .q(x));\n";
    check("sv: a synchronizer in a module", flat(read({{"s.sv", sync}, {"r.sv", reg}, {"t.sv", top + "sync u2(.clk(clk_b), .d(x), .q(y));\nr u3(clk_b, y, q);\nendmodule\n"}})), "3 r.q -> sync.m: 3 flip-flops in a row");  // (u3 is one more)
    check("sv: none", flat(read({{"r.sv", reg}, {"t.sv", top + "r u3(.clk(clk_b), .d(x), .*);\nendmodule\n"}})), "!2 r.q -> r.q: one flip-flop, and no second");
    check("sv: an expression given to a port", flat(read({{"r.sv", reg}, {"t.sv", top + "r u3(.clk(clk_b), .d(x & a), .q(q));\nendmodule\n"}})), "!2 r.q -> r.q: no synchronizer");
    check("sv: a testbench's own logic", flat(read({{"r.sv", reg}, {"t.sv", "module tb;\nlogic clk_a, clk_b, a, x, y;\nalways #5 clk_a = ~clk_a;\nr u1(clk_a, a, x);\nalways @(posedge clk_b) y <= x;\nendmodule\n"}})), "");
    check("mixed: a VHDL register read in SystemVerilog",
          flat(read({{"r.vhd", "library ieee; use ieee.std_logic_1164.all;\nentity r is port (Clk, D : in std_logic; Q : out std_logic); end entity;\narchitecture a of r is begin\nprocess (Clk) begin if rising_edge(Clk) then Q <= D; end if; end process;\nend architecture;\n"},
                     {"t.sv", top + "logic z; assign q = z;\nalways_ff @(posedge clk_b) z <= x;\nendmodule\n"}})),
          "!5 r.q -> top.z: one flip-flop, and no second");
    check("vhdl: a synchronizer in an entity",
          flat(read({{"s.vhd", "library ieee; use ieee.std_logic_1164.all;\nentity sync is port (clk, d : in std_logic; q : out std_logic); end entity;\narchitecture a of sync is signal m, n : std_logic; begin\nprocess (clk) begin if rising_edge(clk) then m <= d; n <= m; end if; end process;\nq <= n;\nend architecture;\n"},
                     {"t.vhd", "library ieee; use ieee.std_logic_1164.all;\nentity top is port (clk_a, clk_b, a : in std_logic; q : out std_logic); end entity;\narchitecture a of top is signal x : std_logic; begin\nprocess (clk_a) begin if rising_edge(clk_a) then x <= a; end if; end process;\n"
                               "u : entity work.sync port map (clk => clk_b, d => x, q => q);\nend architecture;\n"}})),
          "4 top.x -> sync.m: 2 flip-flops in a row");
}

static void resets() {
    const std::string on_a = "logic x; always_ff @(posedge clk_a or negedge rst_n) if (!rst_n) x <= 0; else x <= a;\n";
    check("sv: one input into one clock", sv(on_a), "");
    check("sv: into two", sv(on_a + "always_ff @(posedge clk_b or negedge rst_n) if (!rst_n) q <= 0; else q <= a;\n"),
          "!2 reset m.rst_n in clk_a: let go into clk_a with no reset synchronizer | !3 reset m.rst_n in clk_b: let go into clk_b with no reset synchronizer");
    check("sv: said where the reset is tested", sv("logic p; always_ff @(posedge clk_a\n or negedge rst_n)\n if (!rst_n) p <= 0;\n else p <= a;\nalways_ff @(posedge clk_b\n or negedge rst_n)\n if (!rst_n) q <= 0;\n else q <= a;\n"),
          "!4 reset m.rst_n in clk_a: let go into clk_a with no reset synchronizer | !8 reset m.rst_n in clk_b: let go into clk_b with no reset synchronizer");
    const std::string sync = "logic [1:0] r;\nalways_ff @(posedge clk_b or negedge rst_n) if (!rst_n) r <= 0; else r <= {r[0], 1'b1};\n";
    check("sv: with a reset synchronizer", sv(on_a + sync + "always_ff @(posedge clk_b or negedge r[1]) if (!r[1]) q <= 0; else q <= a;\n"), "");
    check("sv: let go on another clock", sv(sync + "always_ff @(posedge clk_a or negedge r[1]) if (!r[1]) q <= 0; else q <= a;\n"), "!4 reset m.r[1] in clk_a: let go on clk_b");
    const std::string soft = "logic soft; always_ff @(posedge clk_a or negedge rst_n) if (!rst_n) soft <= 0; else soft <= d[0];\nlogic x; always_ff @(posedge clk_a or negedge soft) if (!soft) x <= 0; else x <= a;\n";
    check("sv: fed from one another reset clears", sv(soft + "always_ff @(posedge clk_a or negedge rst_n) if (!rst_n) q <= 0; else q <= x;\n"), "!4 m.x -> m.q: reset by soft, which does not reset it");
    check("sv: both by it", sv(soft + "always_ff @(posedge clk_a or negedge soft) if (!soft) q <= 0; else q <= x;\n"), "");
    check("sv: reset by more", sv(on_a + "wire both = rst_n & rst2_n;\nalways_ff @(posedge clk_a or negedge both) if (!both) q <= 0; else q <= x;\n"), "");
    check("sv: two inputs", sv(on_a + "always_ff @(posedge clk_a or negedge rst2_n) if (!rst2_n) q <= 0; else q <= x;\n"), "!3 m.x -> m.q: reset by rst_n, which does not reset it");
    check("sv: a register with no reset", sv(on_a + "always_ff @(posedge clk_a) q <= x;\n"), "");

    const std::string v = "signal x : std_logic; signal r : std_logic_vector(1 downto 0);\n";
    const std::string von_a = "process (clk_a, rst_n) begin if rst_n = '0' then x <= '0'; elsif rising_edge(clk_a) then x <= a; end if; end process;\n";
    check("vhdl: into two clocks", vhdl(v, von_a + "process (clk_b, rst_n) begin if rst_n = '0' then q <= '0'; elsif rising_edge(clk_b) then q <= a; end if; end process;\n"),
          "!8 reset m.rst_n in clk_a: let go into clk_a with no reset synchronizer | !9 reset m.rst_n in clk_b: let go into clk_b with no reset synchronizer");
    check("vhdl: with a reset synchronizer", vhdl(v, von_a + "process (clk_b, rst_n) begin if rst_n = '0' then r <= \"00\"; elsif rising_edge(clk_b) then r <= r(0) & '1'; end if; end process;\n"
                                                             "process (clk_b, r) begin if r(1) = '0' then q <= '0'; elsif rising_edge(clk_b) then q <= a; end if; end process;\n"), "");
}

// Each signal's width and domain, of a module's.
static std::string shown(const CdcSources& s, const std::string& module) {
    std::string out;
    const auto m = s.signals.find(module);
    if (m == s.signals.end()) return "none";
    for (const auto& [n, x] : m->second) out += (out.empty() ? "" : " | ") + n + ": " + x.width + (x.width.empty() || x.domain.empty() ? "" : ", ") + x.domain;
    return out;
}

static void signals() {
    const CdcSources s = read({{"a.sv", "package p; typedef enum logic [1:0] {A, B} st_t; typedef struct packed { logic [3:0] x; st_t y; } two_t; endpackage\n"
                                        "module leaf #(parameter W = 4) (input ck, rn, input [W-1:0] d, output logic [W-1:0] q);\n"
                                        "always_ff @(posedge ck or negedge rn) if (!rn) q <= 0; else q <= d;\nendmodule\n"
                                        "module top #(parameter N = 2, localparam M = N * 4) (input clk_a, clk_b, rst_n, input [M-1:0] d, output [M-1:0] q);\n"
                                        "logic [M-1:0] x, both; logic [7:0] mem [0:N-1]; p::st_t st; p::two_t two; int n;\nassign both = x ^ q;\n"
                                        "always_ff @(posedge clk_a) begin st <= p::A; mem[0] <= d; end\n"
                                        "leaf #(.W(M)) u1(clk_a, rst_n, d, x);\nleaf #(.W(M)) u2(clk_b, rst_n, x, q);\nendmodule\n"}});
    check("sv: widths and domains", shown(s, "top"),
          "both: 8 bits, clk_a + clk_b | clk_a: 1 bit, clock | clk_b: 1 bit, clock | d: 8 bits | mem: 2 \xC3\x97 8 bits, clk_a | n: 32 bits | q: 8 bits, clk_b | rst_n: 1 bit, async reset | st: 2 bits, clk_a | two: 6 bits | x: 8 bits, clk_a");
    check("sv: a module's of two instances", shown(s, "leaf"), "ck: 1 bit, clock clk_a or clock clk_b | d: 8 bits, clk_a | q: 8 bits, clk_a or clk_b | rn: 1 bit, async reset");
    check("sv: a macro's width is not known", shown(read({{"a.sv", "module m(input [`W-1:0] a, input [2*`W-1:0] b, input [`W:0] c, input [3:0] d); endmodule\n"}}), "m"), "d: 4 bits");
    check("the clocks", s.clocks.size() == 2 ? s.clocks[0] + " " + s.clocks[1] : "", "clk_a clk_b");
    const CdcSources v = read({{"a.vhd", "library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;\n"
                                         "entity e is generic (W : integer := 8); port (Clk : in std_logic; D : in unsigned(W - 1 downto 0); Q : out std_logic); end entity;\n"
                                         "architecture a of e is\ntype mem_t is array (0 to 3) of std_logic_vector(W-1 downto 0);\ntype pair is record a, b : std_logic; c : unsigned(2 downto 0); end record;\n"
                                         "signal m : mem_t; signal p : pair; signal r, s : unsigned(D'range); signal n : unsigned(W/2 downto 1);\nbegin\n"
                                         "process (Clk) begin if rising_edge(Clk) then n <= D(4 downto 1); Q <= n(1); end if; end process;\nend architecture;\n"}});
    check("vhdl: widths and domains", shown(v, "e"), "clk: 1 bit, clock | d: 8 bits | m: 4 \xC3\x97 8 bits | n: 4 bits, clk | p: 5 bits | q: 1 bit, clk");
}

static void waivers() {
    const CdcWaivers w = cdc_waivers("# accepted\ncrossing cfg.mode -> f.*: written before clk_b runs\r\n\nreset top.rst_n in clk_b: the board's: in step\ncrossing a.b -> c.d\nwhat\ncrossing a.b: c\nreset a.b in c:  \n");
    auto why = [&](const CdcWaiver* x) { return x ? std::to_string(x->line) + " " + x->reason : "none"; };
    check("waivers: a crossing's, by a pattern", why(w.find(false, "cfg.mode", "f.mode_b")), "2 written before clk_b runs");
    check("waivers: not another", why(w.find(false, "cfg.mode2", "f.mode_b")), "none");
    check("waivers: a reset's, a colon in its reason", why(w.find(true, "top.rst_n", "clk_b")), "4 the board's: in step");
    check("waivers: a reset's is no crossing's", why(w.find(false, "top.rst_n", "clk_b")), "none");
    std::string wrong;
    for (const auto& [line, what] : w.wrong) wrong += (wrong.empty() ? "" : " | ") + std::to_string(line) + " " + what.substr(0, what.find(','));
    check("waivers: with no reason, and none", wrong, "5 This waiver has no reason | 6 Not a waiver: \"crossing FROM -> TO: reason\" or \"reset NAME in CLOCK: reason\" | 7 A crossing's waiver is \"crossing FROM -> TO: reason\" | 8 This waiver has no reason");
    const std::string one = cdc_waiver_added("", {false, "a.x", "b.y", "static\nafter boot", 0});
    check("waivers: the first added", one.substr(one.rfind("\n", one.size() - 2) + 1), "crossing a.x -> b.y: static after boot\n");
    const std::string two = cdc_waiver_added(one, {true, "a.r", "u_pll.clk", "slow", 0});
    check("waivers: read back", why(cdc_waivers(two).find(true, "a.r", "u_pll.clk")) + ", " + std::to_string(cdc_waivers(two).list.size()) + ", " + std::to_string(cdc_waivers(two).wrong.size()), "5 slow, 2, 0");
}

// A module's inputs as a top's: what each has bits of, by its parameters' defaults.
static void port_bits() {
    const HdlIndex ix = hdl_index({{"/p/m.sv", R"(module m #(parameter int W = 8, parameter D = 1 << 4, localparam A = $clog2(D)) (
  input logic clk, input logic [W-1:0] data, input wire [A-1:0] addr, input logic [3:0][W-1:0] many,
  input logic [31:0] fixed, input state_t st, input logic [K-1:0] unknown, input logic list [0:3], output logic q);
endmodule)"}});
    std::string got;
    for (const HdlPort& p : ix.modules.at("m").ports)
        if (const auto n = hdl_port_bits(ix.modules.at("m"), p)) got += p.name + " " + std::to_string(*n) + ", ";
        else got += p.name + " ?, ";
    check("ports' bits", got, "clk 1, data 8, addr 4, many 32, fixed 32, st ?, unknown ?, list ?, q 1, ");
    const HdlIndex loop = hdl_index({{"/p/l.sv", "module l #(parameter A = B, parameter B = A) (input logic [A:0] x);\nendmodule\n"}});
    check("two that name each other", hdl_port_bits(loop.modules.at("l"), loop.modules.at("l").ports.at(0)) ? "known" : "?", "?");
}

int main() {
    port_bits();
    bits();
    buses();
    clocks();
    resets();
    signals();
    waivers();
    if (!failed) std::printf("cdcsource: all passed\n");
    return failed != 0;
}
