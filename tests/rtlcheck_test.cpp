// blit's checks of a design's logic (rtlcheck.hpp): each with a good and a
// bad example in SystemVerilog and in VHDL, through both readers
// (rtlverilog.cpp, rtlvhdl.cpp).
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "rtlcheck.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// Each problem as line:col message, up to the : or the comma that ends what is wrong.
static std::string flat(const std::vector<HdlCheck>& v) {
    std::string out;
    for (const HdlCheck& c : v) out += (out.empty() ? "" : " | ") + std::to_string(c.line) + ":" + std::to_string(c.col) + " " + c.message.substr(0, c.message.find(", "));
    return out;
}

// A module of the ports every example uses, its body from line 2.
static std::string sv(const std::string& body) {
    return flat(rtl_checks("a.sv", "module m(input clk, clk_b, rst, rst_n, en, sel, a, b, input [3:0] d, output logic q, r, output logic [3:0] v);\n" + body + "endmodule\n"));
}

// The same of an entity; the architecture's declarations from line 6, its statements after them.
static std::string vhdl(const std::string& decl, const std::string& body) {
    return flat(rtl_checks("a.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                                    "entity m is port (clk, clk_b, rst, rst_n, en, sel, a, b : in std_logic; d : in std_logic_vector(3 downto 0);\n"
                                    "  q, r : out std_logic; v : out std_logic_vector(3 downto 0)); end entity;\n"
                                    "architecture rtl of m is\n"
                                    "  type state_t is (IDLE, RUN); constant LIMIT : integer := 9;\n" + decl + "begin\n" + body + "end architecture;\n"));
}

static void sensitivity() {
    check("sv: a signal left out", sv("always @(a) q = a & b;\n"), "2:1 Sensitivity list leaves out b");
    check("sv: every one listed", sv("always @(a or b) q = a & b;\n"), "");
    check("sv: with commas, a vector's part by its name", sv("always @(a, d) q = a & d[2];\n"), "");
    check("sv: always @*, @(*), always_comb", sv("always @* q = a & b;\nalways @(*) r = a;\nalways_comb v = d;\n"), "");
    check("sv: conditions, choices and indexes are read too", sv("always @(a) begin\n case (sel) 1'b0: q = a; default: q = b; endcase\n if (en) v[d[1:0]] = 1'b1; else v = '0;\nend\n"),
          "2:1 Sensitivity list leaves out sel");
    check("sv: a variable of its own", sv("logic t;\nalways @(a or b) begin t = a; q = t & b; end\n"), "");
    check("sv: a parameter and a function are not signals", sv("localparam P = 1;\nfunction f(input x); f = x ^ en; endfunction\nalways @(a) q = f(a) ^ P;\n"), "");
    check("sv: a call's argument is read", sv("function f(input x); f = x; endfunction\nalways @(a) q = f(b) ^ a;\n"), "3:1 Sensitivity list leaves out b");
    check("sv: a loop's variable", sv("integer i;\nalways @(d) for (i = 0; i < 4; i = i + 1) v[i] = d[3 - i];\n"), "");
    check("sv: a testbench's block", sv("reg x;\nalways @(a) begin #5 x = b; end\nalways @(a) $display(\"%b\", b);\n"), "");
    check("sv: a level among edges", sv("always @(posedge clk or rst) if (rst) q <= 1'b0; else q <= a;\n"), "2:25 Sensitivity list: rst has no edge");
    check("sv: a field, listed by its struct", sv("typedef struct packed { logic x, y; } p_t;\np_t p;\nassign p = 2'b00;\nalways @(p) q = p.x;\nalways @(p.x) r = p.y;\n"),
          "6:1 Sensitivity list leaves out p.y");
    check("sv: `ifdef's other arm is not read", sv("`ifdef SIM\nalways @(a) q = a & b;\n`else\nalways @(a or b) q = a & b;\n`endif\n"), "3:1 Sensitivity list leaves out b");

    check("vhdl: a signal left out", vhdl("", "process (a) begin q <= a and b; end process;\n"), "7:1 Sensitivity list leaves out b");
    check("vhdl: every one listed, in any case", vhdl("", "process (A, b) is begin q <= a and B; end process;\n"), "");
    check("vhdl: process (all)", vhdl("", "process (all) begin q <= a and b; end process;\n"), "");
    check("vhdl: a case's selector and choices", vhdl("signal s : state_t;\n", "p : process (a) begin case s is when IDLE => q <= a; when others => q <= '0'; end case; end process p;\n"),
          "8:5 Sensitivity list leaves out s");
    check("vhdl: variables, attributes, constants", vhdl("", "process (d) variable t : std_logic; begin t := '0'; for i in d'range loop t := t xor d(i); end loop;\n if LIMIT = 9 then q <= t; else q <= '0'; end if; end process;\n"), "");
    check("vhdl: its own signal is not at once", vhdl("signal t : std_logic;\n", "process (a, b) begin t <= a; q <= t and b; end process;\n"), "8:1 Sensitivity list leaves out t");
    check("vhdl: a clocked process lists its clock alone", vhdl("", "process (clk) begin if rising_edge(clk) then if en = '1' then q <= a; end if; end if; end process;\n"), "");
    check("vhdl: an asynchronous reset left out", vhdl("", "process (clk) begin if rst = '1' then q <= '0'; elsif rising_edge(clk) then q <= a; end if; end process;\n"),
          "7:1 Sensitivity list leaves out rst");
    check("vhdl: a clock left out", vhdl("", "process (rst) begin if rst = '1' then q <= '0'; elsif clk'event and clk = '1' then q <= a; end if; end process;\n"),
          "7:1 Sensitivity list leaves out clk");
    check("vhdl: a testbench's process", vhdl("", "process begin q <= a; wait for 10 ns; q <= b; wait; end process;\n"), "");
    check("vhdl: an aggregate's fields are not signals", vhdl("type p_t is record a, b : std_logic; end record;\nsignal p : p_t;\n", "process (en) begin p <= (a => en, b => '0'); end process;\n"), "");
}

static void resets() {
    // Decoded by logic that can glitch.
    const std::string use = "always @(posedge clk or posedge arst) if (arst) q <= 1'b0; else q <= a;\n";
    const std::string use_n = "always @(posedge clk or negedge arst_n) if (!arst_n) q <= 1'b0; else q <= a;\n";
    check("sv: a counter decoded into a reset", sv("wire arst = d == 4'd9;\n" + use), "2:6 Asynchronous reset arst is decoded from d");
    check("sv: a reset through a name and a gate", sv("logic hit, arst;\nassign hit = &d;\nassign arst = rst | hit;\n" + use), "3:8 Asynchronous reset arst is decoded from d");
    check("sv: a reset masked", sv("wire arst = a & b;\n" + use), "2:6 Asynchronous reset arst is decoded from a and b");
    check("sv: a reset made in a block", sv("logic arst;\nalways_comb if (a && b) arst = 1'b1; else arst = 1'b0;\n" + use), "3:25 Asynchronous reset arst is decoded from a and b");
    check("sv: two bits of one counter", sv("wire arst = d[0] | d[1];\n" + use), "2:6 Asynchronous reset arst is decoded from d[0] and d[1]");
    check("sv: resets put together", sv("wire arst = rst | ~rst_n;\n" + use), "");
    check("sv: and those active low", sv("wire arst_n = rst_n & ~rst;\n" + use_n + "wire brst_n = ~(rst | a);\nalways @(posedge clk or negedge brst_n) if (~brst_n) r <= 0; else r <= b;\n"), "");
    check("sv: a copy, an inverse, a choice by a parameter", sv("parameter LOW = 1;\nwire arst = LOW ? ~rst_n : rst;\n" + use), "");
    check("sv: a reset of a register's", sv("logic arst;\nalways_ff @(posedge clk) arst <= d == 4'd9;\n" + use), "");
    check("sv: a synchronous reset may be decoded", sv("wire srst = d == 4'd9;\nalways_ff @(posedge clk) if (srst) q <= 1'b0; else q <= a;\n"), "");
    const std::string proc = "process (clk, arst) begin if arst = '1' then q <= '0'; elsif rising_edge(clk) then q <= a; end if; end process;\n";
    check("vhdl: a counter decoded into a reset", vhdl("signal arst : std_logic;\n", "arst <= '1' when d = \"1001\" else '0';\n" + proc), "8:1 Asynchronous reset arst is decoded from d");
    check("vhdl: decoded where it is tested", vhdl("", "process (clk, d) begin if d = \"1001\" then q <= '0'; elsif rising_edge(clk) then q <= a; end if; end process;\n"),
          "7:27 Asynchronous reset of this process is decoded from d");
    check("vhdl: masked", vhdl("signal arst : std_logic;\n", "arst <= rst and en;\n" + proc), "8:1 Asynchronous reset arst is decoded from rst and en");
    check("vhdl: resets put together", vhdl("signal arst : std_logic;\n", "arst <= rst or not rst_n;\n" + proc), "");
    check("vhdl: put together where they are tested", vhdl("", "process (clk, rst, rst_n) begin if rst = '1' or rst_n = '0' then q <= '0'; elsif rising_edge(clk) then q <= a; end if; end process;\n"), "");
    check("vhdl: a register's", vhdl("signal arst : std_logic;\n", "process (clk) begin if rising_edge(clk) then arst <= rst and en; end if; end process;\n" + proc), "");

    // Taken high here and low there.
    check("sv: two levels", sv("always @(posedge clk or negedge rst) if (!rst) q <= 1'b0; else q <= a;\nalways @(posedge clk or posedge rst) if (rst) r <= 1'b0; else r <= a;\n"),
          "3:42 Asynchronous reset rst is taken when high here");
    check("sv: one level", sv("always @(posedge clk or posedge rst) if (rst) q <= 1'b0; else q <= a;\nalways @(posedge clk or posedge rst) if (rst == 1'b1) r <= 1'b0; else r <= a;\n"), "");
    check("sv: tested for the other level than its edge", sv("always @(posedge clk or negedge rst_n) if (rst_n) q <= 1'b0; else q <= a;\n"), "2:40 Asynchronous reset rst_n starts when it goes low");
    check("sv: the reset in the else", sv("always @(posedge clk or negedge rst_n) if (rst_n) q <= a; else q <= 1'b0;\n"), "");
    check("vhdl: two levels", vhdl("", "process (clk, rst) begin if rst = '1' then q <= '0'; elsif rising_edge(clk) then q <= a; end if; end process;\n"
                                       "process (clk, rst) begin if rst = '0' then r <= '0'; elsif rising_edge(clk) then r <= a; end if; end process;\n"),
          "8:29 Asynchronous reset rst is taken when low here");
    check("vhdl: one level", vhdl("", "process (clk, rst) begin if rst = '1' then q <= '0'; elsif rising_edge(clk) then q <= a; end if; end process;\n"
                                      "process (clk, rst) begin if (rst /= '0') then r <= '0'; else if falling_edge(clk) then r <= a; end if; end if; end process;\n"), "");

    // Loads a signal.
    check("sv: a reset that loads a signal", sv("always @(posedge clk or posedge rst) if (rst) v <= d; else v <= v + 1;\n"), "2:47 Asynchronous reset rst loads v from d");
    check("sv: a parameter, a loop's memory", sv("parameter P = 4'd3;\ninteger i; logic [3:0] mem [0:3];\nalways @(posedge clk or posedge rst) if (rst) begin v <= P; for (i = 0; i < 4; i = i + 1) mem[i] <= i; end else begin v <= d; mem[d[1:0]] <= d; end\n"), "");
    check("vhdl: a reset that loads a signal", vhdl("", "process (clk, rst) begin if rst = '1' then v <= d; elsif rising_edge(clk) then v <= \"0000\"; end if; end process;\n"),
          "7:44 Asynchronous reset rst loads v from d");
    check("vhdl: a constant", vhdl("", "process (clk, rst) begin if rst = '1' then v <= (others => '0'); elsif rising_edge(clk) then v <= d; end if; end process;\n"), "");

    // Leaves a register out.
    check("sv: a register left out", sv("always_ff @(posedge clk or negedge rst_n)\n if (!rst_n) q <= 1'b0;\n else begin q <= a; v <= d; end\n"), "3:2 Asynchronous reset rst_n leaves out v");
    check("sv: a block of its own", sv("always_ff @(posedge clk or negedge rst_n) if (!rst_n) q <= 1'b0; else q <= a;\nalways_ff @(posedge clk) v <= d;\n"), "");
    check("sv: a synchronous one may", sv("always_ff @(posedge clk) if (!rst_n) q <= 1'b0; else begin q <= a; v <= d; end\n"), "");
    check("vhdl: a register left out", vhdl("", "process (clk, rst) begin\n if rst = '1' then q <= '0';\n elsif rising_edge(clk) then q <= a; v <= d; end if; end process;\n"), "8:2 Asynchronous reset rst leaves out v");
    check("vhdl: the reset after the clocked part", vhdl("", "process (clk, rst) begin\n if rising_edge(clk) then q <= a; v <= d; end if;\n if rst = '1' then q <= '0'; end if; end process;\n"), "");
}

static void clocks() {
    const std::string use = "always_ff @(posedge gclk) q <= a;\n";
    check("sv: a clock gated by a bare enable", sv("wire gclk = clk & en;\n" + use), "2:6 Clock gclk comes from logic of clk and en");
    check("sv: gated where it is used", sv("always @(posedge (clk & en)) q <= a;\n"), "2:19 Clock of this block comes from logic of clk and en");
    check("sv: two clocks chosen from", sv("logic gclk;\nassign gclk = sel ? clk : clk_b;\n" + use), "3:8 Clock gclk comes from logic of sel");
    check("sv: a counter decoded into a clock", sv("logic [3:0] n;\nalways_ff @(posedge clk) n <= n + 1;\nwire gclk = n == 4'd9;\n" + use), "4:6 Clock gclk comes from logic of n");
    check("sv: a counter's bit is a clock", sv("logic [3:0] n;\nalways_ff @(posedge clk) n <= n + 1;\nwire gclk = n[3];\n" + use), "");
    check("sv: a gate with its latch", sv("logic hold;\nalways_latch if (!clk) hold = en;\nwire gclk = clk & hold;\n" + use), "");
    check("sv: with a latch open at the wrong level", sv("logic hold;\nalways_latch if (clk) hold = en;\nwire gclk = clk & hold;\n" + use), "4:6 Clock gclk comes from logic of clk and hold");
    check("sv: an enable registered on the falling edge", sv("logic hold;\nalways_ff @(negedge clk) hold <= en;\nwire gclk = clk & hold;\n" + use), "");
    check("sv: and on the rising one", sv("logic hold;\nalways_ff @(posedge clk) hold <= en;\nwire gclk = clk & hold;\n" + use), "4:6 Clock gclk comes from logic of clk and hold");
    check("sv: an or, its enable registered on the rising edge", sv("logic hold;\nalways_ff @(posedge clk) hold <= en;\nwire gclk = clk | hold;\n" + use), "");
    check("sv: an inverse, a choice by a parameter", sv("parameter INV = 0;\nwire gclk = INV ? ~clk : clk;\n" + use), "");
    check("sv: one from an instance: not known", sv("wire hold;\nlatch_cell u(.o(hold));\nwire gclk = clk & hold;\n" + use), "");
    check("sv: a generate's clocks", sv("wire [1:0] gclk;\nfor (genvar i = 0; i < 2; i++) begin : g\n assign gclk[i] = clk & d[i];\nend\nalways_ff @(posedge gclk[0]) q <= a;\n"),
          "4:9 Clock gclk[0] comes from logic of clk and d[i]");
    check("sv: a clock enable", sv("always_ff @(posedge clk) if (en) q <= a;\n"), "");
    check("sv: a gated clock given to an instance", flat(rtl_checks("t.sv", "module leaf(input c, r_n, x, output reg y);\nalways @(posedge c or negedge r_n) if (!r_n) y <= 0; else y <= x;\nendmodule\n"
                                                                           "module mid(input c, r_n, x, output y);\nleaf u(.*);\nendmodule\n"
                                                                           "module top(input clk, en, rst_n, x, output y, z);\nwire g = clk & en;\nmid u1(.c(g), .r_n(rst_n), .x(x), .y(y));\n"
                                                                           "leaf u2(clk, rst_n | en, x & en, z);\nendmodule\n")),
          "8:6 Clock g comes from logic of clk and en | 10:14 Asynchronous reset u2.r_n is decoded from rst_n and en");

    const std::string proc = "process (gclk) begin if rising_edge(gclk) then q <= a; end if; end process;\n";
    check("vhdl: a clock gated by a bare enable", vhdl("signal gclk : std_logic;\n", "gclk <= clk and en;\n" + proc), "8:1 Clock gclk comes from logic of clk and en");
    check("vhdl: two clocks chosen from", vhdl("signal gclk : std_logic;\n", "gclk <= clk when sel = '1' else clk_b;\n" + proc), "8:1 Clock gclk comes from logic of sel");
    check("vhdl: and by a with", vhdl("signal gclk : std_logic;\n", "with sel select gclk <= clk when '1', clk_b when others;\n" + proc), "8:17 Clock gclk comes from logic of sel");
    check("vhdl: a gate with its latch", vhdl("signal gclk, hold : std_logic;\n", "process (clk, en) begin if clk = '0' then hold <= en; end if; end process;\ngclk <= clk and hold;\n" + proc), "");
    check("vhdl: an enable registered on the rising edge", vhdl("signal gclk, hold : std_logic;\n", "process (clk) begin if rising_edge(clk) then hold <= en; end if; end process;\ngclk <= clk and hold;\n" + proc),
          "9:1 Clock gclk comes from logic of clk and hold");
    check("vhdl: a divided clock, a clock enable", vhdl("signal gclk : std_logic;\n", "process (clk) begin if rising_edge(clk) then if en = '1' then gclk <= not gclk; end if; end if; end process;\n" + proc), "");
    check("vhdl: wait until, in a process with no list", vhdl("signal gclk : std_logic;\n", "gclk <= clk and en;\nprocess begin wait until rising_edge(gclk); q <= a; end process;\n"), "8:1 Clock gclk comes from logic of clk and en");
    // An entity in one file and its architecture in another; a gated clock given to an entity's instance.
    const std::string entity = "entity leaf is port (C : in std_logic; y : out std_logic); end;\n";
    const std::string arch = "architecture a of leaf is begin process (c) begin if rising_edge(c) then y <= not y; end if; end process; end;\n";
    const std::string top = "entity top is port (clk, en : in std_logic; y : out std_logic); end;\narchitecture a of top is signal g : std_logic;\nbegin\ng <= clk and en;\nu : entity work.leaf port map (c => G, y => y);\nend;\n";
    const HdlIndex ix = hdl_index({{"leaf.vhd", entity}, {"leaf_a.vhd", arch}, {"top.vhd", top}});
    check("vhdl: a gated clock given to an instance", flat(rtl_checks("top.vhd", top, &ix)), "4:1 Clock G comes from logic of clk and en");
    check("vhdl: an architecture whose entity is elsewhere", flat(rtl_checks("leaf_a.vhd", arch, &ix)), "");
}

// Text a reader must get through, whatever it is.
static void broken() {
    static const std::string kText[] = {
        "module m(input a; always @(", "module m; always @(posedge clk) if (", "module m; always @* case (a) 1: ", "module m; assign a = {b[", "module m; assign", "module m; always begin end end",
        "module m; always @(a) begin : x if (a) else b = ; end endmodule", "module", "module m #(", "module m; wire a = `X(b, c; endmodule", "module m; always_ff @(posedge clk) for (;;) ;"};
    for (const std::string& s : kText)
        for (size_t n = 0; n <= s.size(); ++n) (void)rtl_checks("a.sv", s.substr(0, n));
    const std::string v = "entity m is port (a, b : in std_logic); end; architecture r of m is signal s : bit; begin p : process (a, b) variable v : bit; begin "
                          "if a = '1' then s <= b after 1 ns; elsif rising_edge(b) then case s is when '0' | '1' => v := s; when others => null; end case; end if; "
                          "for i in 0 to 3 loop f(i, s); end loop; end process; g : if a generate s <= (others => a) when b else b'delayed(1 ns); end generate; with a select s <= b when '1', a when others; end;";
    for (size_t n = 0; n <= v.size(); ++n) (void)rtl_checks("a.vhd", v.substr(0, n));
}

// Where a name is declared from, which an attribute goes before: "<" is put
// there, and "+" after it if other names are declared with it.
static void declarations() {
    const auto at = [](const std::string& s, const std::string& name) {
        const HdlDeclaration d = hdl_declaration_at(s, s.find(name));
        return s.substr(0, d.at) + "<" + (d.shared ? "+" : "") + s.substr(d.at);
    };
    check("a header on one line: the port, not the module", at("module m(input a, output reg q1);", "q1"), "module m(input a, <output reg q1);");
    check("its first port", at("module m(input a1, output reg q);", "a1"), "module m(<input a1, output reg q);");
    check("ports after parameters", at("module m #(parameter W = 8, K = f(1, 2)) (input [W-1:0] a, b9);", "b9"), "module m #(parameter W = 8, K = f(1, 2)) (<+input [W-1:0] a, b9);");
    check("one with others after it", at("module m(input wire a7, b, output q);", "a7"), "module m(<+input wire a7, b, output q);");
    check("a header's import", at("module m import p::*; (input a, output t_t q1);", "q1"), "module m import p::*; (input a, <output t_t q1);");
    check("one over lines", at("  reg [7:0]\n    count,\n    other1;\n", "other1"), "  <+reg [7:0]\n    count,\n    other1;\n");
    check("after another on its line", at("wire a; reg q1;", "q1"), "wire a; <reg q1;");
    check("after a block and its label", at("begin : g1\n  reg q1 = 0;\nend : g1 reg q2;", "q1"), "begin : g1\n  <reg q1 = 0;\nend : g1 reg q2;");
    check("a ; in a comment", at("reg [3:0] /* a; b */ q1;", "q1"), "<reg [3:0] /* a; b */ q1;");
    check("its attributes before it", at("(* keep *) reg q1;", "q1"), "<(* keep *) reg q1;");
    check("a value with commas is no other name", at("reg [1:0] q1 = {a, b};", "q1"), "<reg [1:0] q1 = {a, b};");
    const std::string all = "module m #(parameter W = 1) import p::*; (input a, b); (* k *) reg [1:0] q = {a, b}, r; begin : g wire z; end endmodule";
    for (size_t n = 0; n <= all.size(); ++n)
        for (size_t p = 0; p <= n; ++p) check("cut off: within the text", hdl_declaration_at(std::string_view(all).substr(0, n), p).at <= n ? "yes" : "no", "yes");
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    declarations();
    sensitivity();
    resets();
    clocks();
    broken();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("rtlcheck: all passed\n");
    return failed ? 1 : 0;
}
