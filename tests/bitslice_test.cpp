// What the hover says of a slice, a part-select or a concatenation
// (bitslice.hpp), in SystemVerilog and in VHDL: widths, places, fields,
// constants, and what cannot be worked out said to be so. In each source
// here a ~ stands just before the place asked about.
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bitslice.hpp"
#include "rtlwidth.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

using Files = std::vector<std::pair<std::string, std::string>>;
using Maps = std::vector<std::pair<std::string, RegMap>>;

// Of the first file, at its ~: its lines, " / " between them; `rows`: those drawn too.
static std::string at(Files files, bool rows = false, const Maps* maps = nullptr, u32 cols = 68) {
    const size_t mark = files[0].second.find('~');
    files[0].second.erase(mark, 1);
    const HdlIndex ix = hdl_index(files);
    std::vector<CdcSourceFile> all;
    for (const auto& [path, text] : files) all.push_back({path, std::make_shared<const RtlFile>(vhdl_source_name(path) ? rtl_read_vhdl(text, &ix) : rtl_read_verilog(text))});
    const CdcSources read = cdc_sources(ix, all);
    std::string out;
    for (const BitsLine& l : bits_hover({&ix, &all, &read, maps}, files[0].first, files[0].second, static_cast<u32>(mark), cols)) {
        const bool drawn = l.kind == BitsLine::Kind::kRow || l.kind == BitsLine::Kind::kMark || l.text.starts_with("\xE2\x94\x82");
        if (l.kind != BitsLine::Kind::kBlank && drawn == rows) out += (out.empty() ? "" : rows ? "\n" : " / ") + l.text;
    }
    return out;
}

static const std::string kTypes = "typedef enum logic [1:0] {IDLE, READ, WRITE = 3} op_t;\n"
                                  "typedef struct packed { logic valid; op_t op; logic [7:0] len; logic [15:0] addr; } req_t;\n";

// A module's body with everything the cases below use declared.
static std::string sv(const std::string& body, bool rows = false, const std::string& more = {}) {
    return at({{"m.sv", kTypes + "module m #(parameter W = 32, parameter N = 4) (input clk, input [W-1:0] data, input [2:0] sel, output logic [7:0] q);\n"
                        "localparam LSB = W - 8;\nlocalparam logic [6:0] OP = 7'b0110011;\nlocalparam [11:0] MASK = 12'hA5F;\n"
                        "logic [0:7] up; logic [35:4] off; logic [3:0][7:0] lanes; logic [7:0] mem [0:15]; req_t req; req_t [1:0] two; logic [31:0] ctrl_q; logic [26:0] flat; genvar g;\n" +
                        more + "assign q = " + body + ";\nendmodule\n"}}, rows);
}

// Where it is given to nothing.
static std::string alone(const std::string& body, bool rows = false) { return sv("8'h0", rows, "always_comb if (" + body + " == 0) z = 1;\n"); }

static std::string vh(const std::string& body, bool rows = false) {
    return at({{"m.vhd", "library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;\n"
                         "entity m is generic (W : integer := 32); port (data : in std_logic_vector(W - 1 downto 0); i : in std_logic; q : out std_logic_vector(7 downto 0)); end entity;\n"
                         "architecture rtl of m is\n"
                         "  type mem_t is array (0 to 15) of std_logic_vector(7 downto 0);\n  type rec_t is record go : std_logic; len : unsigned(7 downto 0); end record;\n"
                         "  signal Up : std_logic_vector(0 to 7); signal mem : mem_t; signal r : rec_t; signal n : unsigned(3 downto 0);\n"
                         "  constant OP : std_logic_vector(6 downto 0) := \"0110011\";\n"
                         "begin\n  q <= " + body + ";\nend architecture;\n"}}, rows);
}

