// Where a Verilator simulation's time goes (simprof.hpp): verilator_profcfunc's
// and verilator_gantt's reports of a real two-thread run (Verilator 5.032,
// cut down: tests/simprof), the modules a source declares, the page.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "simprof.hpp"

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

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/simprof";
    SimProf p;
    simprof_cfuncs(slurp(dir + "/profcfunc.txt"), &p);
    std::string mods;
    for (const SimProfRow& r : p.by_module) mods += r.what + "=" + std::to_string(static_cast<int>(r.percent * 100)) + " ";
    check("by module", mods, "C++=8131 VLib=140 Vtop common code=1682 top=47 ");
    std::string blocks;
    for (const SimProfRow& r : p.code)
        if (r.type == "VBlock") blocks += r.module + ":" + std::to_string(r.line) + "x" + std::to_string(r.calls) + " ";
    check("the Verilog blocks", blocks, "top:12x149848 top:5x149624 top:19x145686 top:2x125463 ");
    check("the first function", p.code.empty() ? "" : p.code.front().type + " " + p.code.front().what, "C++ void VlWorkerThread::dequeWork<true>(VlWorkerThread::ExecRec*)");
    simprof_gantt(slurp(dir + "/gantt.txt"), &p);
    std::string sum;
    for (const std::string& s : p.summary) sum += s + "; ";
    check("the threads, measured", sum,
          "Total elapsed time: 1281255722 rdtsc ticks; Parallelized code: 49.28% of elapsed time; Total threads: 2; Total CPUs used: 2; Total mtasks: 5; Total yields: 21; "
          "Parallelized code, measured: Thread utilization: 24.63%; Parallelized code, measured: Speedup: 0.493x; All code, measured: Thread utilization: 37.50%; All code, measured: Speedup: 0.75x; ");
    std::string sec;
    for (const SimProfRow& r : p.sections) sec += std::to_string(r.depth) + r.what + " ";
    check("thread 0's sections, nested", sec, "0*TOTAL* 1eval 2loop nba 3func nba 3loop act 4trig act 4func act ");
    std::map<std::string, std::string> files;
    simprof_modules("// a module's comment: module not_one\nmodule automatic alu #(parameter W = 8) (input a);\nendmodule\nmacromodule x;\n  module_t m;\nmodule\n  fir(", "/p/top.sv", &files);
    std::string fs;
    for (const auto& [m, f] : files) fs += m + "@" + f + " ";
    check("the modules declared", fs, "alu@/p/top.sv fir@/p/top.sv ");
    files.clear();
    simprof_modules("/* module top\n module top */ string s = \"\\\"; module top \";\n", "/p/a.sv", &files);
    simprof_modules("module top;\nendmodule // module top\n", "/p/b.sv", &files);
    check("one an earlier file's comments and strings name", files["top"], "/p/b.sv");
    const std::string md = simprof_markdown(p, {{"top", "/p/top.sv"}}, "/p", "fast");
    check("a block's line a link", md.find("| 0.5% | 149848 | top ([top.sv:12](/p/top.sv#L12)) |") != std::string::npos ? "yes" : md, "yes");
    check("the modules the most first", md.substr(md.find("|---:|---|\n") + 11, 34), "| 81.3% | C++ |\n| 16.8% | Vtop com");
    check("no profile", simprof_markdown({}, {}, "/p", "fast").substr(26), "The run left no profile (did it end, and was it built by Verilator?).\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("simprof: all passed\n");
    return failed ? 1 : 0;
}
