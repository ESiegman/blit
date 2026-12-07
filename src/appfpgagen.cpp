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
//     as a simulation's are when it ends.
#include <algorithm>
#include <map>

#include "app.hpp"
#include "build.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "lsp.hpp"
#include "remote.hpp"

namespace blit {

struct App::FpgaGenUi {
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

}  // namespace

// ---------------------------------------------------------------- mark_debug

// "Mark for debug": the declaration of the signal at the cursor (in the
// module around it) given (* mark_debug = "true" *), before the statement
// that declares it; where it has it already, it is taken off.
void App::hdl_mark_debug() {
    Doc* d = pane_->doc;
    if (!d || d->read_only || !hdl_source(d->ed.path)) return notify("Mark a signal in a Verilog or SystemVerilog source", 1);
    Editor& ed = d->ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const std::string here = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
    const std::string word = word_at(here, ed.cursor() - ed.buf.line_start(line));
    if (word.empty()) return notify("Put the cursor on a signal's name", 1);
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    const std::string full = full_path(ed.path);
    const HdlModule* in = nullptr;
    if (ix)
        for (const auto& [n, m] : ix->modules)
            if (m.at.file == full && m.at.line <= line + 1 && (!in || m.at.line > in->at.line)) in = &m;
    if (!in) return notify("The cursor is in no module the design's index has", 1);
    const auto s = in->signals.find(word);
    if (s == in->signals.end() || s->second.file != full) return notify(in->name + " declares no " + word, 1);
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
        dirty_ = true;
        return notify(word + " is no longer marked for debug");
    }
    ed.replace(ls + st, ls + st, std::string(kMark));
    dirty_ = true;
    notify(word + " marked for debug" + (decl.find(',', name_col) != std::string::npos || decl.rfind(',', name_col) != std::string::npos ? " (with the others its line declares)" : ""));
}

