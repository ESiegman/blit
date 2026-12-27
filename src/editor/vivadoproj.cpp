#include "vivadoproj.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "entities.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "tclsession.hpp"
#include "xmltree.hpp"
#include "xsimrun.hpp"

namespace blit {

namespace {

// On one line: a new line or another control character in it (written as
// &#10; in the XML) made a space, as none belongs in a name.
std::string one_line(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = ' ';
    return s;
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
        return one_line(entities_read(tag.substr(q + 2, e - q - 2)));
    }
    return {};
}

// A Tcl word that is s, whatever is in it: as it is, in braces, or (where
// braces would not hold it) in quotes, what Tcl reads in them escaped.
std::string tcl_braced(const std::string& s) { return s.find_first_of("{}\\\r\n") == std::string::npos ? "{" + s + "}" : tcl_quote(s); }
bool tcl_plain(const std::string& s) { return !s.empty() && s.find_first_of(" \t\r\n\"$[]{}\\;#") == std::string::npos; }
std::string tcl_word_of(const std::string& s) { return tcl_plain(s) ? s : tcl_braced(s); }

// A Tcl word that is a list of these.
std::string tcl_list_of(const std::vector<std::string>& all) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : " ") + tcl_word_of(s);
    return std::ranges::all_of(all, tcl_plain) ? "{" + out + "}" : "[list " + out + "]";
}

// A path from the project's folder: ../rtl/a.sv for one beside it.
std::string from_project(const std::string& p, const std::string& dir) {
    std::string r = p;
    if (p.starts_with(dir + "/")) {
        r = p.substr(dir.size() + 1);
    } else {
        size_t common = 0;
        for (size_t k = 0; k < std::min(p.size(), dir.size()); ++k)
            if (p[k] != dir[k]) break;
            else if (p[k] == '/') common = k;
        std::string up;
        for (size_t k = common; k < dir.size(); ++k)
            if (dir[k] == '/') up += "../";
        if (common) r = up + p.substr(common + 1);
    }
    return r.starts_with('-') || r.starts_with('+') ? "./" + r : r;  // (a file's name, not an option)
}

std::string json_text(std::string_view s) {
    std::string out;
    json::quote(out, s);
    return out;
}

bool is_vhdl(const std::string& f) { return f.ends_with(".vhd") || f.ends_with(".vhdl"); }
bool is_header(const std::string& f) { return f.ends_with(".vh") || f.ends_with(".svh"); }

}  // namespace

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

namespace {

// Its simulation, as Vivado's own runs it: the design's files, then the
// testbench's, in the project's order, the VHDL first; the waves of the whole
// testbench in build/TOP.vcd.
std::string sim_script(const Xpr& x, const std::string& dir, const std::string& shown) {
    std::vector<std::string> files = x.sources;
    for (const std::string& f : x.sim)
        if (std::ranges::find(files, f) == files.end()) files.push_back(f);
    std::string verilog, vhdl;
    for (const std::string& f : files)
        if (!is_header(f)) (is_vhdl(f) ? vhdl : verilog) += " " + sh_word(from_project(f, dir));
    std::string options;
    for (const std::string& i : x.incdirs) options += " -i " + sh_word(from_project(i, dir));
    for (const std::string& d : x.defines) options += " -d " + sh_word(d);
    std::string out = "# " + shown + "'s simulation in Vivado's simulator (blit's \"Simulate\" task).\nset -e\nmkdir -p build\n";
    if (!vhdl.empty()) out += "xvhdl --nolog --2008" + vhdl + "\n";
    if (!verilog.empty()) out += "xvlog --nolog --sv" + options + verilog + "\n";
    return out + xsim_elaborate(x.sim_top) + "\n" + xsim_waves_script("build/" + x.sim_top + ".vcd", "build/blit_waves.tcl", x.sim_top) + "\nexec xsim --nolog " + sh_word(x.sim_top + "_sim") +
           " -tclbatch build/blit_waves.tcl\n";
}

}  // namespace

