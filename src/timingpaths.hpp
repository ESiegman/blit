#pragma once
// An FPGA design's worst timing paths (native-fpga.md 6.3), read from what
// the tools write: Vivado's report_timing (and report_timing_summary's
// Timing Details: each "Slack (MET) :" block, its Source, Destination,
// Path Group, Path Type, Requirement, Data Path Delay's logic and route,
// Logic Levels, and its data path's table, a hop a line), and nextpnr's
// --report JSON ("critical_paths": each clock pair's path, its segments
// with their type, cells, ports, nets and delays; the slack from the clock's
// constraint in "fmax"). Knows no window.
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
    double incr = 0, at = 0;  // its delay, and the path's time after it (ns; at 0 where not said)
};

struct TimingPath {
    bool setup = true;  // else hold
    bool has_slack = false;
    double slack = 0;  // ns
    std::string from, to;  // the start's and the end's pins ("n_reg[1]/C"), or cells
    std::string group;     // the clock (pair) it is in
    double requirement = 0, delay = 0, logic = 0, route = 0;
    u32 levels = 0;
    std::vector<TimingHop> hops;  // the data path's
};

// Every path the text has (Vivado's report, or nextpnr's JSON), worst slack first within setup, then hold.
std::vector<TimingPath> timing_paths(std::string_view text);

// The cell a pin is of ("u_cnt/q_reg[3]/C" is u_cnt/q_reg[3]): the name less its last part when that is a pin's (short, after a /).
std::string timing_cell(std::string_view pin);

}  // namespace blit
