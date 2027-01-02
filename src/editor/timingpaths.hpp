#pragma once
// An FPGA design's worst timing paths (native-fpga.md 6.3), read from what
// the tools write: Vivado's report_timing (and report_timing_summary's
// Timing Details: each "Slack (MET) :" block, its Source, Destination,
// Path Group, Path Type, Requirement, Data Path Delay's logic and route,
// Logic Levels, and its data path's table, a hop a line), and nextpnr's
// --report JSON ("critical_paths": each clock pair's path, its segments
// with their type, cells, ports, nets and delays) or its log's "Critical
// path report": the slack it gives, else, for a path between two same edges
// of one clock, that clock's period less the delay (between opposite edges,
// from one clock to another, or at no clock, it is not known), and OpenSTA's report_checks (PrimeTime's layout,
// "Startpoint:", "Endpoint:", a line a pin with its delay and time, "slack
// (MET)"), whatever columns it was asked for. Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TimingHop {
    std::string type;  // "FDRE (Prop_fdre_C_Q)", "net (fo=2, routed)"; nextpnr's "clk-to-q", "routing", "logic", "setup"
    std::string name;  // a cell's pin ("n_reg[1]/Q") or a net's name
    bool net = false;
    std::string source;  // where the tool says it is from (nextpnr's routing segments: yosys's src, "blink.v:7.5-7.20")
    std::string signal;  // the sources' own signal it drives, where its name is only a number (_1310_): "u_acc.sum[3]"
    double incr = 0, at = 0;  // its delay, and the path's time after it (ns; at 0 where not said)
};

struct TimingPath {
    bool setup = true;  // else hold
    bool timed = true;  // (false: no constraint covers it, Vivado's "Slack: inf": it has a delay, and none to keep to)
    bool has_slack = false;
    double slack = 0;  // ns (of no meaning without has_slack)
    std::string from, to;  // the start's and the end's pins ("n_reg[1]/C"), or cells
    std::string from_signal, to_signal;  // (as a hop's)
    std::string group;     // the clock (pair) it is in
    double requirement = 0;  // the time it may take, ns (of no meaning without has_requirement: hold's is often 0)
    bool has_requirement = false;
    double delay = 0, logic = 0, route = 0;
    u32 levels = 0;
    std::vector<TimingHop> hops;  // the data path's
};

// The order they are shown in: setup's before hold's, those no constraint
// covers last; the worst first, one whose slack is not known after those
// whose slack is.
inline bool timing_before(const TimingPath& a, const TimingPath& b) {
    if (a.timed != b.timed) return a.timed;
    if (a.setup != b.setup) return a.setup;
    if (!a.timed) return a.delay > b.delay;
    return a.has_slack && (!b.has_slack || a.slack < b.slack);
}

// Every path the text has (Vivado's report, nextpnr's JSON or log, or OpenSTA's report), worst slack first within setup, then hold; then those no constraint times, the longest first.
std::vector<TimingPath> timing_paths(std::string_view text);

// The worst of setup's paths (else hold's) that a constraint times, of `clock`
// ("": of the design; a path between a clock's two edges is its own, one
// between two clocks neither's), in paths as timing_paths gives them; -1: none.
int timing_worst_of(const std::vector<TimingPath>& paths, bool setup, std::string_view clock = {});

// The cell a pin is of ("u_cnt/q_reg[3]/C" is u_cnt/q_reg[3]): the name less its last part when that is a pin's (short, after a /).
std::string timing_cell(std::string_view pin);

}  // namespace blit
