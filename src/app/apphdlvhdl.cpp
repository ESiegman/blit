// "Run this testbench" for a VHDL testbench (an entity with no ports): the
// design's VHDL sources analysed as VHDL-2008 in the file list's order
// (else those beside it and in the project's rtl/, src/ and hdl/), the
// testbench last, elaborated and run by blit.opt.hdl.simulator ("ghdl" or
// "nvc"; "auto" or a Verilog one: GHDL where it is installed, else nvc,
// else Vivado's xsim), its waves in build/TB.vcd, which opens in a wave
// tab as the run ends (as a Verilog testbench's does).
#include <algorithm>
#include <memory>

#include "apphdlvhdl.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "svconfig.hpp"

namespace blit {

namespace {

std::string parent(const std::string& p) { return p.substr(0, p.rfind('/') == std::string::npos ? 0 : p.rfind('/')); }

// A path as a command run in `dir` names it: from there, where it is under it.
std::string from_dir(const std::string& path, const std::string& dir) {
    if (path.size() > dir.size() + 1 && path.starts_with(dir) && path[dir.size()] == '/') return path.substr(dir.size() + 1);
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

}  // namespace

void VhdlBenchFeature::run_vhdl_testbench(const std::string& which) {
    Doc* d = docs_.front_doc();
    if (!d || !vhdl_source_name(d->ed.path)) return status_.notify("Open a VHDL testbench (an entity with no ports)", 1);
    std::string top = which;
    if (top.empty()) {
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        for (const auto& [l, n] : hdl_tools_.hdl_benches(*d))
            if (l <= line || top.empty()) top = n;
    }
    if (top.empty()) return status_.notify("No testbench in this file: an entity with no ports", 1);
    const std::string tb = full_path(d->ed.path);
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent(tb);
    std::vector<std::string> files;
    if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(); fl && !fl->files.empty()) {
        for (const std::string& f : fl->files)
            if (vhdl_source_name(f)) files.push_back(f);
    } else {
        std::vector<std::string> dirs = {parent(tb)};
        for (const std::string& base : {parent(parent(tb)), root})
            for (const char* sub : {"rtl", "src", "hdl"}) dirs.push_back(base + "/" + sub);
        for (size_t k = 0; k < dirs.size(); ++k) {
            if (std::find(dirs.begin(), dirs.begin() + static_cast<std::ptrdiff_t>(k), dirs[k]) != dirs.begin() + static_cast<std::ptrdiff_t>(k)) continue;  // (each folder once)
            std::vector<std::string> here;
            for (const FsEntry& e : fs_list(dirs[k]))
                if (!e.dir && vhdl_source_name(e.name)) here.push_back(dirs[k] + "/" + e.name);
            std::ranges::sort(here);
            files.insert(files.end(), here.begin(), here.end());
        }
    }
    // (the testbench last: what it instantiates analysed before it)
    std::erase(files, tb);
    files.push_back(tb);
    std::string sim = workspace_.config().hdl_simulator;
    if (sim != "ghdl" && sim != "nvc" && sim != "xsim") sim = "auto";
    if (sim == "auto" && !is_remote(root))
        sim = !Lsp::find_program("ghdl").empty() ? "ghdl" : !Lsp::find_program("nvc").empty() ? "nvc" : !Lsp::find_program("xvhdl").empty() ? "xsim" : "ghdl";
    std::string srcs;
    for (const std::string& f : files) srcs += " " + sh_word(from_dir(f, root));
    const std::string vcd = "build/" + top + ".vcd";
    auto command = [&](const std::string& s) -> std::string {
        if (s == "nvc")
            return "mkdir -p build && nvc --std=2008 --work=work:build/work -a" + srcs + " -e " + sh_word(top) + " -r --format=vcd --wave=" + sh_word(vcd);
        if (s == "xsim")
            return "mkdir -p build && xvhdl --nolog --2008" + srcs + " && xelab --nolog -debug typical " + sh_word(top) + " -s " + sh_word(top + "_sim") + " && " +
                   xsim_waves_script(vcd, "build/blit_waves.tcl") + " && xsim --nolog " + sh_word(top + "_sim") + " -tclbatch build/blit_waves.tcl";
        return "mkdir -p build && ghdl -i --std=08 --workdir=build" + srcs + " && ghdl -m --std=08 --workdir=build " + sh_word(top) + " && ghdl -r --std=08 --workdir=build " +
               sh_word(top) + " --vcd=" + sh_word(vcd);
    };
    // (Another machine's: whichever is installed there, asked in the command itself.)
    const std::string cmd = sim == "auto" ? "if command -v ghdl >/dev/null 2>&1; then " + command("ghdl") + "; elif command -v nvc >/dev/null 2>&1; then " + command("nvc") +
                                                "; elif command -v xvhdl >/dev/null 2>&1; then " + command("xsim") + "; else " + command("ghdl") + "; fi"
                                          : command(sim);
    BuildTask t;
    t.name = "Testbench " + top;
    t.cmd = cmd;
    t.kind = "simulation";
    build_.run_task(root, cmd, t);
}

}  // namespace blit
