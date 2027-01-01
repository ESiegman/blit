// Vitis HLS (hls.hpp): csynth.rpt's modules and loops, the co-simulation
// report, the page made of them; a project found (the unified flow's
// config, the classic flow's hls.app) and each step's command. The
// reports in tests/hls are written by hand in Vitis HLS's layout, but
// schedule/vitis2026's, which Vitis HLS 2026.2 wrote (that folder's README).
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "amdtools.hpp"
#include "hls.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void has(const char* what, const std::string& md, const std::string& want) {
    if (md.find(want) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s\n", what, want.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/hls";
    HlsReport r;
    std::string why;
    if (!hls_read_csynth(slurp(dir + "/csynth.rpt"), &r, &why)) {
        std::printf("FAIL: csynth.rpt not read: %s\n", why.c_str());
        return 1;
    }
    check("top, version, device, solution", r.top + " | " + r.version + " | " + r.device + " | " + r.solution, "fir | 2026.2 | xczu7ev-ffvc1156-2-e | hls");
    check("rows", std::to_string(r.rows.size()), "6");
    if (r.rows.size() == 6) {
        const HlsRow& m = r.rows[4];
        check("a loop: depth, name, latency, iteration latency, II, trip, pipelined, issue", std::to_string(m.depth) + " " + (m.loop ? "loop " : "module ") + m.name + " " + m.latency + " " + m.iteration + " " + m.interval + " " + m.trip + " " + m.pipelined + " " + m.issue, "2 loop MAC_LOOP 3979 9 31 128 yes II");
        const HlsRow& top = r.rows[0];
        check("the top: its resources", top.bram + " | " + top.dsp + " | " + top.ff + " | " + top.lut + " | " + top.uram, "1 (~0%) | 2 (~0%) | 1021 (~0%) | 1630 (~0%) | ");
        check("a module one in", std::to_string(r.rows[1].depth) + (r.rows[1].loop ? " loop" : " module"), "1 module");
    }
    if (!hls_read_cosim(slurp(dir + "/fir_cosim.rpt"), &r)) std::printf("FAIL: the co-simulation report not read\n"), ++failed;
    check("co-simulation: Verilog only (VHDL NA)", r.cosim.size() == 1 ? r.cosim[0].rtl + " " + r.cosim[0].status + " " + r.cosim[0].latency_max + " " + r.cosim[0].interval_min + " " + r.cosim[0].total : "?", "Verilog Pass 4115 4116 16463");
    HlsReport own;
    if (!hls_read_cosim(slurp(dir + "/fir_cosim_2026.rpt"), &own)) std::printf("FAIL: 2026.2's own co-simulation report not read\n"), ++failed;
    check("co-simulation: 2026.2's own", own.cosim.size() == 1 ? own.cosim[0].rtl + " " + own.cosim[0].status + " " + own.cosim[0].latency_max + " " + own.cosim[0].interval_min + " " + own.cosim[0].total : "?", "Verilog Pass 35 NA 35");
    const std::string md = hls_markdown(r);
    has("heading", md, "# HLS: fir\n\nVitis HLS 2026.2 \xC2\xB7 xczu7ev-ffvc1156-2-e \xC2\xB7 solution hls\n");
    has("II not met", md, "- Loop `MAC_LOOP`: the initiation interval asked for was not met (31 achieved)\n");
    has("a loop not pipelined", md, "- Loop `STORE_LOOP` is not pipelined: each of its 4 iterations takes 1 cycles in turn\n");
    has("a loop's row", md, "| \xC2\xB7 \xC2\xB7 loop MAC_LOOP | 3979 | 13.130 | 9 | 31 | 128 | yes | II | 2.43 |  |  |  |  |  |\n");
    has("co-simulation row", md, "| Verilog | Pass | 4115 | 4115 | 4115 | 4116 | 4116 | 4116 | 16463 |\n");
    const std::vector<ReportTable> tables = hls_tables(r);
    std::string mac;
    if (tables.size() == 2 && tables[0].rows.size() == 6)
        for (const size_t k : {4, 0})
            for (const std::string& c : tables[0].rows[k]) mac += c + "|";
    check("its rows as a table's: what each is in, figures alone", mac, "MAC_LOOP|loop|fir_Pipeline_MAC_LOOP|3979|13.130|9|31|128|yes|II|2.43||||||fir|module||4115|13.578||4116||no|II|0.00|1|2|1021|1630||");
    check("the co-simulation's", tables.size() == 2 && tables[1].rows.size() == 1 ? tables[1].name + " " + tables[1].rows[0].back() : "?", "C/RTL co-simulation 16463");
    if (hls_read_csynth("hello\n", &r, &why) || why.find("not a Vitis HLS") == std::string::npos) std::printf("FAIL: not a report: %s\n", why.c_str()), ++failed;

    // What Vitis HLS 2026.2 wrote: another order of columns, a heading over two of them, why an interval was missed.
    HlsReport real;
    if (!hls_read_csynth(slurp(dir + "/schedule/vitis2026/hls/hls/syn/report/csynth.rpt"), &real, &why)) std::printf("FAIL: 2026.2's csynth.rpt not read: %s\n", why.c_str()), ++failed;
    const std::string page = hls_markdown(real);
    has("2026.2: heading", page, "# HLS: dsp\n\nVitis HLS 2026.2 \xC2\xB7 xc7a35t-cpg236-1 \xC2\xB7 solution hls\n");
    has("2026.2: the top", page, "| dsp | 4866 | 4.866e+04 |  | 4867 |  | no |  | 0.39 |  | 1 (1%) | 341 (~0%) | 752 (3%) |  |\n");
    has("2026.2: a loop short of its interval", page, "loop count | 128 | 1.280e+03 | 3 | 2 | 64 | yes | II | 7.30 |  |  |  |  |  |\n");
    has("2026.2: and why", page, "- Loop `count`: the initiation interval asked for was not met (2 achieved; resource limitation)\n");
    has("2026.2: a loop not pipelined", page, "- Loop `samples` is not pipelined: each of its 64 iterations takes 76 cycles in turn\n");

    // Projects.
    std::map<std::string, std::string> fs = {{"fir/hls_config.cfg", "part=xczu7ev\n[hls]\nsyn.top=fir\n"}, {"other/x.cfg", "[hls]\n"}, {"board.cfg", "baud=9600\n"}};
    auto read = [&](const std::string& f) { return fs.contains(f) ? fs[f] : std::string(); };
    HlsProject p;
    if (!hls_find({"board.cfg", "other/deep/x.cfg", "fir/hls_config.cfg"}, read, &p)) std::printf("FAIL: the unified project not found\n"), ++failed;
    check("unified: the shallowest config", std::string(p.unified ? "unified " : "classic ") + p.dir + " " + p.config, "unified fir hls_config.cfg");
    check("unified: C simulation", hls_command(p, HlsStep::kCsim), "vitis-run --mode hls --csim --config hls_config.cfg --work_dir hls");
    check("unified: synthesis", hls_command(p, HlsStep::kSynth), "v++ -c --mode hls --config hls_config.cfg --work_dir hls");
    check("unified: co-simulation", hls_command(p, HlsStep::kCosim), "vitis-run --mode hls --cosim --config hls_config.cfg --work_dir hls");
    check("unified: its reports", hls_report_dir(p), "hls");
    HlsProject c;
    if (!hls_find({"hw/fir_prj/hls.app", "hw/fir_prj/opt/opt.aps", "hw/fir.cpp"}, read, &c)) std::printf("FAIL: the classic project not found\n"), ++failed;
    check("classic: project and solution", std::string(c.unified ? "unified " : "classic ") + c.dir + " " + c.project + " " + c.solution + " " + c.tool, "classic hw fir_prj opt vitis_hls");
    check("classic: synthesis", hls_command(c, HlsStep::kSynth), "printf '%s\\n' 'open_project fir_prj' 'open_solution opt' csynth_design exit > .blit-hls.tcl && vitis_hls -f .blit-hls.tcl");
    check("classic: its reports", hls_report_dir(c), "fir_prj/opt");
    check("classic: where a step runs", hls_place("/w", &c) + " " + c.project + " " + c.script, "/w/hw fir_prj .blit-hls.tcl");
    // The project's own folder is the one opened: run from the folder it is in, by its name.
    HlsProject in;
    if (!hls_find({"hls.app", "sol one/sol one.aps", "fir.cpp"}, read, &in)) std::printf("FAIL: the project's own folder not found\n"), ++failed;
    check("the project's own folder: where a step runs", hls_place("/w/fir_prj", &in) + " " + in.project, "/w fir_prj");
    check("the project's own folder: synthesis", hls_command(in, HlsStep::kSynth),
          "printf '%s\\n' 'open_project fir_prj' 'open_solution {sol one}' csynth_design exit > fir_prj/.blit-hls.tcl && vitis_hls -f fir_prj/.blit-hls.tcl");
    check("the project's own folder: its reports", hls_report_dir(in), "fir_prj/sol one");
    HlsProject odd = c;
    odd.project = "my [exec x]", odd.solution = "a}{ $b\\";
    check("names as one Tcl word each", hls_command(odd, HlsStep::kSynth),
          "printf '%s\\n' 'open_project {my [exec x]}' 'open_solution \"a}{ \\$b\\\\\"' csynth_design exit > .blit-hls.tcl && vitis_hls -f .blit-hls.tcl");
    HlsProject none;
    if (hls_find({"board.cfg", "src/main.c"}, read, &none)) std::printf("FAIL: a .cfg that isn't HLS's taken for one\n"), ++failed;

    // The newest of AMD's tools, by its version as numbers, wherever an
    // installer put it (amdtools.hpp); run by a real sh, with a home of its own.
    const char* tmp = std::getenv("TMPDIR");
    const std::string home = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-hls-test home";
    std::filesystem::remove_all(home);
    const auto tool = [&](const std::string& rel) {
        std::filesystem::create_directories(std::filesystem::path(home + "/Xilinx/" + rel).parent_path());
        std::ofstream(home + "/Xilinx/" + rel) << "x";
    };
    const auto newest = [&](const std::string& script) {
        std::ofstream(home + "/find.sh") << script << "\n";
        std::string out;
        if (FILE* sh = ::popen(("HOME='" + home + "' /bin/sh '" + home + "/find.sh'").c_str(), "r")) {
            char b[512];
            while (std::fgets(b, sizeof b, sh)) out += b;
            ::pclose(sh);
        }
        while (!out.empty() && out.back() == '\n') out.pop_back();
        return out.starts_with(home) ? out.substr(home.size() + 8) : out;
    };
    std::filesystem::create_directories(home);
    if (newest(amd_newest({"Vivado"}, "bin/vivado")).empty()) {  // (a machine with a real one: not looked at)
        tool("Vivado/2024.2/bin/vivado"), tool("Vivado/2023.1/bin/vivado");
        check("the layout before 2025.1", newest(amd_newest({"Vivado"}, "bin/vivado")), "Vivado/2024.2/bin/vivado");
        tool("2025.1/Vivado/bin/vivado");
        check("a later version, in the other layout", newest(amd_newest({"Vivado"}, "bin/vivado")), "2025.1/Vivado/bin/vivado");
        tool("2025.1.1/Vivado/bin/vivado"), tool("2025.10/Vivado/bin/vivado");
        check("as numbers, not letters", newest(amd_newest({"Vivado"}, "bin/vivado")), "2025.10/Vivado/bin/vivado");
        tool("Vitis_HLS/2023.2/include/ap_int.h"), tool("2025.1/Vitis/include/ap_int.h");
        check("either tool", newest(amd_newest({"Vitis", "Vitis_HLS"}, "include/ap_int.h")), "2025.1/Vitis/include/ap_int.h");
        check("found by a step that runs on without it on the PATH", newest("PATH=/usr/bin:/bin; " + std::string("x=$(") + amd_newest({"Vivado"}, "bin/vivado") + "); echo \"$x\""), "2025.10/Vivado/bin/vivado");
    }
    // Any of its programs, by name, in the folders BLIT_VIVADO_HOMES says.
    const auto amd = [&](const std::string& name) { return newest("BLIT_VIVADO_HOMES='" + home + "/none:" + home + "/Xilinx'; " + amd_function() + "amd " + name); };
    tool("2025.2/Vivado/bin/xsdb"), tool("2025.10/Vivado/bin/xsdb"), tool("Vitis/2024.1/gnu/microblaze/lin/bin/mb-gcc"), tool("2025.2/gnu/riscv/lin/bin/riscv64-unknown-elf-gdb");
    check("xsdb, beside the newest vivado", amd("xsdb"), "2025.10/Vivado/bin/xsdb");
    check("a compiler that comes with Vitis, before 2025.1", amd("mb-gcc"), "Vitis/2024.1/gnu/microblaze/lin/bin/mb-gcc");
    check("and after", amd("riscv64-unknown-elf-gdb"), "2025.2/gnu/riscv/lin/bin/riscv64-unknown-elf-gdb");
    check("one there is not", amd("hw_server"), "");
    std::filesystem::remove_all(home);
    std::string make = amd_newest_make({"Vivado"}, "bin/vivado"), back;
    for (size_t i = 0; i < make.size(); ++i) back += make[i], i += make.substr(i, 2) == "$$";
    check("in a Makefile, each $ twice", back, amd_newest({"Vivado"}, "bin/vivado"));
    check("versions as numbers", std::to_string(amd_version_compare("2024.2", "2025.1")) + std::to_string(amd_version_compare("2025.10", "2025.2")) + std::to_string(amd_version_compare("2025.1", "2025.1")) + std::to_string(amd_version_compare("2025.1", "2025.1.1")), "-110-1");
    check("ROCm's newest, by its numbers", rocm_newest({"/opt/rocm-6.9.0", "/opt/rocm-6.10.1", "/opt/rocm-6.2"}) + " " + rocm_newest({"/opt/rocm-6.10.1", "/opt/rocm/core-10.1", "/opt/rocm/core-10.0"}) + " " + rocm_newest({}), "/opt/rocm-6.10.1 /opt/rocm/core-10.1 ");
    check("the command for it", rocm_newest_command("/bin/rocgdb"), "ls -d /opt/rocm-*/bin/rocgdb /opt/rocm/core-*/bin/rocgdb 2>/dev/null | sort -t- -k2 -V | tail -n 1");
    check("what is one", std::string(amd_version("2025.1") ? "y" : "n") + (amd_version("Vivado") ? "y" : "n") + (amd_version(".") ? "y" : "n") + (amd_version("") ? "y" : "n"), "ynnn");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}
