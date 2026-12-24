#pragma once
// A chip's flow, from its sources to its layout, as the program that ran it
// left it on disk: its stages, how each went (its time, and what it
// measured), the files a stage left to look at (its layout, its timing
// reports), and where a failed one's cause is: a line of the sources or of
// the flow's settings, the paths that fail timing, the tiles with no room
// for their wires, or the line of the report that says it. Knows no window
// and runs nothing: files only, here or on another machine (fsio.hpp).
//
// Which program: one row of asic_flows() for each, in a file of its own
// (asiclibrelane.cpp: LibreLane and OpenLane 2; asicorfs.cpp:
// OpenROAD-flow-scripts; asicsiliconcompiler.cpp: SiliconCompiler, whose
// flows may be an FPGA's too). What asks knows only the FlowRun.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "simrun.hpp"

namespace blit {

struct BuildTask;
struct Floorplan;
struct FloorplanBeside;
struct FpgaResults;
struct FsEntry;
struct TimingPath;

// ---------------------------------------------------------------- what a run came to

enum class FlowState : u8 {
    kDone,
    kFailed,
    kOpen,    // begun and not over: it is running, or was stopped
    kNotRun,  // the flow did not come to it
};

// Where a cause is to be seen.
enum class FlowShow : u8 {
    kNothing,
    kFile,        // `file` at `line`: a source, a setting, a log, a report
    kSetup,       // the paths that fail setup, in the Timing tab
    kHold,        // hold
    kCongestion,  // the stage's layout, by how full its tiles are
};

struct FlowCause {
    FlowShow show = FlowShow::kNothing;
    std::string text;  // what the tool said
    std::string file;  // whole path
    u32 line = 0, col = 0;  // from 1; 0: not said
    int stage = -1;         // the one it came from, which may be before the one that failed
};

// A timing report, and the corner it is of ("max_ss_100C_1v60"; "": one corner only).
struct FlowTiming {
    std::string file, corner;
    bool setup = true;
};

using FlowMetrics = std::map<std::string, double, std::less<>>;

struct FlowStage {
    std::string number;  // "13", "2_1"
    std::string name;    // "Floorplan"
    std::string tool;    // "OpenROAD"
    FlowState state = FlowState::kDone;
    double seconds = -1;  // (-1: not said)
    std::string said;     // what it said of itself, for one that measures nothing ("skipped")
    FlowMetrics metrics;  // what it measured (METRICS2.1's names, the stage's prefix off), where it differs from the stage before
    // Its files, whole paths ("": none).
    std::string log, design, guides, congestion;
    std::vector<FlowTiming> timing;
    std::vector<std::string> reports;
};

struct FlowRun {
    std::string flow;     // "LibreLane"
    std::string design;   // "mac"
    std::string process;  // "sky130A"; an FPGA's part ("ice40up5k-sg48")
    bool fpga = false;    // (its tools' own reports say how full it is, and how fast)
    std::string id;       // which of its runs ("try", "nangate45/mac/base")
    std::string dir;      // the run's folder
    std::string config;   // the flow's settings file, whole path ("": not known)
    std::string root;     // the project's folder
    i64 when = 0;         // its newest file's time
    bool over = false;    // it came to its end, or failed
    bool failed = false;
    std::vector<FlowStage> stages;
    FlowCause cause;
    FlowMetrics metrics;     // all that was measured, the last of each
    double to_ns = 1;        // its reports' unit of time, in ns
    std::vector<std::string> sources, lefs;  // as the flow names them (on the machine, or in the container, it ran in)
    bool empty() const { return stages.empty(); }
    int failed_stage() const;  // (-1: none)
};

// ---------------------------------------------------------------- the programs

// A run's place: its folder, and which of the runs in it.
struct FlowPlace {
    int flow = -1;  // (of asic_flows())
    std::string dir, id;
    i64 when = 0;
    bool operator==(const FlowPlace& o) const { return flow == o.flow && dir == o.dir && id == o.id; }
};

// The files under a run's folder: listed once, some of them read with the
// list (one question, where the folder is on another machine), others as
// they are asked for.
class FlowFiles {
public:
    FlowFiles(std::string dir, bool (*first)(std::string_view path));
    const std::string& dir() const { return dir_; }
    const std::vector<SimDump>& files() const { return files_; }  // by path
    std::string whole(std::string_view path) const { return dir_ + "/" + std::string(path); }
    bool has(std::string_view path) const { return when(path) >= 0; }
    i64 when(std::string_view path) const;  // (-1: not there)
    std::string text(std::string_view path) const;  // ("": not there)

private:
    std::string dir_;
    std::vector<SimDump> files_;
    std::map<std::string, std::string, std::less<>> read_;
};

struct AsicFlow {
    std::string_view name;
    std::vector<std::string_view> marks;  // the files a run always has, as find's -name patterns
    // The run a file is of, by its path alone. False: none of this program's.
    bool (*run_of)(std::string_view path, std::string* dir, std::string* id);
    std::string_view proof;  // what every run's folder has in it ("flow.log")
    bool (*first)(std::string_view path);  // the files its reader reads of every stage
    void (*read)(const FlowFiles& files, FlowRun* out);  // (out: flow, id and dir are given)
    bool (*runs)(const std::vector<std::string>& words);  // whether a command's words run it
    // The files its settings may be in (a name, or "*.py"), and whether one is a design's by its text.
    std::vector<std::string_view> config;
    bool (*settings)(std::string_view text);
    // A design's tasks, from the settings in its folder (a worker's call: the
    // program is looked for on the folder's machine).
    void (*tasks)(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* out);
    // A place a stage's tool names, in a file the flow made of the sources,
    // as the source's own (null: its tools read the sources themselves).
    // False: it is of no such file.
    bool (*place)(const FlowRun& run, const FlowStage& stage, std::string* file, u32* line) = nullptr;
};
const std::vector<AsicFlow>& asic_flows();
std::string asic_flow_names();  // "LibreLane, OpenROAD-flow-scripts or SiliconCompiler"
// Whether a file, by its name, is one that program's settings may be in.
bool asic_config_name(const AsicFlow& f, std::string_view name);

// One of a folder's tasks (find_asic of build.hpp), for the readers: a long run, its results read as it ends.
BuildTask& flow_task(std::string_view system, std::string name, std::string cmd, const std::string& missing, std::vector<BuildTask>* out);

// The program a command line runs (its name; "": none).
std::string_view asic_flow_tool(std::string_view cmd);

// The runs under a folder, the newest first.
std::vector<FlowPlace> asic_runs(const std::string& root);
// Those of the files a listing of the folder found.
std::vector<FlowPlace> asic_runs_in(const std::string& root, const std::vector<SimDump>& found);
// The run a file is of (its flow -1: of none).
FlowPlace asic_run_of(const std::string& file);
// One, read. `root`: the project's folder, where the names a flow gives its
// sources are looked for when it ran elsewhere (in a container: "/work/src/mac.v").
FlowRun asic_run_read(const FlowPlace& place, const std::string& root);

// ---------------------------------------------------------------- asked of one

std::string flow_stage_words(const FlowStage& s, double to_ns);  // "688 cells · 45% used · setup -0.915 ns"
bool flow_stage_bad(const FlowStage& s);                          // (it is done, and something it measured is wrong)
std::string flow_seconds(double s);                               // "4.6 s", "2 min 58 s"
std::string flow_run_words(const FlowRun& r);                     // "failed at 24 GlobalPlacementSkipIO: ..."

// The run's last layout ("": none; `stage`: the last by that one, else the
// run's, for its paths to be drawn on), and its worst paths: setup's and hold's
// from the last stage that has a timing report, in ns; `stage`: that one's only.
std::string flow_design(const FlowRun& r, int stage = -1);
std::vector<TimingPath> flow_paths(const FlowRun& r, int stage = -1);
// Names a tool numbered (_1310_/D) given the signal of the sources they are
// of (TimingPath::from_signal and the like): what a register's own name says
// ("u_acc.sum[3]$_SDFFE_PP0P_"), else what the layout has it drive.
void flow_signals(const Floorplan* plan, std::vector<TimingPath>* paths);
// Its numbers, as any other build's are kept, compared and shown.
void flow_results(const FlowRun& r, FpgaResults* out);

// What a layout of a run needs that it does not say itself: the process, the
// cells' sizes, the router's plan (floorplan.hpp).
void flow_beside(const std::string& design, FloorplanBeside* out);
// A place in a run's own copy of the sources, which a cell of its layout
// names, as that in the source it was made from. False: it is not one.
bool flow_source(const std::string& design, std::string* file, u32* line);

// The command that has OpenROAD write its database as DEF, which it prints.
// (It says "openroad: not found" and exits 127 where there is none.)
std::string odb_to_def_command(std::string_view odb);

// ---------------------------------------------------------------- for the readers

// The first line of a log that says what went wrong, with the place it
// names, as Verilator, yosys, OpenROAD, OpenSTA, KLayout, Magic, Tcl and
// Python write them. False: none. (file: as the tool gives it, "" where it
// names none; log_line: the line of the log itself.)
struct FlowError {
    std::string text, code, file;  // (code: "GPL-0301")
    u32 line = 0, col = 0, log_line = 0;
};
bool flow_log_error(std::string_view log, FlowError* out);

// A stage's failure as a cause: what its log says, in the source or the
// setting it is about, else the log's own line.
FlowCause flow_cause(const FlowRun& r, int stage, std::string_view log);

// A file as the flow names it, found: at that path, under the project's
// folder or the settings' by as much of its end as is there, or in a process
// kit of this machine ($PDK_ROOT, $FLOW_HOME). "": nowhere.
std::string flow_file(const FlowRun& r, std::string_view named);

// What a JSON object of numbers holds, put into `out`; `stage`: the first
// part of the names is the stage's ("finish__timing__setup__ws") and goes.
void flow_metrics(std::string_view json, bool stage, FlowMetrics* out);
// Python's json has Infinity and NaN, which JSON has not: null put for them.
std::string flow_json(std::string text);

const AsicFlow& librelane_flow();  // asiclibrelane.cpp
const AsicFlow& orfs_flow();       // asicorfs.cpp
const AsicFlow& siliconcompiler_flow();  // asicsiliconcompiler.cpp

}  // namespace blit
