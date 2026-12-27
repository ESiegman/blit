// A placed design read into one device format (floorplan.hpp) from what
// nextpnr writes for a Lattice iCE40 and an ECP5 (both by the real one, of
// tests/floorplan/blinky.v), and for an Artix-7 (openXC7's nextpnr-xilinx, of
// the same, routed and with --no-route), and from what blit's Tcl has Vivado write for an
// Artix-7 (vivado.tcl there stands in for it); its modules, routing and
// timing paths; and drawn, with the tile under a point found again.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "floorplan.hpp"
#include "floorplandraw.hpp"
#include "fpgaresults.hpp"
#include "timingpaths.hpp"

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

static Floorplan plan_of(const std::string& what, const std::string& text) {
    Floorplan p;
    std::string why;
    if (!floorplan_read(text, &p, &why)) check(what + " is read", why, "");
    return p;
}

static std::string place(const Floorplan& p, u32 tile) { return tile == kFpNone ? "none" : "X" + std::to_string(p.tile_x(tile)) + "Y" + std::to_string(p.tile_y(tile)); }

static std::string size_of(const Floorplan& p) {
    size_t kinds[8] = {};
    for (const FpTile& t : p.tiles) ++kinds[static_cast<size_t>(t.kind)];
    std::string out = p.device + " " + std::to_string(p.w) + "x" + std::to_string(p.h) + (p.y_up ? " up" : " down");
    for (size_t k = 1; k < 7; ++k)
        if (kinds[k]) out += " " + std::to_string(kinds[k]) + " " + std::string(floorplan_kind(static_cast<FpKind>(k)));
    return out;
}

static std::string modules_of(const Floorplan& p) {
    std::string out;
    for (const FpModule& m : p.modules) out += (m.path.empty() ? "(top)" : m.path) + ":" + m.type + ":" + std::to_string(m.cells) + " ";
    return out;
}