static void verilog_slices() {
    check("[msb:lsb]", sv("data[~15:8]"), "data[15:8] \xC2\xB7 8 bits / Bits 15:8 of data, which has 32 (31:0).");
    check("on its name", sv("~data[15:8]"), "data[15:8] \xC2\xB7 8 bits / Bits 15:8 of data, which has 32 (31:0).");
    check("one bit", sv("~data[W-1]"), "data[W-1] \xC2\xB7 1 bit / Bit 31 of data, which has 32 (31:0).");
    check("parameters", sv("data[~LSB+7:LSB]"), "data[LSB+7:LSB] \xC2\xB7 8 bits / Bits 31:24 of data, which has 32 (31:0).");
    check("+:", sv("data[8 ~+: 8]"), "data[8 +: 8] \xC2\xB7 8 bits / Bits 15:8 of data, which has 32 (31:0).");
    check("-:", sv("data[W-1 ~-: 8]"), "data[W-1 -: 8] \xC2\xB7 8 bits / Bits 31:24 of data, which has 32 (31:0).");
    check("+: from a signal", sv("data[sel*8 ~+: 8]"), "data[sel*8 +: 8] \xC2\xB7 8 bits / Its place in data (32 bits) isn't known: it follows sel as the design runs.");
    check("+: on a range that goes up", sv("~up[2 +: 3]"), "up[2 +: 3] \xC2\xB7 3 bits / Bits 2:4 of up, which has 8 (0:7). / Counted from its lowest, 0: bits 5:3.");
    check("a range that starts at 4", sv("~off[11:4]"), "off[11:4] \xC2\xB7 8 bits / Bits 11:4 of off, which has 32 (35:4). / Counted from its lowest, 0: bits 7:0.");
    check("all of it", sv("~data[31:0]"), "data[31:0] \xC2\xB7 32 bits / All of data.");
    check("two packed ranges: one of the first", sv("~lanes[2]"), "lanes[2] \xC2\xB7 8 bits / Bits 23:16 of lanes, which has 32. / Covers [2] (all 8 bits).");
    check("a part of one", sv("~lanes[2][3:0]"), "lanes[2][3:0] \xC2\xB7 4 bits / Bits 19:16 of lanes, which has 32. / Covers [2] (bits 3:0 of its 8).");
    check("a memory's word", sv("~mem[3][7:4]"), "mem[3][7:4] \xC2\xB7 4 bits / Bits 7:4 of mem[3], which has 8 (7:0).");
    check("the innermost", sv("data[~sel[1:0]]"), "sel[1:0] \xC2\xB7 2 bits / Bits 1:0 of sel, which has 3 (2:0).");
    check("the outer, on an index's plain name", sv("data[~sel]"), "data[sel] \xC2\xB7 1 bit / Its place in data (32 bits) isn't known: it follows sel as the design runs.");
}

static void verilog_unknown() {
    check("a parameter with no value", sv("data[~K:0]"), "data[K:0] \xC2\xB7 width not known / Because the value of K isn't known here.");
    check("a function's", sv("data[~f(3):0]"), "data[f(3):0] \xC2\xB7 width not known / Because f(3) can't be worked out here.");
    check("no declaration", sv("~nothing[7:0]"), "nothing[7:0] \xC2\xB7 width not known / Because blit finds no declaration of nothing.");
    check("a declaration that can't be", sv("~odd[1]", false, "logic [K:0] odd;\n"), "odd[1] \xC2\xB7 width not known / Because the width odd is declared with can't be worked out here.");
    check("outside it", sv("~data[39:32]"), "data[39:32] \xC2\xB7 not a part of it / Because data has no bit 39: it is 31:0.");
    check("the wrong way round", sv("~data[0:7]"), "data[0:7] \xC2\xB7 not a part of it / Because it runs the other way than data is declared: 31:0.");
    check("a piece of a concatenation", sv("{~data[3:0], f(1)}").substr(0, 9), "data[3:0]");
    check("the concatenation", sv("~{data[3:0], f(1)}"), "{data[3:0], f(1)} \xC2\xB7 width not known / Because the width of f(1) isn't known here.");
    check("a number with no width in it", sv("~{data[3:0], 1}"), "{data[3:0], 1} \xC2\xB7 width not known / Because 1 has no width of its own.");
}

static void verilog_fields() {
    check("a field", sv("req~.len"), "req.len \xC2\xB7 8 bits / Bits 23:16 of req, which has 27. / Covers len (all 8 bits).");
    check("a part of one", sv("req.len[~3:0]"), "req.len[3:0] \xC2\xB7 4 bits / Bits 19:16 of req, which has 27. / Covers len (bits 3:0 of its 8).");
    check("a slice over several", sv("req[~24:12]"), "req[24:12] \xC2\xB7 13 bits / Bits 24:12 of req, which has 27. / Covers op (bit 0 of its 2), len (all 8 bits), addr (bits 15:12 of its 16).");
    check("one of an array of structs", sv("two[1]~.op"), "two[1].op \xC2\xB7 2 bits / Bits 52:51 of two, which has 54. / Covers [1].op (all 2 bits).");
}

