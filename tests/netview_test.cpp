// A part of a netlist taken out to be drawn (netview.hpp): a module, a
// timing path through several and what is around a cell, of the design of
// tests/vendornet as Vivado and as Lattice's tools write it; names as each
// tool writes them; and of a design of a hundred thousand cells, a path
// with nothing else laid out.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "netview.hpp"
#include "timingpaths.hpp"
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

static std::shared_ptr<const Netlist> net_of(std::string bytes, const std::string& path) {
    auto nl = std::make_shared<Netlist>();
    std::string why;
    if (!vendor_netlist_read(std::move(bytes), path, nl.get(), &why)) check(path + " is read", why, "");
    return nl;
}

static std::string names(NetView& v, std::vector<NetCell> cells, bool sorted = true) {
    std::vector<std::string> all;
    for (const NetCell& c : cells) all.push_back(v.name(c));
    if (sorted) std::ranges::sort(all);
    std::string out;
    for (const std::string& n : all) out += (out.empty() ? "" : " ") + n;
    return out;
}

// What is joined in a part: "cell.pin" of every pin of each net that more than one is on.
static std::string wires(const NetPart& p, const std::string& cell) {
    const NlModule& m = p.netlist.modules[0];
    std::string out;
    for (const NlCell& c : m.cells) {
        if (c.name != cell) continue;
        for (const NlConn& k : c.conns)
            for (const i64 b : k.bits) {
                std::string to;
                for (size_t i = 0; i < m.cells.size(); ++i)
                    for (const NlConn& x : m.cells[i].conns)
                        if (b >= 0 && &m.cells[i] != &c && std::ranges::find(x.bits, b) != x.bits.end()) to += (to.empty() ? "" : ",") + (p.drawn[i] ? m.cells[i].name : std::string("(out)")) + "." + x.port;
                if (!to.empty()) out += (out.empty() ? "" : " ") + k.port + "=" + to;
            }
    }
    return out;
}

