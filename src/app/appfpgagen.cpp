// What blit writes into an FPGA design's sources for you:
//   - "Mark for debug": (* mark_debug = "true" *) on the declaration of the
//     signal at the cursor (taken off again where it is there), and "Set up
//     an ILA for the signals marked for debug": a Tcl script the build
//     sources after synth_design that makes an ILA of every net Vivado has
//     marked, its probes each a signal's bits;
//   - testbenches: "Write a testbench for a module…" (its ports as signals,
//     its clock and reset driven, its waves written), and a mark in the
//     gutter beside each testbench module that runs it ("Run this
//     testbench"), with Icarus, Verilator or Vivado's xsim, its waves opened
//     as a simulation's are when it ends;
//   - "Make a clock (MMCM)…": a 7-series MMCM's dividers and multiplier
//     worked out for the frequencies asked for, within the part's limits,
//     written as a module of its own and an instance of it at the cursor;
//   - "Regenerate the IP (.xci)": the project's IP's output products made
//     again by Vivado in batch mode;
//   - "Import a Vivado project (.xpr)…": its sources, constraints, IP, part
//     and tops read, and written as a file list, a non-project build.tcl
//     and the Build tab's tasks (that build, the project's own runs, and
//     the testbench in xsim).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>

#include "appfpgagen.hpp"
#include "apphdlvhdl.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "svconfig.hpp"