static void verilog_joins() {
    check("a concatenation", alone("~{2'b10, sel, OP}"), "{2'b10, sel, OP} \xC2\xB7 12 bits");
    check("an item of it", alone("{2'b10, ~sel, OP}"), "{2'b10, sel, OP} \xC2\xB7 12 bits / sel: bits 9:7 of it.");
    check("drawn, its constants' bits", alone("{2'b10, ~sel, OP}", true),
          "\xE2\x94\x82" "11 10\xE2\x94\x82" "9 7\xE2\x94\x82" "6     0\xE2\x94\x82\n"
          "\xE2\x94\x82" "2'b10\xE2\x94\x82sel\xE2\x94\x82OP     \xE2\x94\x82\n"
          "\xE2\x94\x82" "10   \xE2\x94\x82   \xE2\x94\x82" "0110011\xE2\x94\x82\n"
          "       \xE2\x94\x81\xE2\x94\x81\xE2\x94\x81");
    check("a replication", alone("~{4{sel}}"), "{4{sel}} \xC2\xB7 12 bits");
    check("one inside", alone("~{{8{data[7]}}, data[7:0]}"), "{{8{data[7]}}, data[7:0]} \xC2\xB7 16 bits");
    check("by a parameter", alone("~{{(W-8){1'b0}}, data[7:0]}"), "{{(W-8){1'b0}}, data[7:0]} \xC2\xB7 32 bits");
    check("a cast, a sum, a comparison", alone("~{4'(sel), data[7:0] + sel, sel == 3}"), "{4'(sel), data[7:0] + sel, sel == 3} \xC2\xB7 13 bits");
    check("its width", alone("~{READ, sel}"), "{READ, sel} \xC2\xB7 5 bits");
    check("given to a struct: the fields", sv("8'h0", false, "always_comb req = ~{1'b1, READ, 8'd16, data[15:0]};\n"),
          "{1'b1, READ, 8'd16, data[15:0]} \xC2\xB7 27 bits / Given to req's valid (its one bit), op (all 2 bits), len (all 8 bits), addr (all 16 bits).");
    check("drawn", sv("8'h0", true, "always_comb req = ~{1'b1, READ, 8'd16, data[15:0]};\n"),
          "\xE2\x94\x82" "26     \xE2\x94\x82" "25 24\xE2\x94\x82" "23    16\xE2\x94\x82" "15       0\xE2\x94\x82\n"
          "\xE2\x94\x82" "1'b1   \xE2\x94\x82READ \xE2\x94\x82" "8'd16   \xE2\x94\x82" "data[15:0]\xE2\x94\x82\n"
          "\xE2\x94\x82\xE2\x86\x92 valid\xE2\x94\x82\xE2\x86\x92 op \xE2\x94\x82\xE2\x86\x92 len   \xE2\x94\x82\xE2\x86\x92 addr    \xE2\x94\x82\n"
          "\xE2\x94\x82" "1      \xE2\x94\x82" "01   \xE2\x94\x82" "00010000\xE2\x94\x82          \xE2\x94\x82");
    check("too narrow for what it is given to", sv("~{sel, 1'b0}"), "{sel, 1'b0} \xC2\xB7 4 bits / Given to q, which has 8: the highest 4 are 0.");
    check("too wide", sv("~{data[7:0], 1'b0}"), "{data[7:0], 1'b0} \xC2\xB7 9 bits / Given to q, which has 8: its highest bit is dropped.");
    check("no concatenation: an enumeration, a set, a pattern", sv("8'h0", false, "typedef enum {~A, B} e_t;\n") + sv("sel inside {~1, 2}") + sv("'{~1, 2}"), "");
}

