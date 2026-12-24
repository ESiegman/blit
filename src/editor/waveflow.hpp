#pragma once
// Questions asked of a dump's cycles (wavetabs.cpp asks them, appsv.cpp
// shows the answers): each a clock's edges, the signals read as a register
// reads them, just before each edge.
//
//  - Valid/ready throughput (latency-insensitive design's channels, Carloni,
//    McMillan and Sangiovanni-Vincentelli, TCAD 2001): each cycle a
//    handshake transfers, is back-pressured (valid, not ready), starves
//    (ready, not valid) or idles; counted per channel, the longest stall
//    named. The stage that limits a pipeline is the one whose input is
//    back-pressured while its output starves.
//  - A pipeline diagram (Konata's, Shioya): each stage's valid and the ID
//    it holds (a PC, a tag) followed through the stages cycle by cycle, an
//    instruction a row; written out as Kanata's log for Konata itself.
//  - A formal counterexample explained (RuleBase's red dots, Beer,
//    Ben-David, Chockler, Orni and Trefler, CAV 2009): the signal-cycle
//    pairs whose flip would make the failed assertion pass.
// Knows no window; the dump's lock held, shared, by the caller.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "wave.hpp"

namespace blit {

// A clock's edges (rising: edge 1, falling -1, both 0), in time order.
std::vector<u64> wave_edges(const Wave& w, u32 var, int edge = 1);
// The clock for signals in `scope`: a 1-bit variable named clk, clock,
// aclk, clk_i or *_clk, nearest the scope; -1 if none.
i64 wave_clock_near(const Wave& w, const std::string& scope);

// ---- valid/ready

struct WaveHandshake {
    std::string name;  // "tb.dut.s_axis_t", "tb.u_fifo.in_" (the paths' common start)
    u32 valid = 0, ready = 0;
};
// The handshakes in the dump: each variable named *valid with a *ready of
// the same start in the same scope (tvalid/tready, in_valid/in_ready,
// awvalid/awready).
std::vector<WaveHandshake> wave_handshakes(const Wave& w);

struct WaveFlow {
    u64 cycles = 0, transfers = 0, stalls = 0, starves = 0, idles = 0, unknown = 0;
    u64 longest = 0, longest_at = 0;  // the longest run of stalled cycles, and the time it began
};
// `moved`, if given: the time of each transfer.
WaveFlow wave_flow(const Wave& w, const WaveHandshake& h, const std::vector<u64>& edges, u64 t0, u64 t1, std::vector<u64>* moved = nullptr);

// ---- pipeline

struct WavePipeStage {
    std::string name;
    u32 valid = 0, id = 0;
};
struct WavePipeSpec {
    u32 clock = 0;
    int edge = 1;
    std::vector<WavePipeStage> stages;  // in the pipeline's order, first stage first
};
// The spec's text, a line each: "clock PATH [negedge]" and "stage NAME
// VALID ID" (names as the dump has them, or their ends); # starts a note.
bool wave_pipe_spec(const Wave& w, std::string_view text, WavePipeSpec* out, std::string* why);

struct WavePipeInsn {
    u64 id = 0;              // the ID it carried
    u64 first = 0;           // the cycle it entered (an index into the edges)
    std::vector<i32> stage;  // a cycle each from first: the stage it was in (-1: none, a bubble)
    bool retired = false;    // it left from the last stage (else it was flushed, or the run ended)
};
struct WavePipe {
    std::vector<u64> times;  // each cycle's edge
    std::vector<WavePipeInsn> insns;
};
WavePipe wave_pipe(const Wave& w, const WavePipeSpec& s, u64 t0, u64 t1);
// The same as Kanata's log (version 0004), for Konata.
std::string wave_pipe_kanata(const WavePipe& p, const WavePipeSpec& s);

// ---- a counterexample explained

// An assertion read: `assert property (@(posedge clk) disable iff (r) a |-> ##2 b)`,
// `assert (x == $past(y))` in an always block (its clock that block's), or the
// same written bare ("a |=> b", "@(posedge clk) req |-> ##[1:3] ack" not: one delay).
struct WaveProperty {
    std::string text;               // as read
    std::string clock;              // as written (empty: the dump's nearest)
    int edge = 1;
    bool comb = false;              // an always @* block's: its values as they are in each cycle, not before it
    std::string disable;            // disable iff's expression
    std::string ante, cons;         // the implication's sides (no antecedent: ante empty)
    u32 delay = 0;                  // cycles from the antecedent to the consequent (|=> is ##1 more)
};
bool wave_property(std::string_view text, WaveProperty* out, std::string* why);
// An assertion's statement in a source: from `line` (from 1) to its ;, and
// the clock of the always block around it (`always @(posedge clk)` before it).
std::string wave_property_at(std::string_view source, u32 line, std::string* block_clock, bool* comb);

struct WaveCause {
    std::string path;  // the signal
    u64 cycle = 0, time = 0;
    std::string value;  // its bits then
};
struct WaveExplained {
    bool failed = false;     // an attempt failed (else: why says it held throughout)
    u64 from = 0, to = 0;    // the failed attempt's cycles: its antecedent's and its consequent's
    u64 from_time = 0, to_time = 0;
    std::vector<WaveCause> causes;
    std::string why;
};
// The last attempt that failed at or before `at` (a time), and the values
// whose flip makes it pass. `scope`: where its names are looked for first.
WaveExplained wave_explain(const Wave& w, const WaveProperty& p, const std::string& scope, u64 at);

}  // namespace blit
