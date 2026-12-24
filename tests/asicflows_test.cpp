// Chip flows' runs read (asicflow.hpp), of two programs: LibreLane and
// OpenROAD-flow-scripts. Each of tests/asicflow/*.txt is a real run of a
// small multiply-accumulate (sky130A with LibreLane 3.1, nangate45 with
// OpenROAD-flow-scripts), cut down, its files one after another, each after
// a line "==> path". From a run: its stages, what each measured, the cause
// of a failed one, its timing paths by the sources' signals, and its layout.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "asicflow.hpp"
#include "build.hpp"
#include "floorplan.hpp"
#include "fpgaresults.hpp"
#include "fsio.hpp"
#include "simrun.hpp"
#include "timingpaths.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static void put(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
static void unpack(const std::string& text, const std::string& dir) {
    for (size_t at = text.starts_with("==> ") ? 0 : std::string::npos; at != std::string::npos;) {
        const size_t nl = text.find('\n', at), next = text.find("\n==> ", nl);
        put(dir + "/" + text.substr(at + 4, nl - at - 4), text.substr(nl + 1, next == std::string::npos ? next : next - nl));
        at = next == std::string::npos ? next : next + 1;
    }
}

static const FlowStage* stage(const FlowRun& r, const std::string& number, const std::string& name = {}) {
    for (const FlowStage& s : r.stages)
        if (s.number == number && (name.empty() || s.name == name)) return &s;
    return nullptr;
}
// "OpenROAD Floorplan, done in 1.0 s: 688 cells"
static std::string line(const FlowRun& r, const std::string& number, const std::string& name = {}) {
    const FlowStage* s = stage(r, number, name);
    if (!s) return "no such stage";
    static constexpr const char* kStates[] = {"done", "failed", "not over", "not reached"};
    return s->tool + " " + s->name + ", " + kStates[static_cast<size_t>(s->state)] + " in " + flow_seconds(s->seconds) + ": " + flow_stage_words(*s, r.to_ns) + (flow_stage_bad(*s) ? " (wrong)" : "");
}
static std::string cause(const FlowRun& r) {
    static constexpr const char* kShows[] = {"nothing", "file", "setup", "hold", "congestion"};
    const FlowCause& c = r.cause;
    std::string file = c.file.starts_with(r.root + "/") ? c.file.substr(r.root.size() + 1) : c.file;
    return std::string(kShows[static_cast<size_t>(c.show)]) + " " + file + ":" + std::to_string(c.line) + ":" + std::to_string(c.col) + " from " +
           (c.stage < 0 ? "-" : r.stages[static_cast<size_t>(c.stage)].number) + ": " + c.text;
}
static FlowRun newest(const std::string& root, const std::string& id) {
    for (const FlowPlace& p : asic_runs(root))
        if (p.id == id) return asic_run_read(p, root);
    return {};
}

static void errors() {
    const auto said = [](std::string_view log) {
        FlowError e;
        if (!flow_log_error(log, &e)) return std::string("none");
        return e.code + "|" + e.file + "|" + std::to_string(e.line) + ":" + std::to_string(e.col) + "|" + std::to_string(e.log_line) + "|" + e.text;
    };
    check("Verilator's", said("%Warning-DECLFILENAME: a.v:1:2: x\n%Error: a/mac.v:3:36: Can't find definition of variable: 'bb'\n%Error: Exiting due to 1 error(s)\n"), "|a/mac.v|3:36|2|Can't find definition of variable: 'bb'");
    check("Verilator's, with a name", said("%Error-PINNOTFOUND: mac.v:9:4: Pin not found: 'q'"), "PINNOTFOUND|mac.v|9:4|1|Pin not found: 'q'");
    check("yosys's, at a place", said("1. Executing Verilog-2005 frontend: mac.v\n/w/mac.v:3: ERROR: syntax error, unexpected ';'\n"), "|/w/mac.v|3:0|2|syntax error, unexpected ';'");
    check("yosys's, at none", said("ERROR: Module `\\mult9' referenced in module `\\mac' in cell `\\u_mult' is not part of the design.\n"), "||0:0|1|Module `\\mult9' referenced in module `\\mac' in cell `\\u_mult' is not part of the design.");
    check("slang's", said("rtl/mac.v:12:7: error: expected ';'\n"), "|rtl/mac.v|12:7|1|expected ';'");
    check("OpenROAD's", said("[INFO GPL-0001] x\r\n[ERROR GPL-0301] Utilization 118.182 % exceeds 100%.\r\nError: gpl.tcl, 12 GPL-0301\r\n"), "GPL-0301||0:0|2|Utilization 118.182 % exceeds 100%.");
    check("OpenSTA's, of a constraint", said("[ERROR STA-0562] constraint.sdc line 4, get_ports is not a known port.\n"), "STA-0562|constraint.sdc|4:0|1|get_ports is not a known port.");
    check("Tcl's", said("Error: invalid command name \"foo\"\n"), "||0:0|1|invalid command name \"foo\"");
    check("Python's, where it was raised", said("Traceback (most recent call last):\n  File \"/s/a.py\", line 3, in <module>\n    f()\n  File \"/s/b.py\", line 7, in f\n    raise ValueError(1)\nValueError: 1\n"), "|/s/b.py|7:0|6|ValueError: 1");
    check("a log that only counts them", said("[INFO] 0 errors\nChecking for ERROR: none\nTotal DRC error: 0\n"), "none");
    check("Infinity in JSON", flow_json("{\"a\": Infinity, \"b\": -Infinity, \"NaNb\": NaN}"), "{\"a\": null, \"b\": null, \"NaNb\": null}");
}