static void verilog_constants() {
    check("a part of a constant: its bits", sv("~MASK[7:4]", true),
          "\xE2\x94\x82" "11 8\xE2\x94\x82" "7  4\xE2\x94\x82" "3  0\xE2\x94\x82\n\xE2\x94\x82" "1010\xE2\x94\x82" "0101\xE2\x94\x82" "1111\xE2\x94\x82\n      \xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81");
    check("the constant beside it", sv("~data[6:4] == 3'b101", true),
          "\xE2\x94\x82" "31 7\xE2\x94\x82" "6 4\xE2\x94\x82" "3 0\xE2\x94\x82\n\xE2\x94\x82    \xE2\x94\x82" "101\xE2\x94\x82   \xE2\x94\x82\n      \xE2\x94\x81\xE2\x94\x81\xE2\x94\x81");
}

static void declarations() {
    check("a declaration's ranges: nothing", sv("8'h0", false, "logic [7:0] ~x [0:3];\n") + sv("8'h0", false, "req_t [1:0] ~x;\n") + sv("8'h0", false, "~req_t [1:0] x;\n") + sv("8'h0", false, "logic [~7:0] x;\n"), "");
    check("a plain name, a call: nothing", sv("~data") + sv("~f(data)"), "");
    check("a block's own variable", sv("8'h0", false, "always_comb begin logic [15:0] t; t = 0; q = ~t[11:4]; end\n"), "t[11:4] \xC2\xB7 8 bits / Bits 11:4 of t, which has 16 (15:0).");
    check("a function's argument", sv("8'h0", false, "function logic [3:0] hi(input logic [7:0] v); return ~v[7:4]; endfunction\n"), "v[7:4] \xC2\xB7 4 bits / Bits 7:4 of v, which has 8 (7:0).");
    check("a package's constant, its type", at({{"m.sv", "module m(input p::w_t d, output [3:0] q); assign q = d[~p::HI -: 4]; endmodule\n"},
                                                {"p.sv", "package p; localparam int WIDTH = 2 ** 4; localparam HI = WIDTH - 1; typedef logic [WIDTH-1:0] w_t; endpackage\n"}}),
          "d[p::HI -: 4] \xC2\xB7 4 bits / Bits 15:12 of d, which has 16 (15:0).");
    check("$bits", at({{"m.sv", kTypes + "module m(input logic [$bits(req_t)-1:0] d); wire x = ~d[$bits(req_t)-1]; endmodule\n"}}), "d[$bits(req_t)-1] \xC2\xB7 1 bit / Bit 26 of d, which has 27 (26:0).");
    // Two instances with a width each: both said; two alike: once.
    const std::string leaf = "module leaf #(parameter W = 8) (input [W-1:0] d); wire x = ~d[W-1 -: 4]; endmodule\n";
    check("instances that differ", at({{"l.sv", leaf}, {"t.sv", "module t(input [31:0] a); leaf #(.W(16)) u(.d(a[15:0])); leaf #(.W(32)) v(.d(a)); endmodule\n"}}),
          "Where W = 16: / d[W-1 -: 4] \xC2\xB7 4 bits / Bits 15:12 of d, which has 16 (15:0). / Where W = 32: / d[W-1 -: 4] \xC2\xB7 4 bits / Bits 31:28 of d, which has 32 (31:0).");
    check("a file the design has not", at({{"l.sv", leaf}}), "d[W-1 -: 4] \xC2\xB7 4 bits / Bits 7:4 of d, which has 8 (7:0).");
}

