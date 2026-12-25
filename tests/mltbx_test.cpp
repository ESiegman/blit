// A MATLAB toolbox (mltbx.hpp): its identifier, its version from
// Contents.m, and the pages.
#include <cstdio>
#include <string>

#include "mltbx.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const std::string id = mltbx_uuid("filters");
    check("the same each time", mltbx_uuid("filters"), id);
    check("another for another name", std::to_string(mltbx_uuid("filter") != id), "1");
    check("its form", std::to_string(id.size()) + id.substr(8, 1) + id.substr(13, 1) + id.substr(14, 1) + id.substr(18, 1) + id.substr(23, 1), "36--4--");
    check("its variant", std::to_string(std::string("89ab").find(id[19]) != std::string::npos), "1");

    check("version", mltbx_version("% FILTERS  Filters for the lab\n% Version 1.2 (R2026b) 09-Dec-2026\n%\n% Files\n"), "1.2.0");
    check("version, three parts", mltbx_version("%   Version 2.0.13 09-Dec-2026\n"), "2.0.13");
    check("none", mltbx_version("% Files\n%   lowpass - a filter\n"), "1.0.0");
    check("toolbox prj", std::to_string(mltbx_is_toolbox_prj("<deployment-project plugin=\"plugin.toolbox\" plugin-version=\"1.0\">")) + std::to_string(mltbx_is_toolbox_prj("<deployment-project plugin=\"plugin.apptool\">")), "10");

    MlPackaged p;
    p.path = "/p/release/filters.mltbx", p.name = "filters", p.version = "1.2.0", p.id = id, p.bytes = 2048;
    p.files = {"/p/lowpass.m", "/p/doc/GettingStarted.mlx"};
    p.products = {{"MATLAB", "26.2", true}, {"Signal Processing Toolbox", "26.2", true}};
    const std::string md = mltbx_markdown(p, "/p");
    check("title", md.substr(0, md.find('\n')), "# Toolbox filters 1.2.0");
    check("where and how large", std::to_string(md.find("[release/filters.mltbx](/p/release/filters.mltbx) (2.0 KB)") != std::string::npos), "1");
    check("products", std::to_string(md.find("| Signal Processing Toolbox | 26.2 |") != std::string::npos), "1");
    check("files", std::to_string(md.find("## Files (2)\n\n- [lowpass.m](/p/lowpass.m)\n- [doc/GettingStarted.mlx](/p/doc/GettingStarted.mlx)\n") != std::string::npos), "1");

    const std::string d = mldeps_markdown("/p/run.m", {"/p/run.m", "/p/lowpass.m", "/opt/lib/helper.m"}, {{"MATLAB", "26.2", true}}, "/p");
    check("deps title", d.substr(0, d.find('\n')), "# What run.m needs");
    check("only MATLAB", std::to_string(d.find("Only MATLAB itself") != std::string::npos), "1");
    check("the project's", std::to_string(d.find("## The project's files (1)\n\n- [lowpass.m](/p/lowpass.m)\n") != std::string::npos), "1");
    check("outside", std::to_string(d.find("## Files outside the project (1)") != std::string::npos && d.find("[/opt/lib/helper.m](/opt/lib/helper.m)") != std::string::npos), "1");
    const std::string s = mldeps_markdown("/p/run.m", {"/p/run.m", "/p/my lib/low (2).m"}, {}, "/p");
    check("a path with a space and brackets: whole", std::to_string(s.find("[my lib/low (2).m](</p/my lib/low (2).m>)") != std::string::npos), "1");
    // What a run said it needs and has not got.
    const auto need = matlab_missing_products("Error using foo\n'rigidBodyTree' requires Robotics System Toolbox.\n\nError in main (line 3)\n"
                                              "'rosnode' requires one of the following:\n  ROS Toolbox\n  Robotics System Toolbox\n"
                                              "'x' requires more memory than there is.\n'rigidBodyTree' requires Robotics System Toolbox.\n");
    check("missing products", std::to_string(need.size()) + (need.size() == 2 ? ":" + need[0] + "|" + need[1] : ""), "2:Robotics System Toolbox|ROS Toolbox");
    std::string others;
    for (const std::string& n : matlab_missing_products("'a' requires Stateflow.\n'b' requires Simscape Electrical.\n'c' requires Fixed-Point Designer.\n'd' requires Simulink.\n'e' requires Java.\n"
                                                        "'f' requires one of the following:\n  Simulink Coder\n  HDL Coder\n'g' requires Polyspace Bug Finder.\n'h' requires a license.\n"))
        others += n + "|";
    check("products not called a toolbox", others, "Stateflow|Simscape Electrical|Fixed-Point Designer|Simulink|Simulink Coder|Polyspace Bug Finder|");
    check("mpm's name", mpm_product("Signal Processing Toolbox"), "Signal_Processing_Toolbox");
    const std::string mpm = mpm_install_script("R2025b", "/Applications/MATLAB_R2025b.app", {"MATLAB Coder", "Embedded Coder"});
    check("mpm install", std::to_string(mpm.find("install --release='R2025b' --destination='/Applications/MATLAB_R2025b.app' --products 'MATLAB_Coder' 'Embedded_Coder'") != std::string::npos), "1");
    check("codegen args from its comment", codegen_default_args("function y = fir(x)\n%#codegen\n% codegen -args {zeros(1,64,'single')}\n"), "{zeros(1,64,'single')}");
    check("codegen args from its inputs", codegen_default_args("% FIR\nfunction [y, z] = fir(x, h, varargin)\n"), "{0, 0}");
    check("codegen args: none", codegen_default_args("function y = f()\n"), "{}");
    check("copied", std::to_string(codegen_copied("fir.c")) + std::to_string(codegen_copied("rtwtypes.h")) + std::to_string(codegen_copied("_coder_fir_api.c")) + std::to_string(codegen_copied("fir_mex.c")) + std::to_string(codegen_copied("buildInfo.mat")), "11000");
    check("cmake", std::to_string(codegen_cmake_block("fir_coder", "blinky").find("target_sources(blinky PRIVATE ${FIR_CODER_SOURCES})") != std::string::npos), "1");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("mltbx: all passed\n");
    return failed ? 1 : 0;
}
