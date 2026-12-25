// A vendor's netlist read into the one form blit has for a netlist
// (vendornet.hpp): the same design (tests/vendornet/meter.v) as Vivado's
// EDIF, alone and in a checkpoint, and as Lattice's Verilog, LSE's and
// Synplify's. Their logic is yosys's own; make.py there puts it in each
// tool's form. Then what is odd in such files, a line or two of each; and
// files that are damaged, or of something else.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "netlist.hpp"
#include "vendornet.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static Netlist net_of(const std::string& what, std::string bytes, const std::string& path) {
    Netlist nl;
    std::string why;
    check(what + ": known by its name and its start", vendor_netlist_name(path) && (path.ends_with(".dcp") || vendor_netlist_file(path, std::string_view(bytes).substr(0, 64 << 10))));
    if (!vendor_netlist_read(std::move(bytes), path, &nl, &why)) check(what + " is read", why, "");
    return nl;
}

static std::string why_not(std::string bytes, const std::string& path, bool* closed = nullptr) {
    Netlist nl;
    std::string why;
    return vendor_netlist_read(std::move(bytes), path, &nl, &why, closed) ? "it was read" : why;
}

static std::string size_of(const Netlist& nl) {
    std::string out = nl.creator + ":";
    for (const NlModule& m : nl.modules)
        if (!m.blackbox) out += std::string(m.top ? " *" : " ") + m.shown + " " + std::to_string(m.ports.size()) + "/" + std::to_string(m.cells.size());
    return out;
}

static std::string bits_of(const NlModule& m, const std::vector<i64>& bits) {
    std::string out;
    for (size_t i = bits.size(); i-- > 0;) {  // (as written: the most significant first)
        const i64 b = bits[i];
        if (!out.empty()) out += ",";
        const NlNet* const n = b < 0 ? nullptr : m.net_of(b);
        if (b < 0) out += b == -1 ? "0" : b == -2 ? "1" : "x";
        else if (!n) out += "?";
        else out += n->name + (n->bits.size() > 1 ? "[" + std::to_string(std::ranges::find(n->bits, b) - n->bits.begin()) + "]" : "");
    }
    return out;
}

// A cell: its type, and each pin's net ("D<n Q>q").
static std::string cell_of(const Netlist& nl, const std::string& module, const std::string& name) {
    const NlModule* const m = nl.find(module);
    if (!m) return "no module " + module;
    for (const NlCell& c : m->cells) {
        if (c.name != name) continue;
        std::string out = c.type + (c.submodule ? "!" : "");
        std::vector<NlConn> pins = c.conns;
        std::ranges::sort(pins, {}, &NlConn::port);
        for (const NlConn& k : pins) out += " " + k.port + (k.dir == NlDir::kOut ? ">" : k.dir == NlDir::kIn ? "<" : "=") + bits_of(*m, k.bits);
        return out;
    }
    return "no cell " + name;
}

static std::string source_of(const Netlist& nl, const std::string& module, const std::string& name) {
    if (const NlModule* const m = nl.find(module))
        for (const NlCell& c : m->cells)
            if (c.name == name) return c.src;
    return "no such cell";
}

static std::string param_of(const Netlist& nl, const std::string& module, const std::string& name, const std::string& key) {
    if (const NlModule* const m = nl.find(module))
        for (const NlCell& c : m->cells)
            if (c.name == name)
                for (const auto& [k, v] : c.params)
                    if (k == key) return v;
    return "none";
}