static void vhdl() {
    check("downto", vh("data(~15 downto 8)"), "data(15 downto 8) \xC2\xB7 8 bits / Bits 15 downto 8 of data, which has 32 (31 downto 0).");
    check("a generic", vh("~data(W - 1 downto W - 8)"), "data(W - 1 downto W - 8) \xC2\xB7 8 bits / Bits 31 downto 24 of data, which has 32 (31 downto 0).");
    check("to", vh("~Up(2 to 4)"), "Up(2 to 4) \xC2\xB7 3 bits / Bits 2 to 4 of up, which has 8 (0 to 7). / Counted from its lowest, 0: bits 5 downto 3.");
    check("downto of one that goes up", vh("~Up(4 downto 2)"), "Up(4 downto 2) \xC2\xB7 not a part of it / Because it runs the other way than up is declared: 0 to 7.");
    check("one bit", vh("~data(3)"), "data(3) \xC2\xB7 1 bit / Bit 3 of data, which has 32 (31 downto 0).");
    check("a memory's word", vh("~mem(2)(7 downto 4)"), "mem(2)(7 downto 4) \xC2\xB7 4 bits / Bits 7 downto 4 of mem(2), which has 8 (7 downto 0).");
    check("a record's field", vh("std_logic_vector(~r.len(3 downto 0))"), "r.len(3 downto 0) \xC2\xB7 4 bits / Bits 3 downto 0 of r.len, which has 8 (7 downto 0).");
    check("'high and 'length", vh("~data(data'high downto data'length - 8)"), "data(data'high downto data'length - 8) \xC2\xB7 8 bits / Bits 31 downto 24 of data, which has 32 (31 downto 0).");
    check("an index that moves", vh("~data(to_integer(n))"), "data(to_integer(n)) \xC2\xB7 1 bit / Its place in data (32 bits) isn't known: to_integer(n) can't be worked out here.");
    check("a constant with no value", vh("~data(K downto 0)"), "data(K downto 0) \xC2\xB7 width not known / Because the value of k isn't known here.");
    check("a concatenation", vh("\"10\" ~& data(4 downto 0) & i"), "\"10\" & data(4 downto 0) & i \xC2\xB7 8 bits");
    check("an item of it", vh("\"10\" & data(4 downto 0) & ~i"), "\"10\" & data(4 downto 0) & i \xC2\xB7 8 bits / i: bit 0 of it.");
    check("in a call, hex, resized", vh("std_logic_vector(x\"A\" ~& resize(n, 8))"), "x\"A\" & resize(n, 8) \xC2\xB7 12 bits");
    check("drawn", vh("~'1' & OP", true), "\xE2\x94\x82" "7  \xE2\x94\x82" "6     0\xE2\x94\x82\n\xE2\x94\x82'1'\xE2\x94\x82OP     \xE2\x94\x82\n\xE2\x94\x82" "1  \xE2\x94\x82" "0110011\xE2\x94\x82\n \xE2\x94\x81\xE2\x94\x81\xE2\x94\x81");
    check("given to one of another width", vh("n ~& i"), "n & i \xC2\xB7 5 bits / Given to q, which has 8: it does not fit.");
    check("a call, a type: nothing", vh("std_logic_vector(~n)") + vh("~resize(n, 8)"), "");
}

static void more() {
    check("a comparison under a condition", sv("req~.op == READ ? 1 : 0", true),
          "\xE2\x94\x82" "26   \xE2\x94\x82" "25 24\xE2\x94\x82" "23 16\xE2\x94\x82" "15 0\xE2\x94\x82\n\xE2\x94\x82valid\xE2\x94\x82op   \xE2\x94\x82len  \xE2\x94\x82" "addr\xE2\x94\x82\n"
          "\xE2\x94\x82     \xE2\x94\x82" "01   \xE2\x94\x82     \xE2\x94\x82    \xE2\x94\x82\n       \xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81");
    check("a union: its struct's names", at({{"m.sv", kTypes + "typedef union packed { logic [26:0] raw; req_t f; } u_t;\nmodule m(input u_t u); wire [7:0] a = u~.f.len; wire [1:0] b; endmodule\n"}}),
          "u.f.len \xC2\xB7 8 bits / Bits 23:16 of u, which has 27. / Covers f.len (all 8 bits).");
    check("a struct with no typedef", at({{"m.sv", "module m; struct packed { logic a; logic [3:0] b; } s; wire x = s~.b[3]; endmodule\n"}}), "s.b[3] \xC2\xB7 1 bit / Bit 3 of s, which has 5. / Covers b (bit 3 of its 4).");
    check("a struct that is not packed", at({{"m.sv", "module m; struct { logic a; logic [3:0] b; } s; wire x = s~.b[3]; endmodule\n"}}), "s.b[3] \xC2\xB7 1 bit / Bit 3 of s.b, which has 4 (3:0).");
    check("a generate's genvar", sv("8'h0", false, "for (g = 0; g < 4; g++) begin assign lanes[g] = ~data[g*8 +: 8]; end\n"),
          "data[g*8 +: 8] \xC2\xB7 8 bits / Its place in data (32 bits) isn't known: the value of g isn't known here.");
    check("the target of <=, a part of a register", sv("8'h0", false, "always_ff @(posedge clk) req[23:0] <= ~{sel, 5'd0, data[15:0]};\n"),
          "{sel, 5'd0, data[15:0]} \xC2\xB7 24 bits / Given to req[23:0]'s len (all 8 bits), addr (all 16 bits).");
    check("a wide constant in hex", sv("~data[31:0] == 32'hDEAD_BEEF", true), "\xE2\x94\x82" "31       0\xE2\x94\x82\n\xE2\x94\x82" "0xdeadbeef\xE2\x94\x82");
    check("a port's connection, a named one", sv("8'h0", false, "leaf u(.d(~data[7:0]));\n"), "data[7:0] \xC2\xB7 8 bits / Bits 7:0 of data, which has 32 (31:0).");
    check("another module's signal: nothing", sv("~u_leaf.state"), "");
    check("text cut short: no crash", at({{"m.sv", "module m; assign q = ~{a, b[3"}}).substr(0, 1) + at({{"m.vhd", "architecture a of m is begin q <= a ~& b(3"}}).substr(0, 0), "{");
}

