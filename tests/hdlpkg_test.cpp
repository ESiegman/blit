// HDL package managers' files (hdlpkg.hpp): a FuseSoC core with an anchor,
// a merge key, an include file and a conditional fileset (the one
// FuseSoC 2.4 set up as tests/hdlpkg's: its files are the same, in the same
// order), a dependency of it; a Bender package with groups, defines and
// target expressions.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "hdlpkg.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string list(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/hdlpkg";
    check("anchors and a merge key", yaml_expand_anchors("t:\n  default: &d\n    a: 1\n    b: [x]\n  sim:\n    <<: *d\n    b: [y]\n"), "t:\n  default:\n    a: 1\n    b: [x]\n  sim:\n    a: 1\n    b: [y]\n");
    std::vector<HdlCore> cores(3);
    std::string why;
    check("the core read", fusesoc_read(slurp(dir + "/uart.core"), "/p/uart.core", &cores[0], &why) ? "yes" : why, "yes");
    check("its dependency read", fusesoc_read(slurp(dir + "/utils.core"), "/p/lib/utils/utils.core", &cores[1], &why) ? "yes" : why, "yes");
    check("the package read", bender_read(slurp(dir + "/Bender.yml"), "/b/Bender.yml", &cores[2], &why) ? "yes" : why, "yes");
    const HdlCore& u = cores[0];
    check("its name and dependencies", u.name + " | " + list(u.depends), "::uart:0.1 | ::utils:1.0");
    std::string ts;
    for (const HdlTarget& t : u.targets) ts += t.name + "(" + t.toplevel + "," + t.tool + ":" + list(t.filesets) + ") ";
    check("its targets, the merge key's", ts, "default(uart,:rtl) sim(tb,verilator:rtl tool_verilator ? (tb)) ");
    check("an include file's folder", u.filesets.empty() ? "" : list(u.filesets[0].files) + " | inc " + list(u.filesets[0].incdirs), "rtl/uart_pkg.sv rtl/uart.sv | inc rtl");
    std::string name;
    check("a flag that holds", fusesoc_use("tool_verilator ? (tb)", "sim", "verilator", &name) ? name : "no", "tb");
    check("one that does not", fusesoc_use("tool_verilator ? (tb)", "sim", "icarus", &name) ? "yes" : "no", "no");
    check("a negated one", fusesoc_use("!target_synth ? (sim)", "sim", "x", &name) ? name : "no", "sim");
    HdlFiles f = hdl_core_files(cores, 0, "sim", "verilator");
    check("the target's files, its dependency's first (as FuseSoC's EDAM lists them)", list(f.files), "/p/lib/utils/sync.sv /p/rtl/uart_pkg.sv /p/rtl/uart.sv /p/tb/tb.sv");
    check("and its include folder", list(f.incdirs) + " | " + list(f.cores), "/p/rtl | ::utils:1.0 ::uart:0.1");
    f = hdl_core_files(cores, 0, "sim", "icarus");
    check("another tool: the testbench's fileset not taken", list(f.files), "/p/lib/utils/sync.sv /p/rtl/uart_pkg.sv /p/rtl/uart.sv");
    HdlCore colons;
    check("a core named with colons alone: refused", fusesoc_read("CAPI=2:\nname: \"::\"\n", "/p/x.core", &colons, &why) ? "yes" : why, "no name: (a CAPI2 core's VLNV)");
    const HdlCore& b = cores[2];
    check("the package's dependencies and targets", b.name + " | " + list(b.depends) + " | " + (b.targets.empty() ? "" : b.targets[0].name + "," + b.targets.back().name), "axi | common_cells | simulation,test");
    f = hdl_core_files(cores, 2, "", "");
    check("no target: the plain sources", list(f.files) + " | " + list(f.incdirs) + " | " + list(f.defines) + " | missing " + list(f.missing),
          "/b/src/axi_pkg.sv /b/src/axi_intf.sv | /b/include | FOO=1 | missing common_cells");
    f = hdl_core_files(cores, 2, "test", "");
    check("target test: any(simulation, test) holds", list(f.files), "/b/src/axi_pkg.sv /b/src/axi_intf.sv /b/test/tb.sv");
    check("all and not", std::string(bender_target("all(rtl, not(asic))", {"rtl"}) ? "y" : "n") + (bender_target("all(rtl, not(asic))", {"rtl", "asic"}) ? "y" : "n") + (bender_target("*", {}) ? "y" : "n"), "yny");
    check("the -f file", hdl_flist(hdl_core_files(cores, 2, "", "")), "+incdir+/b/include\n+define+FOO=1\n/b/src/axi_pkg.sv\n/b/src/axi_intf.sv\n");
    const std::string md = hdl_cores_markdown(cores, "/p");
    check("the page", md.substr(0, md.find("## ::utils")),
          "# HDL cores\n\n## ::uart:0.1 (FuseSoC)\n\n[uart.core](/p/uart.core): A small UART\n\nDepends on: ::utils:1.0.\n\n| Target | Top level | Tool | Filesets |\n|---|---|---|---|\n"
          "| default | uart | \xE2\x80\x94 | rtl |\n| sim | tb | verilator | rtl, tool_verilator ? (tb) |\n\n2 filesets, 3 files.\n\n");
    check("a dependency not here", md.find("common_cells (not in the project: bender checkout).") != std::string::npos ? "yes" : md, "yes");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("hdlpkg: all passed\n");
    return failed ? 1 : 0;
}
