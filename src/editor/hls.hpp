#pragma once
// Vitis HLS (C/C++ to RTL): a project found (the unified flow's
// hls_config.cfg, or the classic flow's hls.app and its solution), the
// command for each step (C simulation, synthesis, C/RTL co-simulation),
// and what synthesis and co-simulation reported: each module's and loop's
// latency, interval (II), trip count, pipelining and resources from
// csynth.rpt, and the RTL's latency from the co-simulation report.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "report.hpp"

namespace blit {

// The shell that writes a .clangd for an HLS project (in its folder): C++14
// (Vitis's), src/, and Vitis's include folder (ap_int.h) where AMD installs it.
std::string hls_clangd();

struct HlsRow {
    int depth = 0;      // (0: the top; a module's loops one in)
    bool loop = false;  // ('o' in the report; '+' a module)
    // (why: what kept the interval from being met, "Resource Limitation")
    std::string name, issue, why, slack, latency, latency_ns, iteration, interval, trip, pipelined, bram, dsp, ff, lut, uram;
};

struct HlsCosim {
    std::string rtl, status, latency_min, latency_avg, latency_max, interval_min, interval_avg, interval_max, total;
};

struct HlsReport {
    std::string top, version, device, solution;
    std::string clock_target, clock_estimated;  // (ns, where the report says them)
    std::vector<HlsRow> rows;
    std::vector<HlsCosim> cosim;
};

// csynth.rpt (the synthesis summary): false, and why, if it is not one.
bool hls_read_csynth(std::string_view text, HlsReport* out, std::string* why);
// TOP_cosim.rpt: its rows added to the report.
bool hls_read_cosim(std::string_view text, HlsReport* out);
// The report as Markdown: its modules and loops, what needs looking at,
// and the co-simulation.
std::string hls_markdown(const HlsReport& r);
// The rows of its tables, in the page's order, for the table tab: r.rows and
// then r.cosim, each in its order, a count alone where the page has a share too.
std::vector<ReportTable> hls_tables(const HlsReport& r);

enum class HlsStep : u8 { kCsim, kSynth, kCosim };

struct HlsProject {
    bool unified = false;    // (hls_config.cfg: v++ and vitis-run; else hls.app: vitis_hls -f)
    std::string dir;         // where the step runs: the config's folder, or the project's parent
    std::string config;      // the unified flow's config (its name in dir)
    std::string project;     // the classic flow's project folder (in dir) and solution
    std::string solution;
    std::string tool = "vitis_hls";  // (vivado_hls for a vivado_hls.app)
    std::string script = ".blit-hls.tcl";  // (the classic flow's: where a step's script is written, in dir)
};

// The project's HLS project: the shallowest hls_config.cfg (or a .cfg
// with a [hls] section), else hls.app or vivado_hls.app; false if none.
// `files` are the project's files (relative paths), `read` reads one.
bool hls_find(const std::vector<std::string>& files, const std::function<std::string(const std::string&)>& read, HlsProject* out);
// The folder a step runs in, the project having been found in `root`. Where
// `root` is itself the classic flow's project (its hls.app right in it), that is
// the folder it is in: `project` is then given its name.
std::string hls_place(const std::string& root, HlsProject* p);
// The shell command for a step, run in the project's dir.
std::string hls_command(const HlsProject& p, HlsStep step);
// What goes before it: the tool's folder put on the PATH where AMD installs
// it, the newest there, when the PATH has not got it (vitis-run, v++ and
// vitis_hls: a shell over ssh has no settings64.sh sourced).
std::string hls_path(const HlsProject& p);
// Where the step's reports are written (relative to the project's dir).
std::string hls_report_dir(const HlsProject& p);

}  // namespace blit