static TimingPath path_of(const std::vector<std::string>& pins) {
    TimingPath p;
    p.from = pins.front(), p.to = pins.back();
    for (const std::string& n : pins) p.hops.emplace_back().name = n;
    return p;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/vendornet";
    NetView v(net_of(slurp(dir + "/vivado.edf"), "/b/vivado.edf"), vendor_places(slurp(dir + "/vivado.places")));
    check("the primitives of the design", std::to_string(v.total()), "49");
    const std::optional<NetCell> lut = v.find("u_limit/over_i_2");
    check("a cell by its full name, and its place in the sources", lut ? v.name(*lut) + " " + v.source(*lut) : "none", "u_limit/over_i_2 /work/meter.v:32");
    check("by the tools that divide names with dots", v.find("u_limit.over_i_2") == lut);
    check("one that is not there", !v.find("u_limit/over_i_99") && !v.find("u_none/x") && !v.find(""));
    const std::optional<NetCell> acc = v.find("u_acc");
    const std::optional<u32> in = acc ? v.into(*acc) : std::nullopt;
    check("a module's instance is gone into", in ? v.path(*in) + ":" + v.module(*in).shown : "no", "u_acc:accum");
    const std::optional<NetCell> found = v.search("OVER_REG", std::nullopt);
    check("a part of a name, any case", found ? v.name(*found) : "none", "u_limit/over_reg");
    check("the only one: found again from itself", found && v.search("over_reg", found) == found);
    if (!lut || !in) return 1;

    check("what drives a cell, from another module", names(v, v.drivers(*lut)), "u_acc/total_reg[2] u_acc/total_reg[3] u_acc/total_reg[4] u_acc/total_reg[5] u_acc/total_reg[6] u_acc/total_reg[7]");
    check("what a register drives, in both modules and past them", names(v, v.loads(*v.find("u_acc/total_reg[6]"))), "shown_OBUF[2]_inst u_acc/total[4]_i_1 u_limit/over_i_2");
    check("a clock's net is not followed past its fanout", v.loads(*v.find("clk_IBUF_BUFG_inst"), 4).empty());
    check("around a cell, no more than asked", v.around(*lut, 3, 5).size() == 5);

    // Timing's own paths, one through two modules.
    const std::vector<TimingPath> paths = timing_paths(slurp(dir + "/timing.rpt"));
    check("the report's paths", std::to_string(paths.size()), "2");
    if (paths.empty()) return 1;
    u32 missing = 9;
    const std::vector<NetCell> on = v.path_cells(paths[0], &missing);
    check("a path's cells in order", names(v, on, false) + " " + std::to_string(missing), "u_acc/total_reg[6] u_limit/over_i_2 u_limit/over_i_3 u_limit/over_i_5 u_limit/over_i_1 u_limit/over_reg 0");
    const NetPart p = v.part({.flat = true, .inst = 0, .cells = on});
    check("the part of it: those are drawn, and only those", std::to_string(std::ranges::count(p.drawn, true)), "6");
    check("a wire from one module to the other", wires(p, "u_limit/over_i_2").find("I4=u_acc/total_reg[6].Q") != std::string::npos);
    check("an input from out of the part", wires(p, "u_limit/over_i_2").find("I0=(out)") != std::string::npos);
    const std::vector<NetCell> none = v.path_cells(path_of({"other/x_reg/C", "other/y_reg/D"}), &missing);
    check("a path of another build: its cells missing", std::to_string(none.size()) + " " + std::to_string(missing), "0 2");

    // A module as it is.
    const NetPart whole = v.part({.flat = false, .inst = *in, .cells = {}});
    check("a module whole: its cells and ports", std::to_string(whole.netlist.modules[0].cells.size()) + " " + std::to_string(whole.netlist.modules[0].ports.size()), "23 4");
    const std::vector<NetCell> back = v.back(*in, 6);
    check("back from its outputs, no more than asked", back.size() == 6 && std::ranges::all_of(back, [&](const NetCell& c) { return c.inst == *in; }));

    // Lattice's, through the same.
    for (const char* const file : {"lse_prim.v", "synplify.vm"}) {
        NetView l(net_of(slurp(dir + "/" + file), std::string("/b/") + file));
        const bool lse = std::string_view(file).starts_with("lse");
        const std::optional<NetCell> r = l.find(lse ? "u_acc/total_reg__i6" : "u_acc/total_reg[6]");
        check(std::string(file) + ": what a register drives", r ? names(l, l.loads(*r)) : "none", lse ? "u_acc/total_reg__i6_i_1 u_limit/over_i_3" : "u_acc/total_reg[6]_i_1 u_limit/over_i_3");
        const std::vector<NetCell> way = l.path_cells(path_of({lse ? "u_acc/total_reg__i6/Q" : "u_acc/total_reg[6]/Q", "u_limit/over_i_3/D", "u_limit/over_i_1/C", "u_limit/over_reg/D"}), &missing);
        check(std::string(file) + ": a path through it", std::to_string(way.size()) + " " + std::to_string(missing), "4 0");
    }

    check("a pin's cell: a long pin's name too", timing_cell("u0/mem_reg/ADDRARDADDR[9]") + " " + timing_cell("cpu/r1/Q"), "u0/mem_reg cpu/r1");

    // A large design: 200 modules of 500 cells, each a chain from the one before it.
    std::string big = "// Synplify Pro\n";
    constexpr int kModules = 200, kCells = 500;
    std::string top = "module top (clk, d, q);\n input clk, d; output q;\n wire [" + std::to_string(kModules) + ":0] n;\n assign n[0] = d; assign q = n[" + std::to_string(kModules) + "];\n";
    for (int m = 0; m < kModules; ++m) {
        const std::string id = std::to_string(m);
        big += "module part_" + id + " (clk, d, q);\n input clk, d; output q;\n wire [" + std::to_string(kCells) + ":0] n;\n assign n[0] = d; assign q = n[" + std::to_string(kCells) + "];\n";
        for (int c = 0; c < kCells; ++c) {
            const std::string i = std::to_string(c), o = std::to_string(c + 1);
            big += c % 10 == 9 ? "FD1S3AX r" + i + " (.D(n[" + i + "]), .CK(clk), .Q(n[" + o + "]));\n" : "LUT4 l" + i + " (.A(n[" + i + "]), .B(1'b0), .C(1'b0), .D(1'b0), .Z(n[" + o + "]));\n";
        }
        big += "endmodule\n";
        top += "part_" + id + " u" + id + " (.clk(clk), .d(n[" + id + "]), .q(n[" + std::to_string(m + 1) + "]));\n";
    }
    NetView b(net_of(big + top + "endmodule\n", "/b/big.vm"));
    check("a large design's cells", std::to_string(b.total()), std::to_string(kModules * kCells));
    const std::vector<NetCell> far = b.path_cells(path_of({"u99/r499/Q", "u100/l0/A", "u100/l1/A", "u100/r9/D"}), &missing);
    const NetPart few = b.part({.flat = true, .inst = 0, .cells = far});
    check("its path across two modules: those cells drawn, no others", std::to_string(std::ranges::count(few.drawn, true)), "4");
    check("joined across them", wires(few, "u100/l0"), "A=u99/r499.Q Z=u100/l1.A");
    check("and nearly nothing beside them handed on", few.netlist.modules[0].cells.size() <= 8);
    check("its clock's net is not followed", names(b, b.drivers(far.empty() ? NetCell{} : far[0])), "u99/l498");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("ok");
    return 0;
}
