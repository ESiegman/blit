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
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("vivadoproj: all passed\n");
    return failed ? 1 : 0;
}
