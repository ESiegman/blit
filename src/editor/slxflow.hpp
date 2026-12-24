#pragma once
// How the values of a Simulink model (slx.hpp) flow, worked out from the
// file as it is, without Simulink: every block of every system in one
// graph, a subsystem gone through to what is in it (its ports, a Goto to
// its Froms); the algebraic loops in it (a ring of blocks whose outputs all
// depend on their inputs in the same step), and each block's sample time,
// its own or taken from what feeds it. What Simulink alone could say (a
// library block, an S-function) is taken to pass its input on, and a loop
// that rests on that is said to be only a possible one.
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "slx.hpp"

namespace blit {

struct SlxRate {
    enum Kind : u8 {
        kUnknown,     // inherited, and nothing here says from what
        kContinuous,
        kConstant,    // worked out once
        kDiscrete,    // each `period` seconds, or as often as `said` ("Ts") says
        kTriggered,   // when its subsystem is called or triggered
        kSeveral,     // a subsystem's, whose blocks do not agree
    } kind = kUnknown;
    double period = 0, offset = 0;
    std::string said;  // a variable or an expression, as the model has it
    bool operator==(const SlxRate&) const = default;
};
// As a block's SampleTime has it: "-1" (inherited: false), "0", "inf",
// "0.01", "1/100", "[0.01 0.002]", "Ts".
bool slx_rate_read(const std::string& text, SlxRate* out);
// "continuous", "0.01 s", "Ts", "0.01 s, from 0.002 s".
std::string slx_rate_text(const SlxRate& r);

// A block of the flat graph: which of the model's systems it is in, and
// which of that system's blocks it is.
struct SlxAt {
    size_t system = 0, block = 0;
    bool operator==(const SlxAt&) const = default;
};
struct SlxEdge {
    size_t from = 0, to = 0;  // blocks of the graph
    enum Pass : u8 { kNo, kMaybe, kYes } pass = kYes;  // whether `to`'s output depends on this input in the same step
    bool atomic = false;      // no line: an atomic subsystem's input to its outputs, all worked out at once
};
struct SlxLoop {
    std::vector<size_t> ring;    // blocks of the graph, each feeding the next, the last the first
    std::vector<size_t> all;     // every block that is on some ring of this loop
    bool possible = false;       // it rests on a block of which the file does not say
    size_t atomic = ~size_t{0};  // it is there only because this subsystem (a block of the graph) is atomic
};

struct SlxFlow {
    std::vector<SlxAt> blocks;
    std::vector<std::vector<size_t>> at;  // the graph's block of [system][block]
    std::vector<SlxEdge> edges;
    std::vector<SlxRate> rates;           // each block's
    std::vector<SlxLoop> loops;
    std::vector<int> loop_of;             // the loop a block is in, or -1
    // Whether a line of a system (SlxSystem::lines) is on a loop.
    bool looped(const SlxModel& m, size_t system, const SlxLine& line) const;
    // The model's different rates, the fastest first (continuous before all, then a variable's).
    std::vector<SlxRate> kinds() const;
};

SlxFlow slx_flow(const SlxModel& m);

// A block's value for a parameter: its own, else the model's default for its type ("": neither).
std::string slx_param(const SlxModel& m, const SlxBlock& b, const std::string& name);
// A block's path: its system's, a slash and its name on one line.
std::string slx_path(const SlxModel& m, const SlxAt& at);
std::string slx_one_line(const std::string& name);

}  // namespace blit