// A cell: where it is, and its source.
static std::string cell_of(const Floorplan& p, const std::string& name) {
    const u32 i = floorplan_find(p, name, kFpNone);
    if (i == kFpNone) return "no such cell";
    const FpCell& c = p.cells[i];
    return c.type + " " + place(p, c.tile) + " " + c.bel + " " + p.modules[c.module].path + " " + c.file + ":" + std::to_string(c.line);
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/floorplan";
    const Floorplan ice = plan_of("the iCE40", slurp(dir + "/ice40.json"));
    const Floorplan ecp = plan_of("the ECP5", slurp(dir + "/ecp5.json"));
    const Floorplan art = plan_of("the Artix", slurp(dir + "/artix.floorplan"));
    check("an iCE40: the whole chip, its columns", size_of(ice), "hx1k 14x18 up 160 logic 16 block RAM 56 I/O");
    check("an ECP5", size_of(ecp), "lfe5u_25f 73x51 down 3266 logic 142 block RAM 71 DSP 240 I/O");
    check("an Artix-7: the gaps and a clock's row left out, routing in tiles of its own", size_of(art), "xc7a35tcpg236-1 7x10 down 20 logic 2 block RAM 5 I/O 30 routing");
    check("the tools", ice.tool + ", " + art.tool, "nextpnr, Vivado 2024.2");
    check("an iCE40's modules, with their cells", modules_of(ice), "(top)::21 u_count::12 u_edge::2 ");
    check("an ECP5's", modules_of(ecp), "(top)::38 u_count::11 u_edge::3 ");
    check("an Artix-7's, with their types", modules_of(art), "(top):blinky:13 u_count:counter:7 u_edge:edges:3 ");
    check("a cell: its place, and the source yosys gives beside its library's", cell_of(ice, "last_SB_DFF"), "ICESTORM_LC X4Y15 lc0 u_edge blinky.v:27");
    check("one with no source of its own: its signal's", cell_of(ecp, "last_LUT4"), "TRELLIS_COMB X19Y8 SLICEA.K0 u_edge blinky.v:26");
    const Floorplan mem = plan_of("a memory's", R"({"creator": "Next Generation Place and Route", "modules": {"top": {"settings": {"arch.type": "hx1k"}, "cells": {
        "u_ram.mem.0.0_RAM": {"type": "ICESTORM_RAM", "attributes": {"NEXTPNR_BEL": "X3/Y5/ram"}},
        "u_fir.p_SB_DFF_Q_DFFLC": {"type": "ICESTORM_LC", "attributes": {"NEXTPNR_BEL": "X1/Y1/lc0", "src": "fir.v:24.5-24.9|/usr/share/yosys/ice40/ff_map.v:2.51"}},
        "u_fir.p_SB_DFF_Q_D_SB_LUT4_O_LC": {"type": "ICESTORM_LC", "attributes": {"NEXTPNR_BEL": "X1/Y1/lc1", "src": "/usr/share/yosys/ice40/cells_map.v:6.21"}}}, "netnames": {}}}})");
    check("a block RAM: the memory it is of, to be looked for", floorplan_cell_words(mem, 0), "mem.0.0_RAM \xC2\xB7 u_ram \xC2\xB7 its signal mem \xC2\xB7 ICESTORM_RAM \xC2\xB7 X3/Y5 ram");
    check("a LUT whose net has another name: as its signal's register says", floorplan_cell_words(mem, 2), "p_SB_DFF_Q_D_SB_LUT4_O_LC \xC2\xB7 u_fir \xC2\xB7 fir.v:24 (its signal p) \xC2\xB7 ICESTORM_LC \xC2\xB7 X1/Y1 lc1");
    check("Vivado's", cell_of(art, "rose_i_1"), "LUT2 X4Y3 SLICE_X2Y6/B6LUT u_edge /work/blinky.v:29");
    check("a cell in words", floorplan_cell_words(art, floorplan_find(art, "rose_i_1", kFpNone)), "rose_i_1 \xC2\xB7 u_edge (edges) \xC2\xB7 blinky.v:29 \xC2\xB7 LUT2 \xC2\xB7 CLBLM_R_X3Y6 SLICE_X2Y6/B6LUT");
    check("a signal's source, said to be that", floorplan_cell_words(ecp, floorplan_find(ecp, "last_LUT4", kFpNone)).find("blinky.v:26 (its signal last)") != std::string::npos);

    // An Artix-7's by nextpnr-xilinx: a routed cell's place is its site's name on the chip, whose tile the routes tell.
    const Floorplan xc7 = plan_of("the Artix by nextpnr", slurp(dir + "/artix7.json")), bare = plan_of("the same, not routed", slurp(dir + "/artix7-noroute.json"));
    check("it, as large as what is on it", size_of(xc7), "  115x153 down 4 logic 3 I/O 12 routing 1 clocks and others");
    check("its modules", modules_of(xc7), "(top)::49 u_count::39 u_edge::3 ");
    check("not routed: the same cells", modules_of(bare), modules_of(xc7));
    std::string apart;
    for (const FpCell& c : xc7.cells) {
        const auto it = bare.by_name.find(c.name);
        const u32 b = it == bare.by_name.end() ? kFpNone : it->second;
        if (b == kFpNone || place(bare, bare.cells[b].tile) != place(xc7, c.tile) || bare.cells[b].slot != c.slot) apart += c.name + " ";
    }
    check("on the same tiles, whose places nextpnr said itself", apart, "");
    check("a register, by its site", cell_of(xc7, "u_edge.$auto$ff.cc:338:slice$1112"), "SLICE_FFX X10Y139 SLICE_X0Y16/CFF u_edge blinky.v:26");
    check("a pin", cell_of(xc7, "led"), "PAD X0Y152 IOB_X0Y3/IOB33S.PAD  blinky.v:4");
    check("a LUT nextpnr put before a carry chain: the chain's module", floorplan_cell_words(xc7, floorplan_find(xc7, "n[7]$LUT$", kFpNone)), "n[7]$LUT$u_count.$auto$alu\xE2\x80\xA6"
          "ED_CARRY4$$S[3] \xC2\xB7 u_count \xC2\xB7 blinky.v:7 (its signal n) \xC2\xB7 SLICE_LUTX \xC2\xB7 X10/Y146 SLICE_X0Y9/D6LUT");
    check("a LUT named after nothing: what it feeds", floorplan_cell_words(xc7, floorplan_find(xc7, "u_edge.$abc$", kFpNone)), "$abc$58337$lut$aiger$o1 \xC2\xB7 u_edge \xC2\xB7 blinky.v:24 (by what it feeds) \xC2\xB7 SLICE_LUTX \xC2\xB7 X10/Y139 SLICE_X0Y16/A5LUT");
    check("its fullest tile, of the wires an INT tile starts", floorplan_tile_words(xc7, floorplan_fullest(xc7, FpShow::kCongestion, 1).at(0), FpShow::kCongestion), "X11/Y145 \xC2\xB7 0 of 34 wires across (0%) \xC2\xB7 3 of 68 wires up and down (4%)");

    // The routing: the wires that leave a tile, of those it has.
    check("the wires a tile has", std::to_string(ice.most_across) + " " + std::to_string(ecp.most_up) + " " + std::to_string(art.most_across) + " " + std::to_string(art.most_up), "14 32 5 7");
    const std::vector<u32> full = floorplan_fullest(art, FpShow::kCongestion, 2), up = floorplan_fullest(art, FpShow::kUp, 1);
    check("the fullest tile", full.size() == 2 ? floorplan_tile_words(art, full[0], FpShow::kCongestion) : "none", "INT_L_X2Y3 \xC2\xB7 2 of 5 wires across (40%) \xC2\xB7 1 of 7 wires up and down (14%)");
    check("one way only", floorplan_tile_words(art, full.at(0), FpShow::kUp), "INT_L_X2Y3 \xC2\xB7 1 of 7 wires up and down (14%)");
    check("the fullest up and down", up.size() == 1 && floorplan_full(art, up[0], FpShow::kUp) > 0.14);
    const u32 slice = art.cells[floorplan_find(art, "n_reg[0]", kFpNone)].tile;
    check("a logic tile's: its neighbour's, where routing has tiles of its own", art.tiles[floorplan_routing_tile(art, slice)].name, "INT_L_X2Y3");
    check("and its cells said", floorplan_tile_words(art, slice, FpShow::kAcross), "INT_L_X2Y3 \xC2\xB7 2 of 5 wires across (40%) \xC2\xB7 u_count 7 cells");
    for (const auto& [name, want] : {std::pair{"H02W0701", FpWire::kAcross}, {"V06S0103", FpWire::kUp}, {"H00L0000", FpWire::kAcross}, {"sp4_h_r_12", FpWire::kAcross}, {"sp12_v_b_3", FpWire::kUp},
                                     {"EE4BEG2", FpWire::kAcross}, {"WR1BEG_S0", FpWire::kAcross}, {"NE6BEG0", FpWire::kUp}, {"LV_L0", FpWire::kUp}, {"LH12", FpWire::kAcross}, {"EE4_W_BEG3", FpWire::kAcross},
                                     {"EE4END2", FpWire::kNot}, {"IMUX_L8", FpWire::kNot}, {"LOGIC_OUTS3", FpWire::kNot}, {"local_g0_1", FpWire::kNot}, {"F5", FpWire::kNot}, {"", FpWire::kNot}})
        check(std::string("the wire ") + name, floorplan_wire(name) == want);

    // A chip blit has no row for: as large as what is placed on it, its fullest tile the measure.
    std::string other = slurp(dir + "/ecp5.json");
    for (size_t at = 0; (at = other.find("lfe5u_25f", at)) != std::string::npos;) other.replace(at, 9, "lfe5u_99f");
    const Floorplan unknown = plan_of("an unknown chip", other);
    check("an unknown chip: as far as its last cell", std::to_string(unknown.w) + "x" + std::to_string(unknown.h) + (unknown.most_known ? " known" : ""), "73x34");
    check("its cells all there", std::to_string(unknown.cells.size()), "38");
    check("its fullest tile, said against the most", floorplan_tile_words(unknown, floorplan_fullest(unknown, FpShow::kUp, 1).at(0), FpShow::kUp).find(" wires, the most is ") != std::string::npos);

    // Modules in modules: what is coloured at a depth.
    std::string deep = "blit-floorplan 1\r\ntool\tby hand\r\ndevice\tchip\r\nup\t1\r\n";
    for (int y = 0; y < 6; ++y) {
        deep += "tile\t0\t" + std::to_string(y) + "\tCLBLL_L\tL" + std::to_string(y) + "\tS" + std::to_string(y) + "\r\n";
        deep += "tile\t2\t" + std::to_string(y) + "\tCLBLL_L\tR" + std::to_string(y) + "\tT" + std::to_string(y) + "\r\n";
    }
    deep += "tile\t1\t0\tBRAM_L\tRAM\tRAMB36_X0Y0\r\nmodule\tcpu/alu\talu\r\nmodule\tcpu\tcpu\r\nmodule\tuart/tx\tsend\r\n";
    for (const char* c : {"cpu/alu/a\tL0\tS0", "cpu/alu/b\tL0\tS0", "cpu/pc\tL1\tS1", "uart/tx/q\tR5\tT5", "led\tR0\tT0", "ram\tRAM\tRAMB36_X0Y0"}) deep += "cell\t" + std::string(c) + (c[8] == 'b' ? "\tX.BFF" : "\tX.AFF") + "\tFDRE\t\t\r\n";
    const Floorplan d = plan_of("a design by hand", deep);
    check("parents made that were not named, dots between them", modules_of(d), "(top)::6 cpu:cpu:3 cpu.alu:alu:2 uart::1 uart.tx:send:1 ");
    auto groups = [&](u32 depth) {
        std::string out;
        for (const FpGroup& g : floorplan_groups(d, depth)) out += (g.module ? d.modules[g.module].path : "(top)") + " " + std::to_string(g.cells) + " ";
        return out;
    };
    check("coloured at the first depth", groups(1), "cpu 3 (top) 2 uart 1 ");
    check("one deeper", groups(2), "(top) 2 cpu.alu 2 cpu 1 uart.tx 1 ");
    check("its depth, and where to start", std::to_string(floorplan_depth(d)) + " " + std::to_string(floorplan_first_depth(d)), "2 1");
    const u32 l0 = d.cells[0].tile, r0 = d.cells[4].tile, ram = d.cells[5].tile;
    check("a block RAM takes five rows, up from its own", std::to_string(d.tiles[ram].tall) + " " + (d.tiles[d.at(1, 4)].owner == ram ? "owned" : "free") + " " + (d.tiles[d.at(1, 5)].owner == kFpNone ? "free" : "owned"), "5 owned free");
    check("the next tile with cells: right", place(d, floorplan_next(d, l0, 1, 0)), "X1Y0");
    check("up (y counts up)", place(d, floorplan_next(d, l0, 0, -1)), "X0Y1");
    check("down: none", place(d, floorplan_next(d, l0, 0, 1)), "none");
    check("up, over the empty ones", place(d, floorplan_next(d, r0, 0, -1)), "X2Y5");
    const u32 first = floorplan_find(d, "CPU", kFpNone), next = floorplan_find(d, "cpu", first);
    check("found by module, any case; then the next", d.cells.at(first).name + " " + d.cells.at(next).name, "cpu/alu/a cpu/alu/b");
    check("nothing found", floorplan_find(d, "dsp", kFpNone) == kFpNone && floorplan_find(d, "", kFpNone) == kFpNone);

    // A timing path's cells, by the tool's own report.
    const std::vector<TimingPath> paths = timing_paths(slurp(dir + "/ice40.report.json"));
    u32 missing = 9;
    const std::vector<u32> cells = paths.empty() ? std::vector<u32>() : floorplan_path(ice, paths[0], &missing);
    check("nextpnr's worst path: from its first cell to its last, none missing", cells.size() > 2 && !missing ? ice.cells[cells.front()].name + " " + ice.cells[cells.back()].name : std::to_string(cells.size()) + ", " + std::to_string(missing) + " missing",
          "u_count.n_SB_DFF_Q_10_D_SB_LUT4_O_LC led_SB_LUT4_I2_LC");
    const std::vector<TimingPath> late = timing_paths(slurp(dir + "/artix7.report.json"));
    const std::vector<u32> on = late.empty() ? std::vector<u32>() : floorplan_path(xc7, late[0], &missing);
    check("an Artix-7's: its cells found, none missing", std::to_string(on.size()) + ", " + std::to_string(missing) + " missing", "6, 0 missing");
    std::string from;
    for (const TimingHop& h : late.empty() ? std::vector<TimingHop>() : late[0].hops) from += h.net ? (h.source.empty() ? "- " : h.source + " ") : "";
    check("its nets' places in the sources, not in yosys's", from, "blinky.v:7.17-7.18 - - - - ");
    FpgaResults use;
    check("its use and its clock", fpga_results_take("report.json", slurp(dir + "/artix7.report.json"), &use) ? fpga_results_words(use, nullptr) : "none", "clk 488.8 MHz, slack +7.95 ns \xC2\xB7 LUT 0.06%, FF 0.03%");
    FpgaResults big;
    fpga_results_take("report.json", R"({"utilization": {"RAMB18E1": {"available": 100, "used": 0}, "RAMB36E1": {"available": 50, "used": 5}, "SLICE_LUTX": {"available": 20800, "used": 2080}, "SLICE_FFX": {"available": 41600, "used": 0}}})", &big);
    check("block RAMs of the second size alone", fpga_results_words(big, nullptr), "LUT 10%, FF 0%, BRAM 10%");
    TimingPath v;
    v.from = "u_count/n_reg[3]/C", v.to = "u_edge/rose_reg/D";
    for (const char* pin : {"u_count/n_reg[3]/Q", "u_count/n[3]", "u_edge/gone/I0", "u_edge/rose_i_1/O"}) {
        TimingHop h;
        h.name = pin, h.net = v.hops.size() == 1;
        v.hops.push_back(h);
    }
    std::string names;
    for (const u32 c : floorplan_path(art, v, &missing)) names += art.cells[c].name + " ";
    check("Vivado's, by pins: each cell once, one not placed counted", names + std::to_string(missing), "u_count/n_reg[3] u_edge/rose_i_1 u_edge/rose_reg 1");

    // What is not one, and what is damaged.
    check("told by name and start", floorplan_file("b/top.json", slurp(dir + "/ice40.json")) && floorplan_file("x.floorplan", deep) && !floorplan_file("x.txt", deep));
    auto why = [](const std::string& text) {
        Floorplan p;
        std::string w;
        return floorplan_read(text, &p, &w) ? "read" : w;
    };
    check("yosys's netlist is not a placed design", !floorplan_file("top.json", R"({"creator": "Yosys 0.66", "modules": {}})"));
    check("nor is any other text", why("hello"), "not a placed design blit reads (nextpnr's --write FILE.json, a chip's DEF, or a .floorplan)");
    check("a tile with no place", why("blit-floorplan 1\ntile\tx\t2\tINT_L\tA\t\n"), "line 2: a tile's place is not two numbers");
    check("one too far", why("blit-floorplan 1\ntile\t0\t4000000000\tINT_L\tA\t\n"), "line 2: a tile's place is not two numbers");
    check("a cell nowhere", why("blit-floorplan 1\ntile\t0\t0\tINT_L\tA\t\ncell\ta\tB\tS\tAFF\tFDRE\n"), "line 3: a cell in a tile that is not named before it");
    check("a cell where none can be", why("blit-floorplan 1\ntile\t0\t0\tINT_L\tA\t\ntile\t1\t0\tVBRK\tB\t\ncell\ta\tB\tS\tAFF\tFDRE\n"), "a is in a tile with no place for a cell");
    check("no tiles at all", why("blit-floorplan 1\n"), "it names no tile with a place for a cell");
    const std::string cut = slurp(dir + "/ice40.json");
    check("nextpnr's cut short: not read", why(cut.substr(0, cut.size() / 2)) != "read");

    // Drawn: every view of each, a tile and a cell found again under their middles.
    DiagramFont font;  // (not opened: no words)
    FloorplanStyle st;
    st.font = &font;
    for (const Floorplan* p : {&ice, &ecp, &art, &xc7, &d}) {
        FloorplanShown shown;
        shown.tile = p->cells[0].tile, shown.cell = 0;
        for (const FpShow show : {FpShow::kModules, FpShow::kCongestion, FpShow::kAcross, FpShow::kUp}) {
            shown.show = show;
            FloorplanAt at;
            const RasterImage img = floorplan_draw(*p, shown, st, &at);
            check(p->device + " drawn", img.w() > 300 && img.h() > 200 && at.tile > 0 && at.scale > 0);
            u32 wrong = 0;
            for (u32 c = 0; c < p->cells.size(); ++c) {
                const RasterPoint m = floorplan_middle(*p, at, p->cells[c].tile, c);
                u32 cell = kFpNone;
                wrong += floorplan_hit(*p, at, m.x, m.y, &cell) != p->cells[c].tile || cell != c;
            }
            check(p->device + ": each cell under its own middle", std::to_string(wrong) + " wrong", "0 wrong");
            u32 none = 0;
            check(p->device + ": nothing beside the chip", floorplan_hit(*p, at, -5, -5, &none) == kFpNone && none == kFpNone);
        }
    }
    return failed != 0;
}