static void librelane(const std::string& samples, const std::string& root) {
    put(root + "/src/mac.v", "module mult8;\nendmodule\n// 3\n");
    put(root + "/config.yaml", "DESIGN_NAME: mac\nVERILOG_FILES: dir::src/*.v\nCLOCK_PERIOD: 8\n# FP_CORE_UTIL: 40\nFP_CORE_UTIL: 98\n");
    for (const char* run : {"timing", "dense", "lint"}) unpack(slurp(samples + "/librelane-" + run + ".txt"), root + "/runs/" + run);
    // (The logs name the run as it was made: runs/try.)
    for (const char* run : {"timing", "dense", "lint"}) {
        std::string log = slurp(root + "/runs/" + run + "/flow.log");
        for (size_t at = 0; (at = log.find("runs/try/", at)) != std::string::npos;) log.replace(at, 9, "runs/" + std::string(run) + "/");
        put(root + "/runs/" + run + "/flow.log", log);
    }
    check("three runs", std::to_string(asic_runs(root).size()), "3");

    const FlowRun r = newest(root, "timing");
    check("what it is", r.flow + " " + r.design + " " + r.process + " " + r.config.substr(root.size()), "LibreLane mac sky130A /config.yaml");
    check("a step that measured", line(r, "13"), "OpenROAD Floorplan, done in 1.0 s: 45% used");
    check("one that took minutes", line(r, "44"), "OpenROAD DetailedRouting, done in 2 min 11 s: 15.0 mm of wire \xC2\xB7 no routing errors");
    check("a step within a step", line(r, "42.1"), "OpenROAD DiodeInsertion, done in 1.5 s: ");
    check("a check that was clear", line(r, "30"), "Checker PowerGridViolations, done in 0.0 s: clear");
    check("timing of the worst corners, Infinity among them", line(r, "55"), "OpenROAD STAPostPNR, done in 13 s: setup -0.915 ns \xC2\xB7 hold +0.117 ns \xC2\xB7 1.96 mW \xC2\xB7 48 slew violations (wrong)");
    check("the check that failed", line(r, "72"), "Checker SetupViolations, failed in : ");
    check("those after it", line(r, "73"), "Checker HoldViolations, done in 0.0 s: No hold violations found");
    check("in words", flow_run_words(r), "failed at 72 SetupViolations: 28 setup violations, the worst -0.915 ns");
    check("its cause", cause(r), "setup :0:0 from 55: 28 setup violations, the worst -0.915 ns");
    check("its last layout", flow_design(r).substr(root.size()), "/runs/timing/44-openroad-detailedrouting/mac.def");

    check("the layout by a stage", flow_design(r, static_cast<int>(stage(r, "42") - r.stages.data())).substr(root.size()), "/runs/timing/39-openroad-globalrouting/mac.def");
    check("with none by then, the run's", flow_design(r, 0), flow_design(r));

    const std::vector<TimingPath> paths = flow_paths(r, r.cause.stage);
    check("the worst corners' paths", std::to_string(paths.size()), "3");
    if (paths.size() == 3) {
        const TimingPath &p = paths[0], &h = paths[2];
        char b[200];
        std::snprintf(b, sizeof b, "%.3f %s -> %s = %s, %s, %u levels, %.2f of %.2f in cells", p.slack, p.from.c_str(), p.to.c_str(), p.to_signal.c_str(), p.group.c_str(), p.levels, p.logic, p.delay);
        check("setup's worst", b, "-0.915 b[3] -> _1310_/D = p, clk \xC2\xB7 max_ss_100C_1v60, 15 levels, 7.35 of 7.37 in cells");
        check("hold's", !h.setup && h.group == "clk \xC2\xB7 min_ff_n40C_1v95" && h.slack > 0.11 && h.slack < 0.12);
    }

    FpgaResults n;
    flow_results(r, &n);
    check("as a build's results", fpga_results_words(n, nullptr), "WNS -0.915 ns, TNS -4.540 ns, WHS +0.117 ns \xC2\xB7 1.963 mW \xC2\xB7 DRC clean");

    // Its layout before its wires are drawn has the router's plan, from the file beside it.
    const std::string def = stage(r, "39")->design;
    FloorplanBeside beside;
    flow_beside(def, &beside);
    check("the plan beside a layout", !beside.guides.empty() && beside.process == "sky130A");
    Floorplan plan;
    std::string why;
    check("the layout is read: " + why, floorplan_read(slurp(def), &plan, &why, beside));
    check("planned, not drawn", plan.routed && plan.planned && plan.most_known);
    check("its cells", floorplan_cells(plan) > 40 && plan.w == 17 && plan.h == 18);
    Floorplan drawn;
    check("the routed one", floorplan_read(slurp(flow_design(r)), &drawn, &why, {}) && drawn.routed && !drawn.planned);
    u32 missing = 0;
    check("the path is on it", !paths.empty() && floorplan_path(drawn, paths[0], &missing).size() > 12 && missing <= 1);

    const FlowRun d = newest(root, "dense");
    check("too dense", flow_run_words(d), "failed at 24 GlobalPlacementSkipIO: Utilization 118.182 % exceeds 100%.");
    check("at the setting, not the comment", cause(d), "file config.yaml:5:0 from 24: Utilization 118.182 % exceeds 100%.");
    check("a skipped step", line(d, "20"), "Odb AddPDNObstructions, done in 0.0 s: skipped");
    const FlowRun l = newest(root, "lint");
    check("a source's error, found two steps before", cause(l), "file src/mac.v:3:36 from 01: Can't find definition of variable: 'bb'");

    // A run still going: no error said, the last step not over.
    fs::remove(root + "/runs/dense/error.log");
    const FlowRun going = newest(root, "dense");
    check("still going", std::string(going.over ? "over" : "going") + ", " + flow_run_words(going), "going, at 24 GlobalPlacementSkipIO");
    // A folder with a name like a step's is no run.
    put(root + "/notes/01-first/x.def", "");
    check("no run", asic_run_read(asic_run_of(root + "/notes/01-first/x.def"), root).empty());
}