std::vector<std::pair<std::string, std::string>> xpr_files(const Xpr& x, const std::string& dir, const std::string& base) {
    const std::string top = x.top.empty() ? "top" : x.top, shown = one_line(base);
    auto rel = [&](const std::string& p) { return from_project(p, dir); };
    auto word = [&](const std::string& p) { return tcl_word_of(rel(p)); };
    // The file list: Verilog alone, which blit's index and the simulators read.
    // (a name with a space in it: in quotes, which a list's reader takes off)
    auto listed = [](const std::string& w) { return w.find_first_of(" #") == std::string::npos ? w : w.find('"') == std::string::npos ? "\"" + w + "\"" : "'" + w + "'"; };
    std::string list = "// " + shown + "'s sources (imported by blit), the simulation's after them.\n";
    for (const std::string& i : x.incdirs) list += listed("+incdir+" + rel(i)) + "\n";
    for (const std::string& d : x.defines) list += listed("+define+" + d) + "\n";
    for (const std::string& f : x.sources)
        if (!is_vhdl(f) && !is_header(f)) list += listed(rel(f)) + "\n";
    for (const std::string& f : x.sim)
        if (!is_vhdl(f) && std::ranges::find(x.sources, f) == x.sources.end()) list += listed(rel(f)) + "\n";
    if (!x.top.empty()) list += "--top " + listed(x.top) + "\n";
    // The build in non-project mode.
    std::string tcl = "# " + shown + " in Vivado's non-project mode (imported by blit): vivado -mode batch -source build.tcl\nset part " + (x.part.empty() ? "xc7a35tcpg236-1" : tcl_word_of(x.part)) +
                      (x.part.empty() ? "  ;# (the project names no part: say yours)" : "") +
                      // (IP and block designs are made for the project's part, not synth_design's: without this, for Vivado's default one.)
                      "\nset_part $part\nfile mkdir build\n";
    for (const std::string& f : x.sources)
        if (!is_header(f)) tcl += (f.ends_with(".sv") ? "read_verilog -sv " : is_vhdl(f) ? "read_vhdl " : "read_verilog ") + word(f) + "\n";
    for (const std::string& f : x.ips) tcl += "read_ip " + word(f) + "\n";
    // (a block design: read, its output products made, and its wrapper,
    // which Vivado makes as design_1_wrapper.v beside it, read where the
    // project's sources do not have it already)
    for (const std::string& f : x.bds) {
        const std::string bd = f.substr(f.rfind('/') + 1, f.size() - f.rfind('/') - 4);
        tcl += "read_bd " + word(f) + "\nset_property synth_checkpoint_mode None [get_files " + word(f) + "]\ngenerate_target all [get_files " + word(f) + "]\n";
        if (std::ranges::none_of(x.sources, [&](const std::string& s) { return s.ends_with("/" + bd + "_wrapper.v") || s.ends_with("/" + bd + "_wrapper.vhd"); }))
            tcl += "make_wrapper -top -files [get_files " + word(f) + "]\nread_verilog " + word(f.substr(0, f.rfind('/')) + "/hdl/" + bd + "_wrapper.v") + "\n";
    }
    for (const std::string& f : x.constraints) tcl += "read_xdc " + word(f) + "\n";
    for (const std::string& f : x.other) tcl += "# (not read here: " + rel(f) + "; the project's own runs build it)\n";
    std::string opts;  // (its include folders and defines, as synth_design takes them)
    if (!x.incdirs.empty()) {
        std::vector<std::string> dirs;
        for (const std::string& i : x.incdirs) dirs.push_back(rel(i));
        opts += " -include_dirs " + tcl_list_of(dirs);
    }
    if (!x.defines.empty()) opts += " -verilog_define " + tcl_list_of(x.defines);
    tcl += "synth_design -top " + tcl_word_of(top) + " -part $part" + opts + "\nwrite_checkpoint -force build/post_synth.dcp\nopt_design\nplace_design\nroute_design\n"
           "write_checkpoint -force build/post_route.dcp\nreport_timing_summary -max_paths 20 -report_unconstrained -file build/timing.rpt\nreport_utilization -file build/utilization.rpt\nreport_utilization -hierarchical -file build/hierarchy.rpt\n"
           "report_power -file build/power.rpt\nreport_methodology -file build/methodology.rpt\nreport_cdc -file build/cdc.rpt\n"
           "write_bitstream -force " + tcl_word_of("build/" + top + ".bit") + "\n";
    std::vector<std::pair<std::string, std::string>> out = {{"files.f", list},
            {"build.tcl", tcl},
            {".blit/xpr_runs.tcl", "# " + shown + "'s own runs, the project kept as it is (blit's \"Vivado project's runs\" task).\nopen_project " + tcl_braced(base) + "\nreset_run synth_1\n"
                                   "launch_runs impl_1 -to_step write_bitstream -jobs 4\nwait_on_run impl_1\nputs \"Bitstream: [get_property DIRECTORY [get_runs impl_1]]\"\n"}};
    if (!x.sim_top.empty()) out.emplace_back(".blit/xpr_sim.sh", sim_script(x, dir, shown));
    return out;
}

std::vector<std::pair<std::string, std::string>> xpr_tasks(const Xpr& x, const std::string& cwd) {
    std::vector<std::pair<std::string, std::string>> out;
    auto add = [&](std::string label, const std::string& command, const char* kind) {
        if (!cwd.empty()) label += " (" + cwd + ")";
        out.emplace_back(label, "{ \"label\": " + json_text(label) + ", \"command\": " + json_text(command) + (cwd.empty() ? "" : ", \"cwd\": " + json_text(cwd)) + ", \"kind\": \"" + kind + "\" }");
    };
    // (Vivado makes no folder for its log: without one it writes none.)
    add("Vivado build", "mkdir -p build && vivado -mode batch -nojournal -log build/vivado.log -source build.tcl", "synthesis");
    add("Vivado project's runs", "vivado -mode batch -nojournal -nolog -source .blit/xpr_runs.tcl", "synthesis");
    if (x.sim_top.empty()) return out;
    add("Simulate " + x.sim_top, "sh .blit/xpr_sim.sh", "simulation");
    return out;
}

}  // namespace blit