namespace blit {

struct FpgaGenFeature::FpgaGenUi {
    // Each open source's testbench modules, by the line their `module` is
    // on (from 0), kept until its text changes.
    struct Benches {
        u64 rev = ~0ull;
        std::vector<std::pair<u32, std::string>> at;
    };
    std::map<u64, Benches> benches;
};

namespace {

bool hdl_source(const std::string& path) { return path.ends_with(".sv") || path.ends_with(".v"); }

bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

constexpr std::string_view kMark = "(* mark_debug = \"true\" *) ";

// A module that is a testbench: written with no ports (`module tb;`,
// `module tb();`, its parameters allowed), in a file that has an
// `initial` (what drives it). Each such module's line (from 0) and name.
std::vector<std::pair<u32, std::string>> testbenches(std::string_view text) {
    std::vector<std::pair<u32, std::string>> out;
    if (text.find("initial") == std::string_view::npos) return out;
    u32 line = 0;
    for (size_t at = 0; at < text.size(); ++line) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        const size_t start = at;
        at = nl + 1;
        size_t i = l.find_first_not_of(" \t");
        if (i == std::string_view::npos || l.compare(i, 7, "module ") != 0) continue;
        i += 7;
        while (i < l.size() && l[i] == ' ') ++i;
        if (l.compare(i, 10, "automatic ") == 0) i += 10;
        const size_t b = i;
        while (i < l.size() && ident_char(l[i])) ++i;
        if (i == b) continue;
        const std::string name(l.substr(b, i - b));
        // (what follows the name, over lines: a #( ... ) of parameters skipped, then ; or () ;)
        size_t k = start + i;
        auto skip = [&] {
            while (k < text.size() && std::isspace(static_cast<unsigned char>(text[k]))) ++k;
        };
        skip();
        if (k + 1 < text.size() && text[k] == '#' && text[k + 1] == '(') {
            int depth = 0;
            for (++k; k < text.size(); ++k) {
                if (text[k] == '(') ++depth;
                else if (text[k] == ')' && --depth == 0) break;
            }
            ++k;
            skip();
        }
        if (k < text.size() && text[k] == '(') {
            ++k;
            skip();
            if (k >= text.size() || text[k] != ')') continue;
            ++k;
            skip();
        }
        if (k < text.size() && text[k] == ';') out.emplace_back(line, name);
    }
    return out;
}

// The word at (or just before) a column of a line.
std::string word_at(std::string_view l, size_t col, size_t* from = nullptr) {
    if (col > l.size()) col = l.size();
    size_t b = col, e = col;
    if (b == l.size() || !ident_char(l[b])) {
        if (b == 0 || !ident_char(l[b - 1])) return {};
    }
    while (b > 0 && ident_char(l[b - 1])) --b;
    while (e < l.size() && ident_char(l[e])) ++e;
    if (from) *from = b;
    return std::string(l.substr(b, e - b));
}

// A path as a command run in `dir` names it: from there, where it is under it.
std::string from_dir(const std::string& path, const std::string& dir) {
    if (path.size() > dir.size() + 1 && path.starts_with(dir) && path[dir.size()] == '/') return path.substr(dir.size() + 1);
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

// A 7-series MMCM (MMCME2_BASE) for the -1 speed grade: what it is set to,
// and what it gives.
struct Mmcm {
    int d = 1;                 // DIVCLK_DIVIDE
    double m = 0;              // CLKFBOUT_MULT_F (eighths)
    std::vector<double> o;     // CLKOUTn_DIVIDE (CLKOUT0's in eighths, the others whole)
    std::vector<double> got;   // the frequencies they give, MHz
    double vco = 0;
};

// Its settings for `in` MHz in and the frequencies asked for out (seven at
// most), within the -1 grade's limits (DS181: the VCO 600 to 1200 MHz, the
// phase detector 10 to 450, the input 10 to 800, M 2 to 64 in eighths, D 1
// to 106, O 1 to 128, CLKOUT0's in eighths from 2): the one whose outputs
// are nearest those asked for, then with the highest VCO (the least
// jitter). False (and why) where none can be.
bool mmcm_solve(double in, const std::vector<double>& want, Mmcm* best, std::string* why) {
    if (in < 10 || in > 800) return *why = "the input must be 10 to 800 MHz", false;
    if (want.empty() || want.size() > 7) return *why = "one to seven outputs", false;
    for (const double f : want)
        if (f < 4.69 || f > 800) return *why = "each output must be 4.69 to 800 MHz", false;
    double best_err = 1e30;
    bool found = false;
    for (int d = 1; d <= 106; ++d) {
        const double pfd = in / d;
        if (pfd < 10) break;
        if (pfd > 450) continue;
        for (int m8 = 16; m8 <= 512; ++m8) {
            const double vco = pfd * m8 / 8.0;
            if (vco < 600) continue;
            if (vco > 1200) break;
            Mmcm c;
            c.d = d, c.m = m8 / 8.0, c.vco = vco;
            double err = 0;
            for (size_t i = 0; i < want.size(); ++i) {
                double o = 0;
                if (i == 0) {  // (eighths, from 2; 1 whole)
                    o = std::round(vco / want[i] * 8) / 8;
                    if (o < 2) o = vco / want[i] < 1.5 ? 1 : 2;
                } else {
                    o = std::round(vco / want[i]);
                }
                o = std::clamp(o, 1.0, 128.0);
                c.o.push_back(o);
                c.got.push_back(vco / o);
                err += std::fabs(vco / o - want[i]) / want[i];
            }
            if (err < best_err - 1e-9 || (std::fabs(err - best_err) <= 1e-9 && vco > best->vco)) {
                best_err = err;
                *best = std::move(c);
                found = true;
            }
        }
    }
    if (!found) return *why = "no setting reaches the VCO's 600 to 1200 MHz from " + std::to_string(in) + " MHz", false;
    return true;
}

std::string mhz(double f) {
    char b[32];
    std::snprintf(b, sizeof b, "%.4f", f);
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

std::string eighths(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", v);
    return b;
}

// The module for those settings: the clock in, a reset, each output through
// a global buffer, and locked.
std::string mmcm_module(const std::string& name, double in, const std::vector<double>& want, const Mmcm& c) {
    std::string s = "// " + name + ": " + mhz(in) + " MHz in; out";
    for (size_t i = 0; i < c.got.size(); ++i) s += (i ? ", " : " ") + mhz(c.got[i]) + " MHz" + (std::fabs(c.got[i] - want[i]) > 1e-6 ? " (" + mhz(want[i]) + " asked)" : "");
    s += ".\n// A 7-series MMCM (written by blit's \"Make a clock\"): D " + std::to_string(c.d) + ", M " + eighths(c.m) + ", the VCO at " + mhz(c.vco) +
         " MHz (-1 grade: 600 to 1200).\n`timescale 1ns / 1ps\nmodule " + name + " (\n    input  wire clk_in,  // " + mhz(in) + " MHz\n    input  wire reset,   // high: the MMCM held in reset\n";
    for (size_t i = 0; i < c.got.size(); ++i) s += "    output wire clk_out" + std::to_string(i) + ",  // " + mhz(c.got[i]) + " MHz\n";
    s += "    output wire locked\n);\n    wire fb;\n";
    for (size_t i = 0; i < c.got.size(); ++i) s += "    wire clk" + std::to_string(i) + "_mmcm;\n";
    char period[32];
    std::snprintf(period, sizeof period, "%.3f", 1000.0 / in);
    s += "\n    MMCME2_BASE #(\n        .BANDWIDTH(\"OPTIMIZED\"),\n        .CLKIN1_PERIOD(" + std::string(period) + "),\n        .DIVCLK_DIVIDE(" + std::to_string(c.d) +
         "),\n        .CLKFBOUT_MULT_F(" + eighths(c.m) + "),\n        .CLKFBOUT_PHASE(0.0)";
    for (size_t i = 0; i < c.got.size(); ++i) {
        const std::string n = std::to_string(i);
        s += ",\n        .CLKOUT" + n + (i == 0 ? "_DIVIDE_F(" + eighths(c.o[i]) + ")" : "_DIVIDE(" + std::to_string(static_cast<int>(c.o[i])) + ")") + ",\n        .CLKOUT" + n +
             "_DUTY_CYCLE(0.5),\n        .CLKOUT" + n + "_PHASE(0.0)";
    }
    s += "\n    ) mmcm (\n        .CLKIN1(clk_in),\n        .RST(reset),\n        .PWRDWN(1'b0),\n        .CLKFBIN(fb),\n        .CLKFBOUT(fb),\n        .CLKFBOUTB(),\n";
    for (size_t i = 0; i < 7; ++i) {
        const std::string n = std::to_string(i);
        s += "        .CLKOUT" + n + "(" + (i < c.got.size() ? "clk" + n + "_mmcm" : std::string()) + "),\n";
        if (i < 4) s += "        .CLKOUT" + n + "B(),\n";
    }
    s += "        .LOCKED(locked)\n    );\n\n";
    for (size_t i = 0; i < c.got.size(); ++i) s += "    BUFG bufg" + std::to_string(i) + " (.I(clk" + std::to_string(i) + "_mmcm), .O(clk_out" + std::to_string(i) + "));\n";
    s += "endmodule\n";
    return s;
}

}  // namespace

// ---------------------------------------------------------------- mark_debug

// "Mark for debug": the declaration of the signal at the cursor (in the
// module around it) given (* mark_debug = "true" *), before the statement
// that declares it; where it has it already, it is taken off.
void FpgaGenFeature::hdl_mark_debug() {
    Doc* d = docs_.front_doc();
    if (!d || d->read_only || !hdl_source(d->ed.path)) return status_.notify("Mark a signal in a Verilog or SystemVerilog source", 1);
    Editor& ed = d->ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const std::string here = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
    const std::string word = word_at(here, ed.cursor() - ed.buf.line_start(line));
    if (word.empty()) return status_.notify("Put the cursor on a signal's name", 1);
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    const std::string full = full_path(ed.path);
    const HdlModule* in = nullptr;
    if (ix)
        for (const auto& [n, m] : ix->modules)
            if (m.at.file == full && m.at.line <= line + 1 && (!in || m.at.line > in->at.line)) in = &m;
    if (!in) return status_.notify("The cursor is in no module the design's index has", 1);
    const auto s = in->signals.find(word);
    if (s == in->signals.end() || s->second.file != full) return status_.notify(in->name + " declares no " + word, 1);
    const u64 dl = s->second.line - 1;
    const u64 ls = ed.buf.line_start(dl);
    const std::string decl = ed.buf.text(ls, ed.line_end(dl) - ls);
    const size_t name_col = std::min<size_t>(s->second.col ? s->second.col - 1 : 0, decl.size());
    // (the statement the name is in: after the last ; before it on its line)
    const size_t semi = decl.rfind(';', name_col);
    size_t st = decl.find_first_not_of(" \t", semi == std::string::npos ? 0 : semi + 1);
    if (st == std::string::npos || st > name_col) st = name_col;
    if (const size_t had = decl.rfind("(* mark_debug", name_col); had != std::string::npos && (semi == std::string::npos || had > semi)) {
        size_t end = decl.find("*)", had);
        if (end == std::string::npos) return;
        end += 2;
        while (end < decl.size() && decl[end] == ' ') ++end;
        ed.replace(ls + had, ls + end, "");
        status_.redraw();
        return status_.notify(word + " is no longer marked for debug");
    }
    ed.replace(ls + st, ls + st, std::string(kMark));
    status_.redraw();
    status_.notify(word + " marked for debug" + (decl.find(',', name_col) != std::string::npos || decl.rfind(',', name_col) != std::string::npos ? " (with the others its line declares)" : ""));
}

// "Set up an ILA for the signals marked for debug": ila.tcl beside the
// build's script, which makes an ILA of every net marked (a probe each
// signal, its bits in order) sampled on the clock of the port asked for;
// and build.tcl, where it has a synth_design, made to source it after that
// and to write the probes file (.ltx) after its bitstream, in its tab.
void FpgaGenFeature::hdl_ila_setup() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1);
    // (the top's clock input: one named clk, clock, ...; else clk)
    std::string clock = "clk";
    if (const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now())
        for (const std::string& top : ix->tops)
            if (const auto m = ix->modules.find(top); m != ix->modules.end())
                if (const auto p = std::ranges::find_if(m->second.ports, [](const HdlPort& x) { return x.dir == "input" && (x.name.find("clk") != std::string::npos || x.name.find("clock") != std::string::npos); });
                    p != m->second.ports.end() && clock == "clk")
                    clock = p->name;
    const std::string dir = *root;
    status_.ask("The clock port the ILA samples on", clock, [this, dir](const std::string& typed) {
        std::string clk = typed;
        while (!clk.empty() && clk.back() == ' ') clk.pop_back();
        while (!clk.empty() && clk.front() == ' ') clk.erase(0, 1);
        if (clk.empty() || !std::ranges::all_of(clk, [](char c) { return ident_char(c) || c == '[' || c == ']'; })) return status_.notify("A port's name, such as clk", 1);
        std::string tcl = R"(# An ILA on the nets marked (* mark_debug = "true" *) in the sources (blit's
# "Set up an ILA for the signals marked for debug"): source it after
# synth_design. Each marked signal is a probe, its bits in order; the ILA
# samples on @CLK@'s clock and keeps DEPTH samples.
set depth 1024
set marked [get_nets -quiet -hierarchical -filter {MARK_DEBUG == 1}]
if {[llength $marked] == 0} {
    puts "ila.tcl: no net is marked for debug, so no ILA"
    return
}
set probes [dict create]
foreach net [lsort -dictionary $marked] {
    regsub {\[[0-9]+\]$} $net {} signal
    dict lappend probes $signal $net
}
set clk [get_nets -quiet @CLK@_IBUF_BUFG]
if {[llength $clk] == 0} {
    set clk [lindex [get_nets -of_objects [get_pins -filter {DIRECTION == OUT} -of_objects [get_cells -hierarchical -filter {REF_NAME =~ BUFG*}]]] 0]
}
create_debug_core u_ila_0 ila
set_property C_DATA_DEPTH $depth [get_debug_cores u_ila_0]
set_property C_TRIGIN_EN false [get_debug_cores u_ila_0]
set_property C_TRIGOUT_EN false [get_debug_cores u_ila_0]
set_property C_INPUT_PIPE_STAGES 0 [get_debug_cores u_ila_0]
set_property C_ADV_TRIGGER false [get_debug_cores u_ila_0]
set_property ALL_PROBE_SAME_MU true [get_debug_cores u_ila_0]
set_property ALL_PROBE_SAME_MU_CNT 1 [get_debug_cores u_ila_0]
set_property port_width 1 [get_debug_ports u_ila_0/clk]
connect_debug_port u_ila_0/clk $clk
set i 0
dict for {signal nets} $probes {
    if {$i > 0} { create_debug_port u_ila_0 probe }
    set_property port_width [llength $nets] [get_debug_ports u_ila_0/probe$i]
    set_property PROBE_TYPE DATA_AND_TRIGGER [get_debug_ports u_ila_0/probe$i]
    connect_debug_port u_ila_0/probe$i $nets
    incr i
}
puts "ila.tcl: an ILA of $i probes ([dict keys $probes]) on $clk"
)";
        for (size_t at; (at = tcl.find("@CLK@")) != std::string::npos;) tcl.replace(at, 5, clk);
        std::string err;
        const std::string script = dir + "/build.tcl";
        std::string build;
        const bool has_build = fs_read(script, &build, 1 << 20);
        const std::string out = dir + "/ila.tcl";
        if (!fs_write(out, tcl, &err)) return status_.notify("Could not write " + out + ": " + err, 1);
        if (!has_build || build.find("synth_design") == std::string::npos) return status_.notify("Written: ila.tcl (source it after synth_design, and write_debug_probes after the bitstream)");
        if (build.find("ila.tcl") != std::string::npos) return status_.notify("Written: ila.tcl (build.tcl sources it already)");
        if (!docs_.open_file(script.c_str(), true)) return;
        Editor& ed = docs_.front_doc()->ed;
        const std::string text = ed.buf.text(0, ed.buf.size());
        // (after the synth_design line; the probes file after write_bitstream's, named as the bitstream is)
        std::vector<std::pair<u64, std::string>> adds;
        u32 line = 0;
        for (size_t at = 0; at < text.size(); ++line) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            const std::string l = text.substr(at, nl - at);
            at = nl + 1;
            const size_t w = l.find_first_not_of(" \t");
            if (w == std::string::npos) continue;
            const std::string ind = l.substr(0, w);
            if (l.compare(w, 12, "synth_design") == 0) adds.emplace_back(line + 1, ind + "source ila.tcl\n");
            if (l.compare(w, 15, "write_bitstream") == 0 && text.find("write_debug_probes") == std::string::npos) {
                std::string bit = l.substr(l.rfind(' ') + 1);
                if (bit.ends_with(".bit")) bit.replace(bit.size() - 4, 4, ".ltx");
                else bit = "build/top.ltx";
                adds.emplace_back(line + 1, ind + "write_debug_probes -force " + bit + "\n");
            }
        }
        for (auto it = adds.rbegin(); it != adds.rend(); ++it) {  // (from the end, so the lines before stay where they are)
            const u64 at = it->first < ed.buf.line_count() ? ed.buf.line_start(it->first) : ed.buf.size();
            const bool nl = at == ed.buf.size() && at > 0 && ed.buf.text(at - 1, 1) != "\n";
            ed.replace(at, at, (nl ? "\n" : "") + it->second);
        }
        if (!adds.empty()) ed.move_to(ed.buf.line_start(adds.front().first), false);
        docs_.cursor_shown();
        status_.redraw();
        status_.notify("Written: ila.tcl, and build.tcl sources it after synth_design (unsaved)");
    });
}

