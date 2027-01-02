#pragma once
// What an FPGA build came to (native-fpga.md 6.2): its timing (the design's
// worst slacks and each clock's, or each clock's fastest against the
// frequency asked for) and the resources it used, read from what the tools
// wrote, and in words for the task's row and as a Results tab, each set
// against the run before it. Knows no window: the text it is given is all
// it reads. What it reads:
//   - Vivado's report_utilization (its "Site Type | Used | Available |
//     Util%" tables' top rows: Slice or CLB LUTs and Registers, Block RAM
//     Tile, URAM, DSPs, Bonded IOB, BUFGCTRL) and report_timing_summary
//     (the Design Timing Summary's WNS, TNS, WHS and THS, the Intra Clock
//     Table's per clock, the Clock Summary's frequencies), as report files
//     or as they come in a run's output; of several runs' reports (synth,
//     placed, routed), the latest stage's by its Design State;
//   - nextpnr's --report JSON ("utilization": used and available by bel
//     type, "fmax": achieved and constraint by clock), and its log as it
//     prints them ("Device utilisation:", "Max frequency for clock");
//   - yosys's stat, text or -json: the cells by type, counted (no device:
//     nothing available to set them against);
//   - Vivado's report_power (its summary: on-chip power, dynamic and
//     static, junction temperature, confidence, the activity it was given;
//     its power by component and by instance), report_cdc (each rule's
//     severity and count: "Critical  CDC-1  4  1-bit unknown CDC
//     circuitry"), and report_methodology and report_drc (the rules broken,
//     their severity and how many times, from the summary's table);
//   - OpenSTA's report_power (each group's power, the instances with the
//     most) and report_activity_annotation;
//   - Lattice's map report (.mrp, Radiant's and Diamond's): "Number of
//     LUT4s: 41 out of 32256 (0%)" and the like; and Diamond's timing report
//     (.twr): each FREQUENCY preference's maximum, its errors and score.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "report.hpp"

