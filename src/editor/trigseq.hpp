#pragma once
// A trigger that waits for one event after another: a sequence of states,
// each a few rows of "if this then that", with counters and jumps, as a
// logic analyser inside an FPGA runs it, a sample at a time. This is the
// sequence itself, read from its text and written back (a .trig file), and
// run over samples already recorded to see where it would fire. What an
// analyser can take of it, and its own form of it, is trigwrite.hpp's;
// samples from a capture or a simulation's dump, trigsamples.hpp's. Knows no
// window, no file and no vendor.
//
// The text, a line a row:
//
//     # what it catches
//     clock tb.clk
//     state idle
//       if req rising && addr == 0x4x then reset $n, goto busy
//     state busy
//       if ack == 1 && $n == 3 then trigger
//       if ack == 1 then count $n
//       else goto idle
//
// A state's rows are tried in order on each sample, the first that holds is
// taken (none: the state stays as it is), and what it does counts from the
// next sample on. Counters ($name) start at 0. The first state is where it
// starts. `clock` is for a simulation: the signal whose rising edges are
// the samples.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "ila.hpp"

namespace blit {

// One comparison: of a probe (its operator and value as the ILA tab has
// them), or of a counter with a number.
struct TrigTerm {
    std::string name;   // the probe's, or the counter's without its $
    bool counter = false;
    IlaOp op = IlaOp::kEq;
    std::string value;  // as typed ("0x4x"); none for an edge
    u64 count = 0;      // (a counter's)
    bool operator==(const TrigTerm&) const = default;
};
// Any of these lists holds, each when all its terms do; no list at all: always.
using TrigWhen = std::vector<std::vector<TrigTerm>>;

struct TrigRow {
    std::string note;  // the comments above it, a line each
    std::string when;  // the condition as typed ("": always, an else)
    TrigWhen any;
    std::vector<std::string> count, reset;  // counters
    enum Then : u8 { kStay, kGoto, kTrigger } then = kStay;
    std::string to;
};
struct TrigState {
    std::string note;
    std::string name;
    std::vector<TrigRow> rows;
};
struct TrigSequence {
    std::string note;   // the comments at its top, a line each
    std::string clock;
    std::vector<TrigState> states;
    std::string end;    // and those after its last row

    int state(std::string_view name) const;  // (-1: none)
    std::vector<std::string> probes() const;    // the names it asks for, each once
    std::vector<std::string> counters() const;  // in the order they come
};

// A row read ("if ... then ...", "else ..."), and as text; a condition alone.
bool trig_row_read(std::string_view text, TrigRow* out, std::string* why);
std::string trig_row_text(const TrigRow& r);
std::string trig_does_text(const TrigRow& r);  // "reset $n, count $m"
bool trig_when_read(std::string_view text, TrigWhen* out, std::string* why);
bool trig_name_ok(std::string_view name);  // a state's or a counter's

// The whole text read (false, and why with its line, where a line is wrong)
// and written. What is wrong with a sequence that reads: a jump to a state
// that is not there, a row after an else, no trigger, a state never reached.
bool trig_read(std::string_view text, TrigSequence* out, std::string* why);
std::string trig_text(const TrigSequence& s);
std::vector<std::string> trig_faults(const TrigSequence& s);

// ---------------------------------------------------------------- on signals

struct TrigSignal {
    std::string name;  // "u_core/valid", "tb.dut.count[7:0]"
    u32 width = 1;
    u32 comparators = 0;  // an analyser's probe: how many ways it can be compared at once (0: not known)
};
// A signal's name without the range Vivado and the dumps add ("count[7:0]"
// is count, "gen[1].valid" itself).
std::string_view trig_bare(std::string_view name);
// The signal a name stands for: itself, or the one whose path ends with it
// (or that its own path ends with), dots and slashes the same. -1 and why
// for none, or for several.
int trig_signal(const std::vector<TrigSignal>& signals, std::string_view name, std::string* why);

// A probe's comparison on a signal: the value in its width.
bool trig_bind(const TrigTerm& t, u32 width, IlaCompare* out, std::string* why);
// The value's bits, the highest first, as many as the width ("1x0x").
std::string trig_bits(const IlaCompare& c);
// Whether a signal with these bits (0, 1, x), and `before` them the sample
// before ("" none), meets a comparison. A bit not known meets none.
bool trig_holds(const IlaCompare& c, std::string_view bits, std::string_view before);

// ---------------------------------------------------------------- run on samples

// What was recorded: each signal's value where it changes, by sample.
struct TrigSamples {
    struct Signal {
        TrigSignal is;
        std::vector<std::pair<u64, std::string>> changes;  // (the sample it changes at, its bits from there)
    };
    u64 count = 0;
    std::vector<Signal> signals;
    std::vector<u64> windows;  // the samples a window starts at, after the first: it is armed again there
};

// A step of a run: the state it came into, at which sample.
struct TrigStep {
    u64 sample = 0;
    u32 state = 0;
};
struct TrigRun {
    bool fired = false;
    u64 at = 0;       // the sample it fires at
    u64 again = 0;    // how many more times it would, armed again after each
    std::vector<TrigStep> steps;  // to where it fired (or where it was left), the last kMost of them
    u64 dropped = 0;  // (steps before those)
    std::map<std::string, u64> counters;  // as it fired, or at the end
    static constexpr size_t kMost = 200;
};
// Run over samples whose signals are those the sequence's probes name
// (each found with trig_signal). False, and why, where it cannot be.
bool trig_run(const TrigSequence& s, const TrigSamples& on, TrigRun* out, std::string* why);

// The signals' values a sample after another (what trig_run walks, and an
// analyser's own form is tried with): whether each comparison holds at the
// sample it is at. Windows are the caller's to begin again.
class TrigWalk {
public:
    // Which signal each comparison is of.
    TrigWalk(const TrigSamples& on, std::vector<std::pair<int, IlaCompare>> terms);
    void to(u64 sample, bool first);  // (samples in order; first: nothing came before it)
    bool holds(size_t term) const { return holds_[term]; }

private:
    const TrigSamples& on_;
    std::vector<std::pair<int, IlaCompare>> terms_;
    std::vector<size_t> next_;                    // each signal's next change
    std::vector<std::string_view> now_, before_;  // each signal's bits
    std::vector<u8> moved_, look_;                // whether they changed at the last sample; whether to compare them again
    std::vector<u8> holds_;
};

}  // namespace blit
