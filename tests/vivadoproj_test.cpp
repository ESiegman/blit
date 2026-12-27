// A Vivado project read (vivadoproj.hpp): its part and tops, its files by
// file set and kind ($PPRDIR and $PSRCDIR made paths, a/../b made b), its
// include folders and defines.
#include <cstdio>
#include <string>
#include <vector>

#include "vivadoproj.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += s + " ";
    return out;
}

int main() {
    const std::string xpr = R"(<?xml version="1.0" encoding="UTF-8"?>
<Project Version="7" Path="/p/blinky.xpr">
  <Configuration>
    <Option Name="Part" Val="xc7a35tcpg236-1"/>
  </Configuration>
  <FileSets Version="1" Minor="31">
    <FileSet Name="sources_1" Type="DesignSrcs" RelSrcDir="$PSRCDIR/sources_1">
      <File Path="$PSRCDIR/sources_1/new/top.sv"/>
      <File Path="$PPRDIR/../rtl/alu.vhd"/>
      <File Path="$PPRDIR/ip/clk.xci"/>
      <File Path="$PPRDIR/mem/rom.mem"/>
      <Config>
        <Option Name="TopModule" Val="top"/>
        <Option Name="VerilogDir" Val="[file normalize &quot;$PPRDIR/../inc&quot;] $PPRDIR/inc2"/>
        <Option Name="VerilogDefine" Val="SIM=1 FAST"/>
      </Config>
    </FileSet>
    <FileSet Name="constrs_1" Type="Constrs">
      <File Path="$PPRDIR/pins.xdc"/>
    </FileSet>
    <FileSet Name="sim_1" Type="SimulationSrcs">
      <File Path="tb/tb_top.sv"/>
      <Config><Option Name="TopModule" Val="tb_top"/></Config>
    </FileSet>
  </FileSets>
</Project>
)";
    const Xpr x = xpr_read(xpr, "/p", "blinky");
    check("part", x.part, "xc7a35tcpg236-1");
    check("tops", x.top + " " + x.sim_top, "top tb_top");
    check("sources", joined(x.sources), "/p/blinky.srcs/sources_1/new/top.sv /rtl/alu.vhd ");
    check("IPs and other files", joined(x.ips) + "| " + joined(x.other), "/p/ip/clk.xci | /p/mem/rom.mem ");
    check("constraints", joined(x.constraints), "/p/pins.xdc ");
    check("simulation", joined(x.sim), "/p/tb/tb_top.sv ");
    check("include folders", joined(x.incdirs), "/inc /p/inc2 ");
    check("defines", joined(x.defines), "SIM=1 FAST ");
    // What importing it writes: plain names as they are.
    const auto written = [](const Xpr& of, const char* file) {
        for (const auto& [path, text] : xpr_files(of, "/p", "blinky.xpr"))
            if (path == file) return text;
        return std::string("(no such file)");
    };
    check("files.f", written(x, "files.f"),
          "// blinky.xpr's sources (imported by blit), the simulation's after them.\n+incdir+/inc\n+incdir+inc2\n+define+SIM=1\n+define+FAST\nblinky.srcs/sources_1/new/top.sv\ntb/tb_top.sv\n--top top\n");
    // Names with a space, a quote, a semicolon, a dollar, a bracket or a new
    // line in them: each still one word of the list, Tcl, the shell and JSON.
    const std::string odd = R"(<Project><FileSets>
<FileSet Name="sources_1" Type="DesignSrcs"><File Path="$PPRDIR/my rtl/a;b $[c].sv"/><File Path="$PPRDIR/{x.v"/><File Path="$PPRDIR/-y.v"/>
<Config><Option Name="TopModule" Val="t;&quot;u
v"/><Option Name="VerilogDefine" Val="A=[b] C"/></Config></FileSet>
<FileSet Name="sim_1" Type="SimulationSrcs"><File Path="tb/it's &quot;tb&quot;.sv"/><Config><Option Name="TopModule" Val="tb x"/></Config></FileSet>
</FileSets></Project>)";
    const Xpr o = xpr_read(odd, "/p", "blinky");
    check("one line each", o.top, "t;\"u v");
    const std::string tcl = written(o, "build.tcl"), tasks = [&] {
        std::string all;
        for (const auto& [label, entry] : xpr_tasks(o, "")) all += entry + "\n";
        return all;
    }();
    const auto has = [](const std::string& text, const std::string& want) { return text.find(want) != std::string::npos ? std::string("yes") : "no, in:\n" + text; };
    check("Tcl: a file", has(tcl, "read_verilog -sv {my rtl/a;b $[c].sv}\n"), "yes");
    check("Tcl: a brace in it", has(tcl, "read_verilog \"{x.v\"\n"), "yes");
    check("Tcl: a dash before it", has(tcl, "read_verilog ./-y.v\n"), "yes");
    check("Tcl: the top and the defines", has(tcl, "synth_design -top {t;\"u v} -part $part -verilog_define [list {A=[b]} C]\n"), "yes");
    check("Tcl: the bitstream", has(tcl, "write_bitstream -force {build/t;\"u v.bit}\n"), "yes");
    check("its simulation's task", has(tasks, R"("command": "sh .blit/xpr_sim.sh")"), "yes");
    const std::string sim = written(o, ".blit/xpr_sim.sh");
    check("the shell: its files", has(sim, R"(xvlog --nolog --sv -d 'A=[b]' -d C 'my rtl/a;b $[c].sv' '{x.v' ./-y.v 'tb/it'\''s "tb".sv')" "\n"), "yes");
    check("and its top, with AMD's primitives and its waves", has(sim, "xelab --nolog -debug typical 'tb x' $amd -s 'tb x_sim'\n") + has(sim, "'build/tb x.vcd' 'tb x' > build/blit_waves.tcl\nexec xsim --nolog 'tb x_sim' -tclbatch"), "yesyes");
    check("a design in VHDL, its testbench not", has(written(xpr_read(R"(<Project><FileSets><FileSet Name="sources_1" Type="DesignSrcs"><File Path="$PPRDIR/a.vhd"/></FileSet>
<FileSet Name="sim_1" Type="SimulationSrcs"><File Path="$PPRDIR/tb.sv"/><Config><Option Name="TopModule" Val="tb"/></Config></FileSet></FileSets></Project>)", "/p", "b"), ".blit/xpr_sim.sh"),
                                                    "xvhdl --nolog --2008 a.vhd\nxvlog --nolog --sv tb.sv\n"), "yes");
    check("JSON: its label", has(tasks, "\"label\": \"Simulate tb x\""), "yes");
    check("no folder said for a project in the working folder", tasks.find("cwd") == std::string::npos ? "none" : tasks, "none");
    check("a project in a folder of it", xpr_tasks(x, "v/p").front().second,
          R"x({ "label": "Vivado build (v/p)", "command": "mkdir -p build && vivado -mode batch -nojournal -log build/vivado.log -source build.tcl", "cwd": "v/p", "kind": "synthesis" })x");
    check("the list", has(written(o, "files.f"), "\"my rtl/a;b $[c].sv\"\n{x.v\n./-y.v\n'tb/it's \"tb\".sv'\n"), "yes");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("vivadoproj: all passed\n");
    return failed ? 1 : 0;
}