// ---------------------------------------------------------------- testbenches

// "Write a testbench for a module…": the design's modules to choose from
// (those that are not testbenches); the one chosen gets MODULE_tb, in tb/
// where the project has one, else beside its source: its parameters as
// localparams, its ports as signals of their widths, a clock toggling
// every 5 ns where it has a clock input and a reset held for two of its
// edges where it has one, its inputs 0, its waves written to build/, and
// the place for its checks. It is added to the file list where there is
// one, and opened.
void FpgaGenFeature::hdl_testbench() {
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog or VHDL modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::vector<std::string> names, items;
    for (const auto& [name, m] : ix->modules) {
        if (m.ports.empty()) continue;
        std::string ports;
        for (const HdlPort& p : m.ports) ports += (ports.empty() ? "" : ", ") + p.name;
        names.push_back(name);
        items.push_back(name + "  (" + ports + ")");
    }
    if (names.empty()) return status_.notify("The design's modules all have no ports", 1);
    status_.choose("Write a testbench for", std::move(items), [this, names, ix](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        const HdlModule& m = ix->modules.at(names[static_cast<size_t>(i)]);
        const bool sv = m.at.file.ends_with(".sv");
        const std::string* root = workspace_.open_folder();
        const std::string src_dir = parent_of(m.at.file);
        std::string dir = src_dir;
        if (root && !is_remote(*root) && fs_kind(*root + "/tb") == 2) dir = *root + "/tb";
        else if (fs_kind(parent_of(src_dir) + "/tb") == 2) dir = parent_of(src_dir) + "/tb";
        const std::string tb = m.name + "_tb", path = dir + "/" + tb + (m.vhdl ? ".vhd" : sv ? ".sv" : ".v");
        if (fs_kind(path) == 1) {
            docs_.open_file(path.c_str(), true);
            return status_.notify(path.substr(path.rfind('/') + 1) + " is there already: opened");
        }
        auto is_clock = [](const std::string& n) { return n == "clk" || n == "clock" || n.starts_with("clk_") || n.ends_with("_clk") || n == "aclk" || n.ends_with("clk_i"); };
        auto is_reset = [](const std::string& n) { return n.starts_with("rst") || n.starts_with("reset") || n.ends_with("_rst") || n.ends_with("_rst_n") || n == "aresetn" || n.ends_with("resetn"); };
        auto low = [](const std::string& n) { return n.ends_with("_n") || n.ends_with("n_i") || n.ends_with("resetn") || n == "aresetn"; };
        const HdlPort* clk = nullptr;
        const HdlPort* rst = nullptr;
        for (const HdlPort& p : m.ports) {
            if (p.dir != "input" || !p.range.empty()) continue;
            if (!clk && is_clock(p.name)) clk = &p;
            else if (!rst && is_reset(p.name)) rst = &p;
        }
        // (an entity's: VHDL's, GHDL's or nvc's to run; its waves where "Run this testbench" writes them)
        std::string s = m.vhdl ? vhdl_testbench_text(m, tb, clk ? clk->name : std::string(), rst ? rst->name : std::string(), rst && low(rst->name)) : std::string();
        if (!m.vhdl) {
        const std::string var = sv ? "logic" : "reg", net = sv ? "logic" : "wire";
        s = "// A testbench for " + m.name + " (written by blit): its clock and reset driven and its inputs 0;\n"
                        "// its waves in build/" + tb + ".vcd. Its checks go where it says.\n`timescale 1ns / 1ps\nmodule " + tb + ";\n";
        size_t w = 0;
        for (const HdlParam& p : m.params)
            if (!p.local) w = std::max(w, p.name.size());
        for (const HdlParam& p : m.params)
            if (!p.local) s += "    localparam " + p.name + std::string(w - p.name.size(), ' ') + " = " + (p.value.empty() ? "0" : p.value) + ";\n";
        if (w) s += "\n";
        w = 0;
        for (const HdlPort& p : m.ports) w = std::max(w, (p.type.empty() ? (p.dir == "input" ? var : net) : p.type).size() + (p.range.empty() ? 0 : p.range.size() + 1));
        for (const HdlPort& p : m.ports) {
            std::string type = p.type.empty() ? (p.dir == "input" ? var : net) : p.type;
            if (!p.range.empty()) type += " " + p.range;
            std::string init;
            if (p.dir == "input") {
                if (&p == clk) init = " = 1'b0";
                else if (&p == rst) init = low(p.name) ? " = 1'b0" : " = 1'b1";
                else if (p.type.empty()) init = sv ? " = '0" : " = 0";
            }
            s += "    " + type + std::string(w - type.size(), ' ') + " " + p.name + init + ";\n";
        }
        s += "\n";
        // (the instance, its parameters the localparams above)
        std::string inst = hdl_instance_text(m, "dut", "    ");
        for (const HdlParam& p : m.params) {
            if (p.local) continue;
            for (size_t at = inst.find("." + p.name); at != std::string::npos; at = inst.find("." + p.name, at + 1)) {
                const size_t open = inst.find_first_not_of(' ', at + 1 + p.name.size());
                if (open == std::string::npos || inst[open] != '(') continue;
                const size_t close = inst.find(')', open);
                if (close != std::string::npos && inst.compare(open + 1, close - open - 1, p.value) == 0) inst.replace(open + 1, close - open - 1, p.name);
                break;
            }
        }
        s += inst + "\n";
        if (clk) s += "    always #5 " + clk->name + " = ~" + clk->name + ";  // 100 MHz\n\n";
        s += "    initial begin\n        $dumpfile(\"build/" + tb + ".vcd\");\n        $dumpvars(0, " + tb + ");\n";
        if (rst && clk) s += "        repeat (2) @(posedge " + clk->name + ");\n        " + rst->name + " <= " + (low(rst->name) ? "1'b1" : "1'b0") + ";\n";
        else if (rst) s += "        #20 " + rst->name + " = " + (low(rst->name) ? "1'b1" : "1'b0") + ";\n";
        s += "        // The checks: set the inputs, wait, and compare the outputs.\n";
        s += clk ? "        repeat (10) @(posedge " + clk->name + ");\n" : "        #100;\n";
        s += "        $display(\"PASS\");\n        $finish;\n    end\nendmodule\n";
        }
        std::string err;
        if (!fs_mkdirs(dir, &err) || !fs_write(path, s, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        // (in the file list, where there is one: after the module's own source if it names it, else at the end)
        std::string list;
        hdl_tools_.hdl_project_list(&list);
        if (!list.empty()) {
            std::string text;
            if (fs_read(list, &text, 1 << 20) && text.find(tb) == std::string::npos) {
                const std::string entry = from_dir(path, parent_of(list));
                if (!text.empty() && !text.ends_with('\n')) text += '\n';
                text += entry + "\n";
                if (!fs_write(list, text, &err)) status_.notify("Not added to " + list + ": " + err, 1);
            }
        }
        docs_.open_file(path.c_str(), true);
        status_.notify("Written: " + from_dir(path, root ? *root : src_dir));
    });
}

// The testbench modules of an open source, by line (kept until it changes).
const std::vector<std::pair<u32, std::string>>& FpgaGenFeature::hdl_benches(const Doc& d) {
    if (!fpgagen_) fpgagen_ = std::make_shared<FpgaGenUi>();
    FpgaGenUi::Benches& b = fpgagen_->benches[d.id];
    if (b.rev == d.ed.revision()) return b.at;
    b.rev = d.ed.revision();
    b.at.clear();
    if (hdl_source(d.ed.path) && d.ed.buf.size() < (512u << 10)) b.at = testbenches(d.ed.buf.text(0, d.ed.buf.size()));
    if (vhdl_source_name(d.ed.path) && d.ed.buf.size() < (512u << 10)) b.at = vhdl_testbenches(d.ed.path, d.ed.buf.text(0, d.ed.buf.size()));
    return b.at;
}

// A testbench's line: an open triangle in the first gutter cell (a test's
// mark, not run yet), which runs it when clicked.
bool FpgaGenFeature::hdl_bench_at(const Doc& d, u64 line, std::string* name) {
    if (!hdl_source(d.ed.path) && !vhdl_source_name(d.ed.path)) return false;
    for (const auto& [l, n] : hdl_benches(d))
        if (l == line) {
            if (name) *name = n;
            return true;
        }
    return false;
}

// "Run this testbench": the testbench module the cursor is in (or the
// file's first), simulated in the output terminal by blit.opt.hdl.simulator
// ("auto": the project's own, else Icarus Verilog where it is installed,
// else Verilator, else Vivado's xsim; on another machine, as installed
// there), with the design's sources: the file list's where there is
// one, else the Verilog sources beside it and in the project's rtl/, src/
// and hdl/. A simulation's run: what it writes is read for problems, and
// its dump opens in a wave tab as it ends.
void FpgaGenFeature::hdl_run_testbench(const std::string& which) {
    Doc* d = docs_.front_doc();
    if (d && vhdl_source_name(d->ed.path)) return hdl_tools_.vhdl_testbench_run(which);  // (apphdlvhdl.cpp)
    // (No testbench in front: the project's, opened, as "Run this testbench"
    // did only with the testbench focused. One open in a tab first, else
    // those in tb/, test/, sim/ (or tb_*, *_tb anywhere at the top).)
    if (!d || !hdl_source(d->ed.path) || hdl_benches(*d).empty()) {
        std::vector<std::string> found;
        for (Doc* o : docs_.open_docs())
            if (o != d && !o->ed.path.empty() && hdl_source(o->ed.path) && !hdl_benches(*o).empty() && std::ranges::find(found, full_path(o->ed.path)) == found.end())
                found.push_back(full_path(o->ed.path));
        if (found.empty())
            if (const std::string* rootp = workspace_.open_folder())
                for (const std::string& dir : {*rootp + "/tb", *rootp + "/test", *rootp + "/tests", *rootp + "/sim", *rootp})
                    for (const FsEntry& e : fs_list(dir)) {
                        const std::string& n = e.name;
                        if (e.dir || !(n.ends_with(".sv") || n.ends_with(".v"))) continue;
                        if (dir == *rootp && n.find("_tb.") == std::string::npos && !n.starts_with("tb_")) continue;
                        found.push_back(dir + "/" + n);
                    }
        if (found.empty()) return status_.notify("Open a testbench (a Verilog module or VHDL entity with no ports)", 1);
        auto run = [this, which](const std::string& path) {
            if (!docs_.open_file(path.c_str())) return;
            if (docs_.front_doc() && hdl_source(docs_.front_doc()->ed.path) && !hdl_benches(*docs_.front_doc()).empty()) hdl_run_testbench(which);
            else status_.notify("No testbench in " + path.substr(path.rfind('/') + 1) + ": a module with no ports, and an initial block", 1);
        };
        if (found.size() == 1) return run(found[0]);
        std::vector<std::string> items;
        for (const std::string& f : found) items.push_back(f.substr(f.rfind('/') + 1));
        return status_.choose("Run which testbench", items, [found, run](int i) {
            if (i >= 0 && static_cast<size_t>(i) < found.size()) run(found[static_cast<size_t>(i)]);
        });
    }
    std::string top = which;
    if (top.empty()) {
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        for (const auto& [l, n] : hdl_benches(*d))
            if (l <= line || top.empty()) top = n;
    }
    if (top.empty()) return status_.notify("No testbench in this file: a module with no ports, and an initial block", 1);
    const std::string tb = full_path(d->ed.path);
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent_of(tb);
    std::vector<std::string> files, incdirs;
    std::string list;
    if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(&list); fl && !fl->files.empty()) {
        files = fl->files;
        incdirs = fl->incdirs;
    } else {
        std::vector<std::string> dirs = {parent_of(tb)};
        for (const std::string& base : {parent_of(parent_of(tb)), root})
            for (const char* sub : {"rtl", "src", "hdl"}) dirs.push_back(base + "/" + sub);
        for (size_t k = 0; k < dirs.size(); ++k) {
            if (std::find(dirs.begin(), dirs.begin() + static_cast<std::ptrdiff_t>(k), dirs[k]) != dirs.begin() + static_cast<std::ptrdiff_t>(k)) continue;  // (each folder once)
            for (const FsEntry& e : fs_list(dirs[k]))
                if (!e.dir && (e.name.ends_with(".sv") || e.name.ends_with(".v"))) files.push_back(dirs[k] + "/" + e.name);
        }
    }
    if (std::ranges::find(files, tb) == files.end()) files.push_back(tb);
    std::string sim = workspace_.config().hdl_simulator;
    std::vector<std::string> sim_options;
    // ("auto": the project's own choice first, as its Simulate task makes
    // it: .blit/sim.json's configuration, else the simulator its Makefile
    // runs, so a Verilator project's waves are not written over by Icarus.)
    if (sim == "auto" && !is_remote(root)) {
        if (const SimConfigs* cs = hdl_tools_.sim_configs(root))
            if (const SimConfig* c = sim_config_find(*cs); c && (c->tool == "verilator" || c->tool == "icarus" || c->tool == "xsim")) sim = c->tool, sim_options = c->options;
        if (std::string mk; sim == "auto" && fs_read(root + "/Makefile", &mk)) {
            const bool vl = mk.find("verilator --binary") != std::string::npos || mk.find("verilator --cc") != std::string::npos,
                       iv = mk.find("iverilog") != std::string::npos, xs = mk.find("xvlog") != std::string::npos;
            if (vl + iv + xs == 1) sim = vl ? "verilator" : iv ? "icarus" : "xsim";
        }
    }
    // (Another machine's: which is installed there asked in the command itself.)
    if (sim == "auto" && !is_remote(root))
        sim = !Lsp::find_program("iverilog").empty() ? "icarus" : !Lsp::find_program("verilator").empty() ? "verilator" : !Lsp::find_program("xvlog").empty() ? "xsim" : "icarus";
    const bool sv = std::ranges::any_of(files, [](const std::string& f) { return f.ends_with(".sv"); });
    std::string srcs;
    for (const std::string& f : files) srcs += " " + sh_word(from_dir(f, root));
    // A testbench that writes no dump of its own ($dumpfile): one written
    // for it, build/TOP.vcd of the whole design, by a module of blit's
    // beside it (Icarus's a second top, Verilator's bound into the
    // testbench), so that its waves open as it ends. (xsim's are logged by
    // a Tcl script of blit's in any case.)
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    const bool dumps = text.find("$dumpfile") != std::string::npos || text.find("$dumpvars") != std::string::npos;
    const std::string vcd = "build/" + top + ".vcd";
    auto command = [&](const std::string& s) {
        std::string incs;
        for (const std::string& i : incdirs) incs += (s == "xsim" ? " -i " : " -I") + sh_word(from_dir(i, root));
        if (s == "verilator") {
            std::string dump;
            if (!dumps)
                dump = " && printf '%s\\n' " + sh_word("module blit_dump; initial begin $dumpfile(\"" + vcd + "\"); $dumpvars(0); end endmodule") + " " +
                       sh_word("bind " + top + " blit_dump blit_dump_i();") + " > build/blit_dump.sv";
            // (--trace: the testbench's $dumpfile written, as Icarus writes
            // it; the configuration's own options after blit's.)
            std::string opts;
            for (const std::string& o : sim_options)
                if (o != "--trace" && o != "-Wno-fatal") opts += " " + sh_word(o);
            // (The Verilator blit found, as its checks run it: the terminal's
            // login shell may put another first on its PATH. Another
            // machine's: the one on its PATH.)
            const std::string vl = is_remote(root) ? std::string() : Lsp::find_program("verilator");
            return "mkdir -p build" + dump + " && " + (vl.empty() ? std::string("verilator") : sh_word(vl)) + " --binary --trace -j 0 -Wno-fatal -Wno-MULTITOP" + opts + " --top-module " + top +
                   " --Mdir build/" + top + ".obj -o " + top + incs + srcs +
                   (dumps ? "" : " build/blit_dump.sv") + " && build/" + top + ".obj/" + top;
        }
        if (s == "xsim")
            // (its waves logged into build/TOP.vcd by a Tcl script of blit's, as xsim writes none unless told)
            return "mkdir -p build && xvlog --nolog" + std::string(sv ? " --sv" : "") + incs + srcs + " && xelab --nolog -debug typical " + top + " -s " + top + "_sim && " +
                   xsim_waves_script(vcd, "build/blit_waves.tcl") + " && xsim --nolog " + top + "_sim -tclbatch build/blit_waves.tcl";
        std::string dump;
        if (!dumps) dump = " && printf '%s\\n' " + sh_word("module blit_dump; initial begin $dumpfile(\"" + vcd + "\"); $dumpvars(0, " + top + "); end endmodule") + " > build/blit_dump.v";
        return "mkdir -p build" + dump + " && iverilog -g2012" + incs + " -s " + top + (dumps ? "" : " -s blit_dump") + " -o build/" + top + srcs + (dumps ? "" : " build/blit_dump.v") +
               " && vvp -n build/" + top;
    };
    std::string cmd;
    if (sim == "auto")
        cmd = "if command -v iverilog >/dev/null 2>&1; then " + command("icarus") + "; elif command -v verilator >/dev/null 2>&1; then " + command("verilator") +
              "; elif command -v xvlog >/dev/null 2>&1; then " + command("xsim") + "; else " + command("icarus") + "; fi";
    else
        cmd = command(sim);
    BuildTask t;
    t.name = "Testbench " + top;
    t.cmd = cmd;
    t.kind = "simulation";
    build_.run_task(root, cmd, t);
}

// ---------------------------------------------------------------- clocks and IP

// "Make a clock (MMCM)…": asked "IN -> OUT, OUT..." in MHz (100 -> 25,
// 40), the MMCM worked out (mmcm_solve), written as clk_mmcm.v (a number
// after it where there is one) beside the file in front, added to the file
// list, and an instance of it put at the cursor where that file is a
// Verilog source (its clock in the top's clock, its outputs clk_25mhz...).
void FpgaGenFeature::fpga_clock_wizard() {
    const Doc* d = docs_.front_doc();
    const std::string here = d && !d->ed.path.empty() ? full_path(d->ed.path) : std::string();
    const std::string* root = workspace_.open_folder();
    std::string dir = !here.empty() ? parent_of(here) : root ? *root : std::string();
    if (dir.empty()) return status_.notify("Open the project's folder first", 1);
    const u64 doc = d ? d->id : 0;
    status_.ask("Clock in -> out, in MHz (100 -> 25, 40)", "100 -> ", [this, dir, doc](const std::string& typed) {
        std::vector<double> nums;
        const size_t arrow = typed.find("->");
        if (arrow == std::string::npos) return status_.notify("As IN -> OUT, OUT...: 100 -> 25, 40", 1);
        auto read = [](std::string_view t, std::vector<double>* out) {
            for (size_t i = 0; i < t.size();) {
                while (i < t.size() && !(std::isdigit(static_cast<unsigned char>(t[i])) || t[i] == '.')) ++i;
                if (i >= t.size()) break;
                char* end = nullptr;
                const std::string rest(t.substr(i));
                const double v = std::strtod(rest.c_str(), &end);
                if (end == rest.c_str()) break;
                out->push_back(v);
                i += static_cast<size_t>(end - rest.c_str());
            }
        };
        std::vector<double> in, want;
        read(std::string_view(typed).substr(0, arrow), &in);
        read(std::string_view(typed).substr(arrow + 2), &want);
        if (in.size() != 1 || want.empty()) return status_.notify("As IN -> OUT, OUT...: 100 -> 25, 40", 1);
        Mmcm c;
        std::string why;
        if (!mmcm_solve(in[0], want, &c, &why)) return status_.notify("No MMCM for that: " + why, 1);
        std::string name = "clk_mmcm";
        for (int k = 2; fs_kind(dir + "/" + name + ".v") != 0; ++k) name = "clk_mmcm_" + std::to_string(k);
        const std::string path = dir + "/" + name + ".v";
        std::string err;
        if (!fs_write(path, mmcm_module(name, in[0], want, c), &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        std::string list;
        hdl_tools_.hdl_project_list(&list);
        if (!list.empty()) {
            std::string text;
            if (fs_read(list, &text, 1 << 20) && text.find(name + ".v") == std::string::npos) {
                if (!text.empty() && !text.ends_with('\n')) text += '\n';
                if (!fs_write(list, text + from_dir(path, parent_of(list)) + "\n", &err)) status_.notify("Not added to " + list + ": " + err, 1);
            }
        }
        std::string said = name + ".v:";
        for (const double g : c.got) said += " " + mhz(g);
        said += " MHz (D " + std::to_string(c.d) + ", M " + eighths(c.m) + ", VCO " + mhz(c.vco) + ")";
        Doc* dd = doc ? docs_.find_doc(doc) : nullptr;
        if (!dd || dd->read_only || !hdl_source(dd->ed.path)) {
            docs_.open_file(path.c_str(), true);
            return status_.notify(said);
        }
        // (an instance at the cursor's line, as Insert an instance writes one)
        Editor& ed = dd->ed;
        const u64 line = ed.buf.line_of(ed.cursor());
        const std::string cur = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
        const bool blank = cur.find_first_not_of(" \t") == std::string::npos;
        std::string ind = blank ? std::string("    ") : cur.substr(0, cur.find_first_not_of(" \t"));
        // (the clock in: the module around the cursor's clock input)
        std::string clk = "clk";
        const HdlModule* around = nullptr;
        const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
        if (ix)
            for (const auto& [n, m] : ix->modules)
                if (m.at.file == full_path(ed.path) && m.at.line <= line + 1 && (!around || m.at.line > around->at.line)) around = &m;
        if (around)
            for (const HdlPort& p : around->ports)
                if (p.dir == "input" && (p.name.find("clk") != std::string::npos || p.name.find("clock") != std::string::npos)) {
                    clk = p.name;
                    break;
                }
        std::string text;
        for (size_t i = 0; i < c.got.size(); ++i) text += ind + "wire clk_" + [&] {
            std::string n = mhz(c.got[i]);
            std::ranges::replace(n, '.', '_');
            return n;
        }() + "mhz;\n";
        text += ind + "wire " + name + "_locked;\n" + ind + name + " u_" + name + " (\n" + ind + "    .clk_in (" + clk + "),\n" + ind + "    .reset  (1'b0),\n";
        for (size_t i = 0; i < c.got.size(); ++i) {
            std::string n = mhz(c.got[i]);
            std::ranges::replace(n, '.', '_');
            text += ind + "    .clk_out" + std::to_string(i) + "(clk_" + n + "mhz),\n";
        }
        text += ind + "    .locked (" + name + "_locked)\n" + ind + ");\n";
        const u64 at = blank ? ed.buf.line_start(line) : (ed.line_end(line) < ed.buf.size() ? ed.line_end(line) + 1 : ed.buf.size());
        const u64 to = blank ? std::min<u64>(ed.line_end(line) + 1, ed.buf.size()) : at;
        ed.replace(at, to, text);
        ed.move_to(at + ind.size(), false);
        status_.redraw();
        status_.notify(said);
    });
}

namespace {

// The part an .xci is for (its PART, as the IP's file writes it), else
// the project's (a build script's).
std::string xci_part(const std::string& text) {
    for (size_t at = text.find("xc"); at != std::string::npos; at = text.find("xc", at + 2)) {
        if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) continue;
        size_t e = at;
        while (e < text.size() && (std::isalnum(static_cast<unsigned char>(text[e])) || text[e] == '-')) ++e;
        const std::string w = text.substr(at, e - at);
        if (w.size() >= 10 && w.find('-') != std::string::npos && std::isdigit(static_cast<unsigned char>(w[2]))) return w;
    }
    return {};
}

}  // namespace

// "Regenerate the IP (.xci)": the .xci in front, else every one under the
// working folder (four folders deep), read into an in-memory Vivado
// project for their part, upgraded where Vivado has a newer version, and
// their output products generated and synthesized out of context, by
// Vivado in batch mode in the output terminal (.blit/ip.tcl, the script).
void FpgaGenFeature::fpga_ip_regenerate() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1);
    std::vector<std::string> xcis;
    if (docs_.front_doc() && docs_.front_doc()->ed.path.ends_with(".xci")) xcis.push_back(full_path(docs_.front_doc()->ed.path));
    else if (!is_remote(*root)) xcis = files_under(*root, {".xci"}, 4, 64);
    if (xcis.empty()) return status_.notify("No IP (.xci) in the working folder", 1);
    std::string part;
    for (const std::string& x : xcis) {
        std::string text;
        if (part.empty() && fs_read(x, &text, 4u << 20)) part = xci_part(text);
    }
    if (part.empty())
        for (const char* f : {"/build.tcl", "/.blit/tasks.json", "/Makefile"}) {
            std::string text;
            if (part.empty() && fs_read(*root + f, &text, 1u << 20)) part = xci_part(text);
        }
    if (part.empty()) return status_.notify("The IP's part is not said in it or in build.tcl", 1);
    std::string tcl = "# The project's IP made again (blit's \"Regenerate the IP\"), by vivado -mode batch -source .blit/ip.tcl.\ncreate_project -in_memory -part " + part + "\n";
    for (const std::string& x : xcis) tcl += "read_ip {" + from_dir(x, *root) + "}\n";
    tcl += "set ips [get_ips]\n"
           "# (an IP of an older Vivado's: upgraded first, or it cannot be generated)\n"
           "foreach ip $ips { if {[get_property UPGRADE_VERSIONS $ip] ne \"\"} { upgrade_ip $ip } }\n"
           "generate_target all [get_files -filter {FILE_TYPE == IP}]\n"
           "foreach ip $ips { synth_ip $ip }\n"
           "puts \"Regenerated: $ips\"\n";
    std::string err;
    if (!fs_mkdirs(*root + "/.blit", &err) || !fs_write(*root + "/.blit/ip.tcl", tcl, &err)) return status_.notify("Could not write .blit/ip.tcl: " + err, 1);
    BuildTask t;
    t.name = "Regenerate the IP";
    t.kind = "synthesis";
    t.cmd = "vivado -mode batch -nojournal -nolog -source .blit/ip.tcl";
    build_.run_task(*root, t.cmd, t);
}