static void orfs(const std::string& samples, const std::string& root) {
    put(root + "/rtl/mac.v", "module mult8;\nendmodule\n");
    put(root + "/bad/mac.v", "module mult8;\n\n;\n");
    put(root + "/bad/miss.v", "// mult9 is not here\nmodule mac;\n    mult8 u_a ();\n    mult9 #(.N(2))\n        u_mult (.p(p));\nendmodule\n");
    put(root + "/config.mk", "export DESIGN_NAME = mac\nexport PLATFORM = nangate45\n\n\nexport CORE_UTILIZATION = 90\n");
    for (const char* run : {"done", "syntax", "missing", "dense", "power"}) unpack(slurp(samples + "/orfs-" + run + ".txt"), root + "/out");
    check("five runs", std::to_string(asic_runs(root).size()), "5");

    const FlowRun r = newest(root, "nangate45/mac/base");
    check("what it is", r.flow + " " + r.design + " " + r.process + " " + r.config.substr(root.size()), "OpenROAD-flow-scripts mac nangate45 /config.mk");
    check("it went well", flow_run_words(r).starts_with("done in ") && !r.failed && r.over);
    check("the order of the steps", r.stages.front().number + " " + r.stages.back().name, "1_1 Final report");
    check("synthesis", line(r, "1_2"), "yosys Synthesis, done in 0.7 s: ");
    check("the floorplan", line(r, "2_1"), "OpenROAD Floorplan, done in 0.9 s: 500 cells \xC2\xB7 45% used \xC2\xB7 setup -0.082 ns \xC2\xB7 hold +0.111 ns (wrong)");
    check("routing", line(r, "5_2"), "OpenROAD Detailed routing, done in 12 s: 3.8 mm of wire \xC2\xB7 no routing errors");
    check("its layout: DEF before a database", flow_design(r).substr(root.size()), "/out/results/nangate45/mac/base/6_final.def");
    const std::vector<TimingPath> paths = flow_paths(r);
    check("its paths, by their registers' names", paths.empty() ? "none" : paths[0].to + " = " + paths[0].to_signal, "u_mult.p[14]$_DFF_P_/D = u_mult.p[14]");
    FloorplanBeside beside;
    flow_beside(flow_design(r), &beside);
    Floorplan plan;
    std::string why;
    check("the layout is read", floorplan_read(slurp(flow_design(r)), &plan, &why, beside));
    std::string groups;
    for (const FpGroup& g : floorplan_groups(plan, 1)) groups += plan.modules[g.module].path + " ";
    check("its modules, though it was flattened: " + groups, groups.find("u_mult ") != std::string::npos && groups.find("u_acc ") != std::string::npos);

    check("a syntax error", cause(newest(root, "nangate45/mac/syntax")), "file bad/mac.v:3:0 from 1_1: syntax error, unexpected ';'");
    check("a module that is not there, where it is used", cause(newest(root, "nangate45/mac/missing")),
          "file bad/miss.v:4:5 from 1_1: Module `\\mult9' referenced in module `\\mac' in cell `\\u_mult' is not part of the design.");
    const FlowRun d = newest(root, "nangate45/mac/congested");
    check("too dense", cause(d), "file config.mk:5:0 from 3_1: Utilization 107.891 % exceeds 100%.");
    check("what it did not come to", line(d, "4"), " Clock tree, not reached in : ");
    check("no room for the power grid", cause(newest(root, "nangate45/mac/dense")).starts_with("file config.mk:5:0 from 2_4: Insufficient width"));

    // The router had no room: the congestion, on that stage's layout.
    const std::string at = root + "/out/", id = "nangate45/mac/congested/";
    fs::remove(at + "results/" + id + "3_1_place_gp_skip_io-failed.odb");
    put(at + "logs/" + id + "3_1_place_gp_skip_io.log", "Elapsed time: 0:01.00[h:]min:sec.\n");
    put(at + "results/" + id + "3_1_place_gp_skip_io.odb", "x");
    put(at + "logs/" + id + "5_1_grt.log", "[ERROR GRT-0116] Global routing finished with congestion. Check the congestion regions in the DRC Viewer.\nElapsed time: 1:02:03[h:]min:sec.\n");
    put(at + "results/" + id + "5_1_grt-failed.odb", "x");
    put(at + "reports/" + id + "congestion.rpt", "violation type: Horizontal congestion\n");
    const FlowRun c = newest(root, "nangate45/mac/congested");
    check("no room for the wires", cause(c), "congestion :0:0 from 5_1: Global routing finished with congestion. Check the congestion regions in the DRC Viewer.");
    check("an hour", line(c, "5_1"), "OpenROAD Global routing, failed in 1 h 2 min: ");
    // A platform that counts in picoseconds.
    put(at + "logs/" + id + "2_1_floorplan.json", "{\"run__flow__platform__time_units\": \"1ps\", \"floorplan__timing__setup__ws\": -82.5}");
    const FlowRun ps = newest(root, "nangate45/mac/congested");
    check("picoseconds", line(ps, "2_1").ends_with("setup -0.083 ns (wrong)") || line(ps, "2_1").ends_with("setup -0.082 ns (wrong)"));
}