// "Set up an ILA for the signals marked for debug": ila.tcl beside the
// build's script, which makes an ILA of every net marked (a probe each
// signal, its bits in order) sampled on the clock of the port asked for;
// and build.tcl, where it has a synth_design, made to source it after that
// and to write the probes file (.ltx) after its bitstream, in its tab.
void App::hdl_ila_setup() {
    const std::string* root = panel_root();
    if (!root) return notify("Open the project's folder first", 1);
    // (the top's clock input: one named clk, clock, ...; else clk)
    std::string clock = "clk";
    if (const std::shared_ptr<const HdlIndex> ix = hdl_index_now())
        for (const std::string& top : ix->tops)
            if (const auto m = ix->modules.find(top); m != ix->modules.end())
                if (const auto p = std::ranges::find_if(m->second.ports, [](const HdlPort& x) { return x.dir == "input" && (x.name.find("clk") != std::string::npos || x.name.find("clock") != std::string::npos); });
                    p != m->second.ports.end() && clock == "clk")
                    clock = p->name;
    const std::string dir = *root;
    find_choose(kFindInput, "The clock port the ILA samples on", clock, [this, dir](const std::string& typed) {
        std::string clk = typed;
        while (!clk.empty() && clk.back() == ' ') clk.pop_back();
        while (!clk.empty() && clk.front() == ' ') clk.erase(0, 1);
        if (clk.empty() || !std::ranges::all_of(clk, [](char c) { return ident_char(c) || c == '[' || c == ']'; })) return notify("A port's name, such as clk", 1);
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
        if (!fs_write(out, tcl, &err)) return notify("Could not write " + out + ": " + err, 1);
        if (!has_build || build.find("synth_design") == std::string::npos) return notify("Written: ila.tcl (source it after synth_design, and write_debug_probes after the bitstream)");
        if (build.find("ila.tcl") != std::string::npos) return notify("Written: ila.tcl (build.tcl sources it already)");
        if (!open_path(script.c_str(), true)) return;
        Editor& ed = pane_->doc->ed;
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
        scroll_to_cursor();
        dirty_ = true;
        notify("Written: ila.tcl, and build.tcl sources it after synth_design (unsaved)");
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
void App::hdl_testbench() {
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::vector<std::string> names, items;
    for (const auto& [name, m] : ix->modules) {
        if (m.ports.empty()) continue;
        std::string ports;
        for (const HdlPort& p : m.ports) ports += (ports.empty() ? "" : ", ") + p.name;
        names.push_back(name);
        items.push_back(name + "  (" + ports + ")");
    }
    if (names.empty()) return notify("The design's modules all have no ports", 1);
    find_choose_item("Write a testbench for", std::move(items), [this, names, ix](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        const HdlModule& m = ix->modules.at(names[static_cast<size_t>(i)]);
        const bool sv = m.at.file.ends_with(".sv");
        const std::string* root = panel_root();
        const std::string src_dir = parent_of(m.at.file);
        std::string dir = src_dir;
        if (root && !is_remote(*root) && fs_kind(*root + "/tb") == 2) dir = *root + "/tb";
        else if (fs_kind(parent_of(src_dir) + "/tb") == 2) dir = parent_of(src_dir) + "/tb";
        const std::string tb = m.name + "_tb", path = dir + "/" + tb + (sv ? ".sv" : ".v");
        if (fs_kind(path) == 1) {
            open_path(path.c_str(), true);
            return notify(path.substr(path.rfind('/') + 1) + " is there already: opened");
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
        const std::string var = sv ? "logic" : "reg", net = sv ? "logic" : "wire";
        std::string s = "// A testbench for " + m.name + " (written by blit): its clock and reset driven and its inputs 0;\n"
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
        std::string err;
        if (!fs_mkdirs(dir, &err) || !fs_write(path, s, &err)) return notify("Could not write " + path + ": " + err, 1);
        // (in the file list, where there is one: after the module's own source if it names it, else at the end)
        std::string list;
        hdl_project_list(&list);
        if (!list.empty()) {
            std::string text;
            if (fs_read(list, &text, 1 << 20) && text.find(tb) == std::string::npos) {
                const std::string entry = from_dir(path, parent_of(list));
                if (!text.empty() && !text.ends_with('\n')) text += '\n';
                text += entry + "\n";
                fs_write(list, text, &err);
            }
        }
        open_path(path.c_str(), true);
        notify("Written: " + from_dir(path, root ? *root : src_dir));
    });
}

// The testbench modules of an open source, by line (kept until it changes).
const std::vector<std::pair<u32, std::string>>& App::hdl_benches(const Doc& d) {
    if (!fpgagen_) fpgagen_ = std::make_shared<FpgaGenUi>();
    FpgaGenUi::Benches& b = fpgagen_->benches[d.id];
    if (b.rev == d.ed.revision()) return b.at;
    b.rev = d.ed.revision();
    b.at.clear();
    if (hdl_source(d.ed.path) && d.ed.buf.size() < (512u << 10)) b.at = testbenches(d.ed.buf.text(0, d.ed.buf.size()));
    return b.at;
}

// A testbench's line: an open triangle in the first gutter cell (a test's
// mark, not run yet), which runs it when clicked.
bool App::hdl_bench_at(const Doc& d, u64 line, std::string* name) {
    if (!hdl_source(d.ed.path)) return false;
    for (const auto& [l, n] : hdl_benches(d))
        if (l == line) {
            if (name) *name = n;
            return true;
        }
    return false;
}

// "Run this testbench": the testbench module the cursor is in (or the
// file's first), simulated in the output terminal by blit.opt.hdl.simulator
// ("auto": Icarus Verilog where it is installed, else Verilator, else
// Vivado's xsim), with the design's sources: the file list's where there is
// one, else the Verilog sources beside it and in the project's rtl/, src/
// and hdl/. A simulation's run: what it writes is read for problems, and
// its dump opens in a wave tab as it ends.
void App::hdl_run_testbench(const std::string& which) {
    Doc* d = pane_->doc;
    if (!d || !hdl_source(d->ed.path)) return notify("Open a testbench (a Verilog module with no ports)", 1);
    std::string top = which;
    if (top.empty()) {
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        for (const auto& [l, n] : hdl_benches(*d))
            if (l <= line || top.empty()) top = n;
    }
    if (top.empty()) return notify("No testbench in this file: a module with no ports, and an initial block", 1);
    const std::string tb = full_path(d->ed.path);
    const std::string* rootp = panel_root();
    const std::string root = rootp ? *rootp : parent_of(tb);
    std::vector<std::string> files, incdirs;
    std::string list;
    if (const std::shared_ptr<const FileList> fl = hdl_project_list(&list); fl && !fl->files.empty()) {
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
    std::string sim = cfg_.hdl_simulator;
    if (sim == "auto") {
        if (is_remote(root)) sim = "icarus";
        else sim = !Lsp::find_program("iverilog").empty() ? "icarus" : !Lsp::find_program("verilator").empty() ? "verilator" : !Lsp::find_program("xvlog").empty() ? "xsim" : "icarus";
    }
    const bool sv = std::ranges::any_of(files, [](const std::string& f) { return f.ends_with(".sv"); });
    std::string srcs, incs;
    for (const std::string& f : files) srcs += " " + sh_word(from_dir(f, root));
    for (const std::string& i : incdirs) incs += (sim == "icarus" ? " -I" : sim == "xsim" ? " -i " : " -I") + sh_word(from_dir(i, root));
    std::string cmd;
    if (sim == "verilator")
        cmd = "mkdir -p build && verilator --binary -j 0 -Wno-fatal -Wno-MULTITOP --top-module " + top + " --Mdir build/" + top + ".obj -o " + top + incs + srcs + " && build/" + top + ".obj/" + top;
    else if (sim == "xsim")
        cmd = "mkdir -p build && xvlog --nolog" + std::string(sv ? " --sv" : "") + incs + srcs + " && xelab --nolog -debug typical " + top + " -s " + top + "_sim && xsim --nolog " + top + "_sim -R";
    else
        cmd = "mkdir -p build && iverilog -g2012" + incs + " -s " + top + " -o build/" + top + srcs + " && vvp -n build/" + top;
    BuildTask t;
    t.name = "Testbench " + top;
    t.cmd = cmd;
    t.kind = "simulation";
    build_command(root, cmd, t.name, {}, &t);
}

}  // namespace blit
