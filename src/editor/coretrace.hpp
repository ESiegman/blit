#pragma once
// A processor's instructions as a simulation's dump shows them
// (docs/hdl.md, "Custom instructions" and "Interrupt latency"): at each
// edge of its clock, whether one has just ended, where and which; when a
// custom one began in the unit that runs it, and when that was done.
//
// Which signals say so is data. Those that cores and interfaces have by
// convention are known by their names (known_watches, coretrace.cpp: a
// row each); a project names its own in .blit/instructions.json's "watch", as
// expressions over the dump's signals:
//
//   { "name": "FIR unit", "clock": "tb.clk", "insn": "tb.dut.fir_insn",
//     "start": "tb.dut.fir_start", "done": "tb.dut.fir_done" }
//   { "name": "core", "retired": "wb_valid && !stall", "pc": "wb_pc", "enters": "trap_taken" }
//
// Without "insn", the program's own bytes at "pc" say which one it is.
// Knows no window, and no core or instruction set outside the table; the
// dump's lock held, shared, by the caller.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "custominsn.hpp"
#include "hdlexpr.hpp"
#include "wave.hpp"

namespace blit {

struct WavePipe;
struct WavePipeSpec;

// An expression over a dump's signals, read as a register reads them at a
// clock's edge: as they were just before it.
class WaveSampled {
public:
    // False, and why: a name is no signal's, or it is no expression. scope:
    // where its names are looked for first.
    bool read(const Wave& w, const std::string& text, const std::string& scope, std::string* why);
    bool there() const { return there_; }
    // Its value before the edge at t (false: x, z, or not yet known). The
    // edges are asked about in order: what does not change is kept.
    bool at(u64 t, u64* value);
    bool is(u64 t) { u64 v = 0; return there_ && at(t, &v) && true_; }

private:
    HdlExpr expr_;
    std::vector<std::pair<std::string, u32>> vars_;
    const Wave* wave_ = nullptr;
    bool there_ = false, known_ = false, true_ = false;
    u64 value_ = 0, from_ = 1, until_ = 0;  // (what is kept holds in [from_, until_))
};

// One place that shows instructions, found in a dump.
struct CoreWatch {
    std::string name;   // "RVFI", or the project's own
    std::string scope;  // where it is ("tb.dut.core")
    u32 clock = 0;
    WaveSampled insn, pc, start, start_id, done, done_id, retired, enters, unless;
    // What it can say: an instruction's cycles in the unit that runs it,
    // else the cycles since the one before it ended.
    bool spans() const { return start.there() && done.there(); }
};

// Those of the project (`own`: false, and why, where one is wrong), then
// those known by their names.
bool core_watches(const Wave& w, const std::vector<InsnWatchText>& own, std::vector<CoreWatch>* out, std::string* why);

// How often a custom instruction ran, and how many cycles it took.
struct InsnTimes {
    u64 count = 0, least = 0, most = 0, sum = 0;
    u64 most_at = 0;          // when the longest one began (a time of the dump's)
    std::map<u64, u64> took;  // how many took so many cycles
    void add(u64 cycles, u64 at);
    u64 median() const;
};
struct InsnTiming {
    std::string name, scope;
    bool spans = false;  // (CoreWatch::spans)
    u64 cycles = 0;      // the clock's edges looked at
    u64 all = 0;         // the instructions seen, custom or not
    u64 cut = 0;         // custom ones that began and were never done
    std::map<u32, InsnTimes> insns;                       // by InsnBook::insns()'s number
    std::map<std::pair<u32, u64>, InsnTimes> at;          // and by where in the program (where it says)
    bool places = false;
};
// machine: whose instructions they are (0: any the project describes).
// code: the program's bytes at an address (null: not known). stop: asked
// now and then (what was seen until then is given).
using CodeAt = std::function<std::string_view(u64)>;
InsnTiming insn_timing(const Wave& w, const InsnBook& book, CoreWatch& watch, u16 machine, bool little, const CodeAt& code, u64 t0, u64 t1, const std::function<bool()>& stop = {});
// The same from a pipeline's stages (waveflow.hpp), whose IDs are
// addresses: from an instruction's first stage to its last.
InsnTiming insn_timing(const InsnBook& book, const WavePipe& pipe, u16 machine, bool little, const CodeAt& code);

}  // namespace blit