// A zip with these files in it, stored.
static std::string zip(const std::vector<std::pair<std::string, std::string>>& files) {
    auto le = [](u64 v, int n) {
        std::string s;
        for (int i = 0; i < n; ++i) s += static_cast<char>(i < 8 ? v >> (8 * i) : 0);
        return s;
    };
    std::string out, dir;
    for (const auto& [name, data] : files) {
        u32 crc = ~0u;
        for (const char ch : data) {
            crc ^= static_cast<u8>(ch);
            for (int k = 0; k < 8; ++k) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
        }
        const std::string head = le(20, 2) + le(0, 8) + le(~crc, 4) + le(data.size(), 4) + le(data.size(), 4) + le(name.size(), 2) + le(0, 2);
        dir += "PK\x01\x02" + le(20, 2) + head + le(0, 10) + le(out.size(), 4) + name;
        out += "PK\x03\x04" + head + name + data;
    }
    const size_t at = out.size();
    return out + dir + "PK\x05\x06" + le(0, 4) + le(files.size(), 2) + le(files.size(), 2) + le(dir.size(), 4) + le(at, 4) + le(0, 2);
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/vendornet";

    // Vivado's, whose names have brackets and whose primitives say which way their pins go.
    const std::string edif = slurp(dir + "/vivado.edf");
    const Netlist v = net_of("Vivado's EDIF", edif, "/b/vivado.edf");
    check("Vivado's: its modules, by ports and cells, no constants' cells among them", size_of(v), "Vivado 2018.3: accum 4/23 limit 3/6 *meter 5/22");
    check("a register, its constant pins read as such", cell_of(v, "accum", "total_reg[6]"), "FDRE C<clk CE<1 D<total_reg[4]_i_5_n_6 Q>total[6] R<rst");
    check("a cell of many bits", cell_of(v, "accum", "total_reg[4]_i_5").substr(0, 44), "CARRY4 CI<total_reg[0]_i_5_n_3 CO>total_reg[");
    check("a LUT's table", param_of(v, "accum", "total[0]_i_1", "INIT"), "4'h6");
    check("a module's instance, its buses whole", cell_of(v, "meter", "u_limit").substr(0, 100).starts_with("limit! clk<"));

    // In a checkpoint, with what else one has.
    Netlist d = net_of("a checkpoint", zip({{"dcp.xml", "<x/>"}, {"meter.edf", edif}, {"meter.xdc", "# none"}}), "/b/top_routed.dcp");
    check("a checkpoint's: the same", size_of(d) + cell_of(d, "limit", "over_reg"), size_of(v) + cell_of(v, "limit", "over_reg"));
    bool closed = false;
    const std::string shut = why_not(zip({{"dcp.xml", "<x/>"}, {"meter.edn", std::string("\x01\x02 not text \x00\x7f", 14)}}), "/b/top.dcp", &closed);
    check("one Vivado has encrypted: said to be only Vivado's to read", closed);
    check("and why", shut.find("Vivado") != std::string::npos);

    // Lattice's two, through the same reader: their pins' directions are nowhere in the file.
    const Netlist l = net_of("Lattice LSE's Verilog", slurp(dir + "/lse_prim.v"), "/b/meter_impl1_prim.v");
    const Netlist s = net_of("Synplify's Verilog", slurp(dir + "/synplify.vm"), "/b/meter_impl1.vm");
    check("LSE's modules", size_of(l), "Lattice LSE: accum 4/18 limit 3/5 *meter 5/2");
    check("Synplify's, the same design", size_of(s), "Synplify: accum 4/18 limit 3/5 *meter 5/2");
    check("a register, its pins told in from out", cell_of(l, "accum", "total_reg__i6"), "FD1S3IX CD<rst CK<clk D<total_reg[6]_i_1_n_1 Q>total[6]");
    check("the same in Synplify's", cell_of(s, "accum", "total_reg[6]"), "FD1S3IX CD<rst CK<clk D<total_reg[6]_i_1_n_1 Q>total[6]");
    check("a LUT, one of its pins a VLO's", cell_of(l, "limit", "over_i_1"), "LUT4 A<0 B<over_i_2_n_0 C<over_i_3_n_0 D<over_i_4_n_0 Z>over_i_1_n_0");
    check("its table, from a defparam", param_of(l, "limit", "over_i_1", "init"), "16'h3f00");
    check("LSE's place in the sources, after the cell", source_of(l, "limit", "over_reg"), "c:/work/meter/rtl/meter.v:32.5");
    check("Synplify's, before it, by its file table", source_of(s, "limit", "over_reg"), "c:/work/meter/rtl/meter.v:32");

    // yosys's own JSON is a row of the table too.
    const Netlist j = net_of("yosys's JSON", R"({"creator":"Yosys 0.66","modules":{"t":{"attributes":{"top":"1"},"ports":{"a":{"direction":"input","bits":[2]},"y":{"direction":"output","bits":[3]}},
        "cells":{"u":{"type":"SB_LUT4","parameters":{},"attributes":{},"port_directions":{"I0":"input","O":"output"},"connections":{"I0":[2],"O":[3]}}},"netnames":{"a":{"bits":[2]},"y":{"bits":[3]}}}}})", "/b/top.json");
    check("yosys's", cell_of(j, "t", "u"), "SB_LUT4 I0<a O>y");

    // What is odd in such files.
    const Netlist o = net_of("odd Verilog", R"V(// Synplify Pro
`timescale 1 ps/1 ps
module top ( .a({\a[1] , \a[0] }), y, \odd.name );
  input \a[1] ; input \a[0] ;
  output [1:0] y; output \odd.name ;
  wire \n$1 , pulled;
  (* keep, src = "rtl/top.v:7.3-7.9" *) LUT2 #(.INIT(4'h8)) \u.x[0] (.I0(\a[1] ), .I1(\a[0] ), .O(\n$1 ));
  FDCE r (.C(1'b0), .CE(1'b1), .CLR(1'b0), .D(\n$1 ), .Q(y[0]));
  VCC p (.P(pulled));
  LUT1 z (.I0(pulled), .O(y[1]));
  assign \odd.name = y[0];
`ifdef never
  LUT1 gone (.I0(pulled), .O(y[1]));
`endif
endmodule
)V", "/b/top.vm");
    check("a header of parts, names of any letters", cell_of(o, "top", "u.x[0]"), "LUT2 I0<a[1] I1<a[0] O>n$1");
    check("an attribute's place", source_of(o, "top", "u.x[0]"), "rtl/top.v:7.3-7.9");
    check("written constants", cell_of(o, "top", "r"), "FDCE C<0 CE<1 CLR<0 D<n$1 Q>y[0]");
    check("a VCC's net is a constant, its cell not one", cell_of(o, "top", "z") + ", " + cell_of(o, "top", "p"), "LUT1 I0<1 O>y[1], no cell p");
    check("what is behind an ifdef is not there", cell_of(o, "top", "gone"), "no cell gone");
    const Netlist e = net_of("odd EDIF", R"E((edif x (edifVersion 2 0 0) (edifLevel 0) (keywordMap (keywordLevel 0))
 (status (written (timeStamp 2026 1 1 0 0 0) (program "Synplify Pro")))
 (external LIB (edifLevel 0) (technology (numberDefinition)) (cell BUFX (cellType GENERIC) (view V (viewType NETLIST) (interface (port A (direction INPUT)) (port Z (direction OUTPUT))))))
 (library work (edifLevel 0) (technology (numberDefinition))
  (cell (rename t_1 "t(1)") (cellType GENERIC) (view V (viewType NETLIST)
   (interface (port (array (rename d "d<0:1>") 2) (direction INPUT)) (port q (direction OUTPUT)))
   (contents (instance (rename b_0 "b%40%0%41%") (viewRef V (cellRef BUFX (libraryRef LIB))))
    (net n (joined (portRef (member d 1)) (portRef A (instanceRef b_0))))
    (net q (joined (portRef q) (portRef Z (instanceRef b_0))))))))
 (design t (cellRef t_1 (libraryRef work)))))E", "/b/x.edn");
    check("renamed cells, a character by its number", size_of(e) + ", " + cell_of(e, "t(1)", "b(0)"), "Synplify Pro: *t(1) 2/1, BUFX A<n Z>q");

    // What is not one, and what is damaged: said, never a crash.
    check("source code is no netlist", !vendor_netlist_file("/b/meter.v", slurp(dir + "/meter.v")));
    check("a program's JSON neither", !vendor_netlist_file("/b/package.json", R"({"name": "x", "version": "1"})"));
    check("a name of another kind", !vendor_netlist_name("/b/meter.sv.txt"));
    check("a checkpoint that is no zip: said", !why_not("nothing", "/b/x.dcp").empty() && why_not("nothing", "/b/x.dcp") != "it was read");
    check("a checkpoint with no netlist: said", why_not(zip({{"dcp.xml", "<x/>"}}), "/b/x.dcp") != "it was read");
    check("an empty file", why_not("", "/b/x.edf") != "it was read");
    const std::string prim = slurp(dir + "/lse_prim.v");
    size_t cut = 0;
    for (size_t at = 0; at < edif.size(); at += 397) cut += why_not(edif.substr(0, at), "/b/x.edf").empty();
    for (size_t at = 0; at < prim.size(); at += 97) cut += why_not(prim.substr(0, at), "/b/x_prim.v").empty();
    check("cut off anywhere: a reason or a netlist, always", cut == 0);
    check("nested past any reason: said", why_not("(edif x " + std::string(2'000'000, '('), "/b/x.edf") != "it was read");

    // Places Vivado wrote beside it.
    const auto places = vendor_places(slurp(dir + "/vivado.places"));
    const auto at = places.find("u_acc/total_reg[6]");
    check("a cell's place", at == places.end() ? "none" : at->second, "/work/meter.v:24");
    check("a file of something else has none", vendor_places("x\ty\t3\n").empty());

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("ok");
    return 0;
}