static void commands(const std::string& root) {
    check("LibreLane's", std::string(asic_flow_tool("librelane --to OpenROAD.CTS config.json")), "LibreLane");
    check("OpenLane 2's", std::string(asic_flow_tool("cd x && ~/bin/openlane config.json")), "LibreLane");
    check("ORFS's", std::string(asic_flow_tool("make --file=/o/flow/Makefile DESIGN_CONFIG=./config.mk")), "OpenROAD-flow-scripts");
    check("neither's", std::string(asic_flow_tool("make -j8 all")), "");
    // Each design's tasks; the whole flow is the Run button's.
    for (const auto& [dir, first, last] : {std::tuple{"ll", "ASIC flow", "ASIC flow, to timing after routing"}, {"orfs", "ASIC flow", "Clean"}}) {
        const std::string at = root + "/" + dir;
        std::vector<BuildTask> tasks;
        find_asic(at, fs_list(at), tasks);
        check(std::string(dir) + "'s tasks", tasks.empty() ? "none" : tasks.front().name + (tasks.front().def ? "*" : "") + " .. " + tasks.back().name, std::string(first) + "* .. " + last);
        check(std::string(dir) + "'s is a long run", !tasks.empty() && tasks.front().lasting && tasks.front().kind == "synthesis");
    }
    std::vector<BuildTask> none;
    put(root + "/web/config.json", "{\"port\": 80}");
    find_asic(root + "/web", fs_list(root + "/web"), none);
    check("another program's config.json", none.empty());
}