// ---------------------------------------------------------------- .xpr

namespace {

// What a Vivado project (.xpr, XML) says: its part, its design's and
// simulation's tops, and its files by kind, each as a path (its $PPRDIR
// and $PSRCDIR made the project's folder and NAME.srcs in it).
struct Xpr {
    std::string part, top, sim_top;
    std::vector<std::string> sources, sim, constraints, ips, bds, other;  // (bds: block designs; other: memory files...: named, not read)
    std::vector<std::string> incdirs, defines;  // the design's include folders (VerilogDir) and Verilog defines (VerilogDefine: NAME or NAME=value)
};

std::string xml_unescape(std::string v) {
    static const std::pair<const char*, const char*> kEnt[] = {{"&quot;", "\""}, {"&apos;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}};
    for (const auto& [e, c] : kEnt)
        for (size_t at; (at = v.find(e)) != std::string::npos;) v.replace(at, std::strlen(e), c);
    return v;
}

// An attribute's value in a tag's text (Name="x"), "" if it has none.
std::string xml_attr(std::string_view tag, std::string_view name) {
    for (size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
        if (at > 0 && tag[at - 1] != ' ' && tag[at - 1] != '\t' && tag[at - 1] != '\n') continue;
        size_t q = at + name.size();
        if (q + 1 >= tag.size() || tag[q] != '=' || (tag[q + 1] != '"' && tag[q + 1] != '\'')) continue;
        const char quote = tag[q + 1];
        const size_t e = tag.find(quote, q + 2);
        if (e == std::string_view::npos) return {};
        return xml_unescape(std::string(tag.substr(q + 2, e - q - 2)));
    }
    return {};
}

Xpr xpr_read(std::string_view text, const std::string& dir, const std::string& name) {
    Xpr x;
    std::string set_type;  // (the FileSet the tags are in: DesignSrcs, Constrs, SimulationSrcs, BlockSrcs)
    auto path_of = [&](std::string p) {
        for (const auto& [var, with] : {std::pair<std::string, std::string>{"$PPRDIR", dir}, {"$PSRCDIR", dir + "/" + name + ".srcs"}})
            if (p.starts_with(var)) p = with + p.substr(var.size());
        if (!p.starts_with("/")) p = dir + "/" + p;
        // (a/b/../c made a/c)
        std::vector<std::string> parts;
        for (size_t at = 0; at <= p.size();) {
            const size_t sl = std::min(p.find('/', at), p.size());
            const std::string part = p.substr(at, sl - at);
            if (part == "..") {
                if (!parts.empty()) parts.pop_back();
            } else if (part != "." && !(part.empty() && !parts.empty())) {
                parts.push_back(part);
            }
            at = sl + 1;
        }
        std::string out;
        for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
        return out.empty() ? std::string("/") : out;
    };
    for (size_t at = text.find('<'); at != std::string_view::npos; at = text.find('<', at + 1)) {
        const size_t end = text.find('>', at);
        if (end == std::string_view::npos) break;
        const std::string_view tag = text.substr(at + 1, end - at - 1);
        if (tag.starts_with("FileSet ")) {
            set_type = xml_attr(tag, "Type");
        } else if (tag.starts_with("/FileSet")) {
            set_type.clear();
        } else if (tag.starts_with("File ")) {
            const std::string p = path_of(xml_attr(tag, "Path"));
            const std::string e = p.substr(p.rfind('.') == std::string::npos ? p.size() : p.rfind('.'));
            if (e == ".xci") x.ips.push_back(p);
            else if (e == ".bd") x.bds.push_back(p);
            else if (set_type == "Constrs" && (e == ".xdc" || e == ".sdc")) x.constraints.push_back(p);
            else if (set_type == "DesignSrcs" && (e == ".v" || e == ".sv" || e == ".vhd" || e == ".vhdl" || e == ".vh" || e == ".svh")) x.sources.push_back(p);
            else if (set_type == "SimulationSrcs" && (e == ".v" || e == ".sv" || e == ".vhd" || e == ".vhdl")) x.sim.push_back(p);
            else if (!set_type.empty()) x.other.push_back(p);
        } else if (tag.starts_with("Option ")) {
            const std::string n = xml_attr(tag, "Name"), v = xml_attr(tag, "Val");
            if (n == "Part" && x.part.empty()) x.part = v;
            else if (n == "TopModule" && set_type == "DesignSrcs" && x.top.empty()) x.top = v;
            else if (n == "TopModule" && set_type == "SimulationSrcs" && x.sim_top.empty()) x.sim_top = v;
            else if ((n == "VerilogDir" || n == "IncludeDirs") && set_type == "DesignSrcs") {
                // (each folder: $PPRDIR/../inc, or [file normalize "$PPRDIR/../inc"]; several, space between)
                std::string w = v;
                for (const char* drop : {"[file normalize", "]", "\"", "{", "}"})
                    for (size_t k; (k = w.find(drop)) != std::string::npos;) w.erase(k, std::strlen(drop));
                for (size_t k = 0; k < w.size();) {
                    const size_t sp = std::min(w.find(' ', k), w.size());
                    if (sp > k) x.incdirs.push_back(path_of(w.substr(k, sp - k)));
                    k = sp + 1;
                }
            } else if (n == "VerilogDefine" && set_type == "DesignSrcs") {
                for (size_t k = 0; k < v.size();) {
                    const size_t sp = std::min(v.find(' ', k), v.size());
                    if (sp > k) x.defines.push_back(v.substr(k, sp - k));
                    k = sp + 1;
                }
            }
        }
    }
    return x;
}

}  // namespace

// "Import a Vivado project (.xpr)…": the .xpr in front, else the one under
// the working folder (asked which, where there are several), read; then,
// beside it, a file list of its sources (the simulation's after them), a
// build.tcl that builds it in non-project mode (its part, sources, IP and
// constraints, to build/TOP.bit with the reports the Build tab reads), and
// the Build tab's tasks: that build, the project's own runs
// (launch_runs, the .xpr kept as it is) and its testbench in xsim. A file
// that is there already is kept, and said.
void FpgaGenFeature::fpga_import_xpr() {
    const std::string* root = workspace_.open_folder();
    std::vector<std::string> found;
    if (docs_.front_doc() && docs_.front_doc()->ed.path.ends_with(".xpr")) found.push_back(full_path(docs_.front_doc()->ed.path));
    else if (root && !is_remote(*root)) found = files_under(*root, {".xpr"}, 3, 32);
    if (found.empty()) return status_.notify("No Vivado project (.xpr) in the working folder", 1);
    auto go = [this](const std::string& xpr) {
        std::string text;
        if (!fs_read(xpr, &text, 16u << 20)) return status_.notify("Could not read " + xpr, 1);
        const std::string dir = parent_of(xpr), base = xpr.substr(xpr.rfind('/') + 1), name = base.substr(0, base.size() - 4);
        const Xpr x = xpr_read(text, dir, name);
        if (x.sources.empty()) return status_.notify(base + " names no Verilog or VHDL sources", 1);
        const std::string top = x.top.empty() ? "top" : x.top;
        auto rel = [&](const std::string& p) {  // (from the project's folder: ../rtl/a.sv for one beside it)
            if (p.starts_with(dir + "/")) return p.substr(dir.size() + 1);
            size_t common = 0;
            for (size_t k = 0; k < std::min(p.size(), dir.size()); ++k)
                if (p[k] != dir[k]) break;
                else if (p[k] == '/') common = k;
            std::string up;
            for (size_t k = common; k < dir.size(); ++k)
                if (dir[k] == '/') up += "../";
            return common ? up + p.substr(common + 1) : p;
        };
        auto brace = [](const std::string& p) { return p.find_first_of(" $[]") == std::string::npos ? p : "{" + p + "}"; };
        std::vector<std::string> kept, wrote;
        std::string err;
        auto put = [&](const std::string& file, const std::string& body) {
            if (fs_kind(dir + "/" + file) != 0) return kept.push_back(file);
            if (!fs_mkdirs(parent_of(dir + "/" + file), &err) || !fs_write(dir + "/" + file, body, &err)) return status_.notify("Could not write " + file + ": " + err, 1);
            wrote.push_back(file);
        };
        // (the file list: Verilog alone, which blit's index and the simulators read)
        std::string list = "// " + base + "'s sources (imported by blit), the simulation's after them.\n";
        for (const std::string& i : x.incdirs) list += "+incdir+" + rel(i) + "\n";
        for (const std::string& d : x.defines) list += "+define+" + d + "\n";
        for (const std::string& f : x.sources)
            if (!f.ends_with(".vhd") && !f.ends_with(".vhdl") && !f.ends_with(".vh") && !f.ends_with(".svh")) list += rel(f) + "\n";
        for (const std::string& f : x.sim)
            if (!f.ends_with(".vhd") && !f.ends_with(".vhdl") && std::ranges::find(x.sources, f) == x.sources.end()) list += rel(f) + "\n";
        if (!x.top.empty()) list += "--top " + x.top + "\n";
        put("files.f", list);
        std::string tcl = "# " + base + " in Vivado's non-project mode (imported by blit): vivado -mode batch -source build.tcl\nset part " + (x.part.empty() ? "xc7a35tcpg236-1" : x.part) +
                          (x.part.empty() ? "  ;# (the project names no part: say yours)" : "") + "\nfile mkdir build\n";
        for (const std::string& f : x.sources) {
            if (f.ends_with(".vh") || f.ends_with(".svh")) continue;
            tcl += (f.ends_with(".sv") ? "read_verilog -sv " : f.ends_with(".vhd") || f.ends_with(".vhdl") ? "read_vhdl " : "read_verilog ") + brace(rel(f)) + "\n";
        }
        for (const std::string& f : x.ips) tcl += "read_ip " + brace(rel(f)) + "\n";
        // (a block design: read, its output products made, and its wrapper,
        // which Vivado makes as design_1_wrapper.v beside it, read where the
        // project's sources do not have it already)
        for (const std::string& f : x.bds) {
            const std::string bd = f.substr(f.rfind('/') + 1, f.size() - f.rfind('/') - 4);
            tcl += "read_bd " + brace(rel(f)) + "\nset_property synth_checkpoint_mode None [get_files " + brace(rel(f)) + "]\ngenerate_target all [get_files " + brace(rel(f)) + "]\n";
            if (std::ranges::none_of(x.sources, [&](const std::string& s) { return s.ends_with("/" + bd + "_wrapper.v") || s.ends_with("/" + bd + "_wrapper.vhd"); }))
                tcl += "make_wrapper -top -files [get_files " + brace(rel(f)) + "]\nread_verilog " + brace(rel(parent_of(f) + "/hdl/" + bd + "_wrapper.v")) + "\n";
        }
        for (const std::string& f : x.constraints) tcl += "read_xdc " + brace(rel(f)) + "\n";
        for (const std::string& f : x.other) tcl += "# (not read here: " + rel(f) + "; the project's own runs build it)\n";
        std::string opts;  // (its include folders and defines, as synth_design takes them)
        if (!x.incdirs.empty()) {
            opts += " -include_dirs {";
            for (size_t k = 0; k < x.incdirs.size(); ++k) opts += (k ? " " : "") + brace(rel(x.incdirs[k]));
            opts += "}";
        }
        if (!x.defines.empty()) {
            opts += " -verilog_define {";
            for (size_t k = 0; k < x.defines.size(); ++k) opts += (k ? " " : "") + x.defines[k];
            opts += "}";
        }
        tcl += "synth_design -top " + top + " -part $part" + opts + "\nwrite_checkpoint -force build/post_synth.dcp\nopt_design\nplace_design\nroute_design\n"
               "write_checkpoint -force build/post_route.dcp\nreport_timing_summary -max_paths 20 -report_unconstrained -file build/timing.rpt\nreport_utilization -file build/utilization.rpt\n"
               "report_power -file build/power.rpt\nreport_methodology -file build/methodology.rpt\nreport_cdc -file build/cdc.rpt\n"
               "write_bitstream -force build/" + top + ".bit\n";
        put("build.tcl", tcl);
        std::string tasks = "{ \"tasks\": [\n  { \"label\": \"Vivado build\", \"command\": \"vivado -mode batch -nojournal -log build/vivado.log -source build.tcl\", \"kind\": \"synthesis\" },\n"
                            "  { \"label\": \"Vivado project's runs\", \"command\": \"vivado -mode batch -nojournal -nolog -source .blit/xpr_runs.tcl\", \"kind\": \"synthesis\" }";
        if (!x.sim_top.empty()) {
            std::string srcs;
            for (const std::string& f : x.sources)
                if (f.ends_with(".v") || f.ends_with(".sv")) srcs += " " + rel(f);
            for (const std::string& f : x.sim)
                if ((f.ends_with(".v") || f.ends_with(".sv")) && std::ranges::find(x.sources, f) == x.sources.end()) srcs += " " + rel(f);
            tasks += ",\n  { \"label\": \"Simulate " + x.sim_top + "\", \"command\": \"xvlog --nolog --sv" + srcs + " && xelab --nolog -debug typical " + x.sim_top + " -s " + x.sim_top +
                     "_sim && xsim --nolog " + x.sim_top + "_sim -R\", \"kind\": \"simulation\" }";
        }
        tasks += "\n] }\n";
        put(".blit/tasks.json", tasks);
        put(".blit/xpr_runs.tcl", "# " + base + "'s own runs, the project kept as it is (blit's \"Vivado project's runs\" task).\nopen_project {" + base + "}\nreset_run synth_1\n"
                                  "launch_runs impl_1 -to_step write_bitstream -jobs 4\nwait_on_run impl_1\nputs \"Bitstream: [get_property DIRECTORY [get_runs impl_1]]\"\n");
        std::string said = "Imported " + base + " (" + std::to_string(x.sources.size()) + " sources, " + std::to_string(x.constraints.size()) + " constraint files" +
                           (x.ips.empty() ? "" : ", " + std::to_string(x.ips.size()) + " IP") +
                           (x.bds.empty() ? "" : ", " + std::to_string(x.bds.size()) + " block design" + (x.bds.size() == 1 ? "" : "s")) + "; part " + (x.part.empty() ? "not said" : x.part) + ", top " + top + ")";
        if (!kept.empty()) {
            said += "; kept as they were:";
            for (const std::string& k : kept) said += " " + k;
        }
        if (std::ranges::find(wrote, std::string("build.tcl")) != wrote.end()) docs_.open_file((dir + "/build.tcl").c_str(), true);
        status_.notify(said);
    };
    if (found.size() == 1) return go(found.front());
    std::vector<std::string> items;
    for (const std::string& f : found) items.push_back(root ? from_dir(f, *root) : f);
    status_.choose("Import the Vivado project", std::move(items), [found, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) go(found[static_cast<size_t>(i)]);
    });
}

}  // namespace blit
