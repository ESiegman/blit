#pragma once
// Where a Verilator simulation's time goes: a run built with --prof-cfuncs
// (gprof's samples, which verilator_profcfunc puts to the design's modules
// and to the Verilog blocks, MODULE:LINE, they came from) and --prof-exec
// (verilator_gantt's report: how well the threads were used, and the time
// in each section of the evaluation loop). Their text read, and a page.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SimProfRow {
    double percent = 0;
    std::string what;     // a module ("top", "Vtop common code", "C++"), a section ("loop nba"), a function
    std::string type;     // a code row's: VBlock, VCommon, VLib, C++
    std::string module;   // a VBlock's module, and its line
    u32 line = 0;
    u64 calls = 0;
    int depth = 0;        // a section's nesting
};
struct SimProf {
    std::vector<SimProfRow> by_module;  // verilator_profcfunc's "Overall summary by module"
    std::vector<SimProfRow> code;       // its "Verilog code profile" rows, the most first
    std::vector<std::string> summary;   // verilator_gantt's measured lines ("Thread utilization = ...")
    std::vector<SimProfRow> sections;   // its section profile (thread 0's), total time
};
void simprof_cfuncs(std::string_view text, SimProf* p);
void simprof_gantt(std::string_view text, SimProf* p);
// A page. `files`: each module's file (from the sources), so that a
// block's line is a link; `root` cut from their paths.
std::string simprof_markdown(const SimProf& p, const std::map<std::string, std::string>& files, const std::string& root, const std::string& name);
// The modules the sources declare, each with its file (module NAME, in
// SystemVerilog and Verilog; the first file that declares it).
void simprof_modules(std::string_view text, const std::string& path, std::map<std::string, std::string>* files);

}  // namespace blit