static void registers() {
    RegMap m;
    std::string why;
    if (!reg_read_rdl("addrmap uart { reg { field { sw=rw; } en[0:0] = 1'b0; field { sw=rw; } mode[3:2] = 2'b0; field { sw=rw; } div[15:8] = 8'h0; } ctrl @0x0; };\n", &m, &why)) check("the map read", why, "");
    const Maps maps{{"uart.rdl", m}};
    const std::string body = "module m(input [31:0] w); logic [31:0] ctrl_q; wire [7:0] a = ctrl_q[~9:2]; wire [31:0] c; endmodule\n";
    check("a register's fields, by the signal's name", at({{"m.sv", body}}, false, &maps),
          "ctrl_q[9:2] \xC2\xB7 8 bits / Bits 9:2 of ctrl_q, which has 32 (31:0). / Register ctrl in uart.rdl. / Its fields: div (bits 1:0 of its 8), mode (all 2 bits).");
    check("drawn", at({{"m.sv", body}}, true, &maps),
          "\xE2\x94\x82" "31 16\xE2\x94\x82" "15 10\xE2\x94\x82" "9 8\xE2\x94\x82" "7 4\xE2\x94\x82" "3  2\xE2\x94\x82" "1\xE2\x94\x82" "0 \xE2\x94\x82\n"
          "\xE2\x94\x82     \xE2\x94\x82" "div  \xE2\x94\x82" "div\xE2\x94\x82   \xE2\x94\x82mode\xE2\x94\x82 \xE2\x94\x82" "en\xE2\x94\x82\n"
          "             \xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81");
    std::string from;
    auto name = [&](std::string_view s, u64 n) {
        const Reg* r = bits_register(maps, s, n, &from);
        return r ? r->name : std::string("none");
    };
    check("names", name("r_ctrl", 32) + " " + name("CTRL", 32) + " " + name("ctrl", 16) + " " + name("control", 32), "ctrl ctrl none none");
}

static void wide() {
    // One too wide for its box: what is far from the slice put together.
    std::string fields, last;
    for (int i = 20; i-- > 0;) fields += "logic [3:0] field_number_" + std::to_string(i) + "; ";
    const std::string text = "typedef struct packed { " + fields + "} big_t;\nmodule m(input big_t b); wire [3:0] x = b.~field_number_9; endmodule\n";
    for (const u32 cols : {68u, 40u}) {
        const std::string got = at({{"m.sv", text}}, true, nullptr, cols);
        size_t most = 0, from = 0;
        for (size_t nl = got.find('\n'); from < got.size(); from = nl == std::string::npos ? got.size() : nl + 1, nl = got.find('\n', from)) {
            size_t n = 0;
            for (const char c : got.substr(from, nl == std::string::npos ? nl : nl - from)) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
            most = std::max(most, n);
        }
        check("no wider than asked, " + std::to_string(cols), most <= cols ? "yes" : got, "yes");
        check("the field still named", got.find("field_number_9 ") != std::string::npos || got.find("field_number_9\xE2") != std::string::npos ? "yes" : got, "yes");
    }
}

int main() {
    verilog_slices();
    verilog_unknown();
    verilog_fields();
    verilog_joins();
    verilog_constants();
    declarations();
    vhdl();
    more();
    registers();
    wide();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}