namespace blit {

struct FeedMetric;

struct FpgaClock {
    std::string name;
    bool slack = false;  // wns..ths are given (Vivado's)
    double wns = 0, tns = 0, whs = 0, ths = 0;  // (NaN: not known)
    double mhz = 0, wanted = 0;  // its fastest (nextpnr's, Lattice's), and the frequency asked for; 0: not said
    bool opposite = false;  // (its fastest is that of a path between opposite edges, which has some part of the period)
};

// A clock's slack (ns) by its fastest and the frequency asked for; none where that does not say it.
std::optional<double> fpga_clock_slack(const FpgaClock& c);

struct FpgaUse {
    std::string name;  // as the tool writes it ("Slice LUTs", "ICESTORM_LC", "Number of LUT4s")
    std::string kind;  // "LUT", "FF", "BRAM", "URAM", "DSP", "IO", "Clock"; "" none of those
    double used = 0, available = 0;  // (available 0: not said, yosys's)
};

// A rule a check found broken: report_methodology's, report_drc's ("TIMING-18",
// "Warning", "Missing input or output delay", 1), report_cdc's ("CDC-1",
// "Critical", "1-bit unknown CDC circuitry", 4).
struct FpgaCheck {
    std::string id, severity, what;
    u32 count = 0;
};

// A part of the design's power: a kind of component, or an instance.
struct FpgaPower {
    std::string name;
    double watts = 0;
    bool less = false;  // (the tool says no more than that it is under it: "<0.001")
};

struct FpgaResults {
    std::string tool;    // "Vivado", "nextpnr", "yosys", "Lattice", "OpenSTA"
    std::string device;  // as the report names it
    std::string state;   // Vivado's Design State: "Synthesized", "Placed", "Routed"
    bool timing = false;  // the design's own slacks are given (Vivado's)
    double wns = 0, tns = 0, whs = 0, ths = 0;  // (NaN: not known, as hold's of a design with no hold path)
    u32 failing = 0;  // endpoints that fail setup (TNS Failing Endpoints), or Lattice's timing errors
    std::vector<FpgaClock> clocks;
    std::vector<FpgaUse> use;
    u32 errors = 0, warnings = 0;  // the run's problems (critical warnings among the warnings)
    // report_power's: the total, dynamic and static (W), the junction (C, 0: not said), its confidence ("Low": Vivado's);
    // the simulation's activity it was worked out with ("tb/dut in tb.vcd", "": none), and how much of the design had one ("96% (337/351) of the nets").
    bool power = false;
    double watts = 0, dynamic = 0, device_static = 0, junction = 0;
    std::string confidence, activity, annotated;
    std::vector<FpgaPower> power_kinds, power_instances;
    // The checks' rules broken (report_methodology's, report_drc's,
    // report_cdc's), each read when its report was (the flag: read, even
    // with none broken).
    std::vector<FpgaCheck> methodology, drc, cdc;
    bool has_methodology = false, has_drc = false, has_cdc = false;
    std::vector<std::string> from;  // the files read, as given
    i64 when = 0;  // when the run ended (seconds since 1970)
    // (how late a stage the timing and the use were read from, so that a
    // routed report is not replaced by a synthesised one: 0 none)
    u8 timing_rank = 0, use_rank = 0;
    bool empty() const { return !timing && clocks.empty() && use.empty() && !power && !has_methodology && !has_drc && !has_cdc; }
};

// One file's text (or a run's output, `name` empty) read into `r`, over
// what is there from an earlier stage's; whether anything was taken.
bool fpga_results_take(std::string_view name, std::string_view text, FpgaResults* r);

// What a resource or a cell is, by its name as a tool writes it (FpgaUse's
// `kind`: "SB_LUT4" and "Slice LUTs" are "LUT", "FDRE" is "FF").
std::string fpga_use_kind(std::string_view name);

// Whether a file a run wrote may be one of those (by its name: .rpt, .twr,
// .mrp, .json, .txt, .summary, .log, .stat, .floorplan).
bool fpga_results_file(std::string_view name);

// The FPGA tool a command line runs, or "" for none: "Vivado" (vivado),
// "yosys", "nextpnr" (nextpnr-ice40, -ecp5, -nexus, -himbaechel, ...),
// "Radiant" (radiantc), "Diamond" (diamondc, pnmainc), "OpenSTA" (sta).
std::string_view fpga_tool(std::string_view cmd);

// In a few words, for the task's row: timing, then the main resources'
// use, each with its change since `before` (null: none):
// "WNS +7.416 ns (+0.512), TNS 0.000 ns, WHS +0.280 ns · LUT 0.03% (+2), FF 0.07%".
std::string fpga_results_words(const FpgaResults& now, const FpgaResults* before);

// The Results tab, as Markdown: timing per clock, the resources used, the
// run's problems, each set against the run before; and the files read.
// `tables`: the rows of each table in it, in its order, each named by its
// heading, for the table tab: figures without their marks (a share's "%", a
// power's unit, which its column has).
// `opens`: whether there is something to open for an entry of it (none
// given: for none): "setup" and "hold" (the design's worst path; with
// ":CLOCK", that clock's), "use:LUT" (each module's use of a kind),
// "module:u_top/u_mul" (an instance), "rule:CDC-1" (its first message),
// "errors", "warnings" (the run's). One that has is a link to
// kFpgaEntry + that, percent-encoded, a clock or an instance by its row in
// its table (from 1): fpga_entry_named() has its name again.
inline constexpr std::string_view kFpgaEntry = "fpga:";
using FpgaOpens = std::function<bool(std::string_view what)>;
std::string fpga_results_markdown(const FpgaResults& now, const FpgaResults* before, std::string_view title, std::vector<ReportTable>* tables = nullptr, const FpgaOpens& opens = {});
std::string fpga_entry_named(std::string_view link, const std::vector<ReportTable>& tables);

// Where the file `name` says each thing `r` took from it (its text given to
// fpga_results_take just before): by the first cell of its row on the page
// ("Slice LUTs", a clock's name, a rule's ID; "Design": its slacks), and
// "rule:ID" the first message of a rule, past the summary that counts them.
struct FpgaPlace {
    std::string file;
    u32 line = 0;  // (from 1)
};
void fpga_results_places(std::string_view name, std::string_view text, const FpgaResults& r, std::map<std::string, FpgaPlace>* places);

// Its numbers as the Recent Runs feed keeps them at the commit (runfeed.hpp),
// each named after the task: "synth: Slice LUTs" (used), "synth: WNS" (ns),
// "synth: Fmax clk" (MHz), "synth: power" (W).
std::vector<FeedMetric> fpga_results_metrics(const FpgaResults& r, std::string_view task);

// Kept between sessions as JSON (what the next run is set against).
std::string fpga_results_json(const FpgaResults& r);
bool fpga_results_parse(std::string_view json, FpgaResults* r);

}  // namespace blit