static void layouts() {
    // A library's cells, a macro turned on its side, and a cell with no place.
    FloorplanBeside b;
    floorplan_lef_read("MACRO INV\n  CLASS CORE ;\n  SIZE 1.4 BY 2.8 ;\n  PIN A\n    DIRECTION INPUT ;\n  END A\n  PIN ZN\n    DIRECTION OUTPUT ;\n  END ZN\nEND INV\n"
                       "MACRO RAM\n  CLASS BLOCK ;\n  SIZE 20 BY 10 ;\nEND RAM\nEND LIBRARY\n", &b);
    check("LEF", b.cells.size() == 2 && b.cells["RAM"].block && b.cells["RAM"].w == 20 && b.cells["INV"].outputs.contains("ZN"));
    Floorplan p;
    std::string why;
    const std::string def = "VERSION 5.8 ;\nDIVIDERCHAR \"/\" ;\nBUSBITCHARS \"[]\" ;\nDESIGN top ;\nUNITS DISTANCE MICRONS 1000 ;\nDIEAREA ( 0 0 ) ( 40000 40000 ) ;\n"
                            "ROW R0 core 0 0 N DO 100 BY 1 STEP 200 0 ;\nROW R1 core 0 2800 FS DO 100 BY 1 STEP 200 0 ;\n"
                            "COMPONENTS 3 ;\n- u_a/g1 INV + PLACED ( 1000 0 ) N ;\n- u_ram RAM + FIXED ( 10000 10000 ) W ;\n- g2 INV ;\nEND COMPONENTS\nEND DESIGN\n";
    check("a layout with a macro", floorplan_read(def, &p, &why, b));
    check("the macro is as wide as it was high", std::to_string(p.unplaced) + " " + std::to_string(static_cast<int>(std::lround(p.cells[p.by_name.at("u_ram")].h / p.cells[p.by_name.at("u_ram")].w * 10))), "1 20");
    check("what is no layout", !floorplan_read("DESIGN x ;\n", &p, &why, {}));
}

// Two runs that end in the same second: the later is still the newer, whatever their names.
static void same_second(const std::string& root) {
    const time_t then = std::time(nullptr) - 9;
    for (const auto& [name, ms] : {std::pair("alpha", 100L), std::pair("beta", 800L)}) {
        put(root + "/" + name, "x");
        const timespec at[2] = {{then, ms * 1'000'000}, {then, ms * 1'000'000}};
        ::utimensat(AT_FDCWD, (root + "/" + name).c_str(), at, 0);
    }
    const std::vector<SimDump> all = files_written_here(root, 0, [](std::string_view) { return true; });
    check("the later of two in one second first", all.size() == 2 ? all[0].path + " " + all[1].path : "not two", "beta alpha");
}

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: asicflows_test SAMPLES\n"), 2;
    std::string dir = (fs::temp_directory_path() / "blit-asicflow-XXXXXX").string();
    if (!::mkdtemp(dir.data())) return 2;
    errors();
    librelane(argv[1], dir + "/ll");
    orfs(argv[1], dir + "/orfs");
    commands(dir);
    same_second(dir + "/second");
    layouts();
    fs::remove_all(dir);
    return failed != 0;
}
