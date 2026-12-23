#pragma once
// A stretch of a waveform as a testbench (tbreplay.cpp): one module's
// inputs given again as a dump has them, at the same times, and its outputs
// compared with the dump's over the stretch. The design is started as the
// simulation the dump came from started it, so the inputs are replayed from
// the dump's start, and only the stretch is checked; where that is too much
// to replay, from the last reset before the stretch.
//
// The testbench (SystemVerilog, or VHDL for an entity) reads its steps from
// a file beside it, a line each time an input or an output changes:
//   GAP INPUTS UNKNOWN OUTPUTS CHECKED
// how long until the next (in the dump's unit of time, decimal), then in
// hex the inputs side by side, which of their bits are X or Z, the outputs
// side by side, and which of their bits are compared. Outputs are compared
// halfway to the next step, once all of this one has settled. Where inputs
// change along with a clock's edge, which came first is not in a dump: the
// testbench runs the design both ways, and drops the one that differs first.
// Knows no window.
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "hdlindex.hpp"
#include "tbgen.hpp"

namespace blit {

struct Wave;

// The instances in a dump that could be replayed: each scope whose module
// the design's index knows, with that module's inputs among its signals.
// Under a testbench the index has not got, the modules a scope could be of
// are told by its ports (more than one can fit).
// (Hold the dump's lock.)
struct ReplayInstance {
    u32 scope = 0;
    std::string path;    // "tb.dut"
    std::string module;  // the index's name for it
};
std::vector<ReplayInstance> replay_instances(const Wave& w, const HdlIndex& ix);
// The one a variable of the dump belongs to: its own scope, or the nearest around it (-1: none).
i64 replay_instance_of(const std::vector<ReplayInstance>& all, const Wave& w, u32 var);

struct ReplayPort {
    HdlPort port;
    u32 lane = 0, width = 1;
    u32 at = 0;            // its lowest bit, among the inputs or the outputs side by side
    bool clock = false;
    std::string start;     // (an input's) its bits at the first step: "01x"
};

struct Replay {
    std::string module, instance, dump;
    bool vhdl = false;
    std::vector<ReplayPort> in, out;
    u32 in_bits = 0, out_bits = 0;
    std::vector<std::pair<std::string, std::string>> params;  // the instance's, by name
    std::vector<std::string> imports;
    std::vector<std::string> not_in_dump;  // outputs it has not got
    std::vector<std::string> unknown;      // outputs X or Z all through the stretch
    u64 begin = 0, from = 0, to = 0;       // replayed from; checked from, to (the dump's times)
    bool from_reset = false;               // it begins at a reset, not where the dump does
    bool late = false;                     // the dump itself begins after the simulation did
    u64 with_clock = 0;                    // how many times an input changes along with a clock's edge
    u32 unit_mult = 1;
    i32 unit_exp = -9;
    u64 steps = 0;
    std::string vectors;  // the file of steps
};

// The lanes of the dump a replay reads (to be had first, where they are not here).
std::vector<u32> replay_lanes(const Wave& w, const ReplayInstance& in, const TbPlan& p);

// The replay of an instance over [from, to] of the dump (hold its lock).
// `most`: the steps it may take (past it, it begins at a reset). False, and
// why, where it cannot be made.
bool replay_make(const Wave& w, const HdlIndex& ix, const ReplayInstance& in, const TbPlan& p, u64 from, u64 to, u64 most, Replay* out, std::string* why,
                 const std::function<bool()>& stop = {});

// The testbench: the module `name`, its steps read from the file beside it
// (its own path and ".vec"; VHDL cannot ask for its path: `vectors`, from
// where it is run).
std::string replay_bench(const Replay& r, const std::string& name, const std::string& vectors);

}  // namespace blit
