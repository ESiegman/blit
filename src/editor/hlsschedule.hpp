#pragma once
// High-level synthesis schedules (C or C++ to RTL): which clock cycle each
// operation of a function was put in, its loops, and what holds each of
// them back. One model, whatever tool made it: an HlsSchedule. A tool is a
// row of hls_schedule_tools(), which says where its files are and reads
// them; the reader fills in each function's operations (their cycles, what
// each needs, their C++ line), the blocks they are in with the ways between
// those, and what the tool itself said of a loop. hls_schedule_finish()
// then works out the same things for every tool: the loops, the time within
// a cycle, the operations that take no time folded into those that do, why
// each operation starts no sooner, and what sets a loop's interval. It
// guesses nothing it cannot say so of: a reason comes from the tool's own
// numbers, or the operation is said to be held by nothing in the report.
//   - Vitis HLS (hlsschedvitis.cpp): each function's NAME.verbose.sched.rpt
//     and the run's log;
//   - Bambu (hlsschedbambu.cpp): the graphs --print-dot writes, the run's
//     output if it was kept, and a debug build's dumps for exact lines.
// Drawn by hlsscheddraw.cpp as a diagram tab. Knows no window.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "report.hpp"

namespace blit {

struct DiagramPage;  // (diagrampage.hpp)

constexpr u32 kHlsNone = ~0u;

// What an operation needs before it can start.
struct HlsNeed {
    enum Kind : u8 { kData, kOrder, kControl };  // a value; its turn at a memory; a decision
    u32 op = 0;
    u8 kind = kData;
    bool carried = false;  // from the pass before (of its loop)
};

struct HlsOp {
    // Why it starts no sooner.
    enum Hold : u8 {
        kStart,  // it is in the first cycle there is for it
        kInput,  // what it needs is ready in the cycle it starts in
        kClock,  // that was ready a cycle sooner, with too little of the cycle left
        kPorts,  // its memory's ports are taken
        kUnit,   // the unit it runs on is
        kBlock,  // its part of the program starts there
        kFree,   // nothing in the report
    };
    std::string name, kind;  // "x_load", "load"
    std::string text;        // the tool's own statement
    std::string array;       // the memory it reads or writes
    std::string unit;        // what it runs on, where the tool says
    u32 ports = 0;           // of that memory (0: not said)
    u32 units = 0;           // how many of that unit there are (0: not said)
    std::string file;
    u32 line = 0;        // from 1 (0: not known)
    bool about = false;  // (that line was worked out from the source, not said by the tool)
    u32 first = 0, last = 0;       // its cycles, from 0
    double delay = 0;              // ns, in its last cycle
    double start = -1, end = -1;   // ns from the start of its first cycle and of its last (under 0: not said)
    u32 block = 0;
    std::vector<HlsNeed> needs;
    bool keep = false;    // (shown even where it takes no time)
    bool before = false;  // (in a cycle its loop's first pass starts in, but done once, before the loop)

    u32 loop = kHlsNone;  // found by hls_schedule_finish, as is what follows
    u8 hold = kStart;
    std::string why;
    u32 by = kHlsNone;    // the operation that holds it
    u32 from = 0;         // (the first cycle what it needs would let it start in)
};

// What sets a loop's interval.
struct HlsLimit {
    std::string text;
    std::string file;
    u32 line = 0;
    bool said = false;  // by the tool
};

struct HlsLoop {
    std::string name;
    std::string file;
    u32 line = 0;
    bool about = false;
    u32 parent = kHlsNone;
    u32 first = 0, last = 0;  // the cycles of one pass
    bool pipelined = false;
    u32 ii = 0, target = 0;   // cycles from one pass to the next (0: not said), and those asked for
    std::string trip, latency;
    std::vector<u32> blocks;
    std::vector<HlsLimit> limits;
};

struct HlsFunction {
    std::string name;
    double clock = 0, usable = 0;  // ns: the period, and what of it operations may fill
    u32 cycles = 0;
    std::string latency;  // cycles from its start to its end, where the tool says ("4866", "12 to 90"; "": not said)
    std::vector<HlsOp> ops;
    std::vector<HlsLoop> loops;
    std::vector<std::pair<u32, u32>> ways;  // from one block to another
    bool states = false;                    // (the blocks are the state machine's states, one cycle each)
    u32 folded = 0;  // operations that take no time, left out
};

struct HlsSchedule {
    std::string tool;  // "Vitis HLS 2026.2"
    std::vector<HlsFunction> functions;
    std::vector<std::string> notes;  // what was not there to read
};

struct HlsFile {
    std::string path, text;
};

struct HlsScheduleTool {
    std::string_view name;
    // Where a run's files are: the newest file called `mark` is in the run's
    // folder, which is its path up to `cut`; the schedule is in `folder` of
    // that, in files with these endings, as far as `depth` folders in.
    std::string_view mark, cut, folder;
    std::vector<std::string_view> ends;
    int depth = 0;
    // The endings of what else it reads anywhere in the project, and whether
    // one of those files is it, from its text.
    std::vector<std::string_view> more;
    bool (*is_more)(const HlsFile& f) = nullptr;
    // `sources`: the project's C and C++ files.
    bool (*read)(const std::vector<HlsFile>& files, const std::vector<HlsFile>& sources, HlsSchedule* out, std::string* why) = nullptr;
    std::string_view how;  // how to have it write them, for whoever has none
};
const std::vector<HlsScheduleTool>& hls_schedule_tools();

bool hls_vitis_log(const HlsFile& f);
bool hls_vitis_schedule(const std::vector<HlsFile>& files, const std::vector<HlsFile>& sources, HlsSchedule* out, std::string* why);
bool hls_bambu_more(const HlsFile& f);
bool hls_bambu_schedule(const std::vector<HlsFile>& files, const std::vector<HlsFile>& sources, HlsSchedule* out, std::string* why);

// For the readers. The loops of a function's blocks, numbered in the order
// they run: the outer before the inner, their blocks in order.
std::vector<std::vector<u32>> hls_block_loops(const std::vector<std::pair<u32, u32>>& ways);
void hls_schedule_finish(HlsFunction* f);
// Lines for a function whose tool gave none, from its source: its loops in
// their order where there are as many, and in them the lines that do what
// each operation does. All of them `about`. False: its source was not found.
bool hls_guess_lines(HlsFunction* f, const std::vector<HlsFile>& sources);

// The loops of a schedule as a page, for a tool that has no report of them
// (Bambu), and the rows of its one table: every function's loops in their
// order, and where in the C or C++ each is (its line 0: not known).
struct HlsPlace {
    std::string file;
    u32 line = 0;  // (from 1)
};
std::string hls_loops_page(const HlsSchedule& s, ReportTable* rows, std::vector<HlsPlace>* places);
// Where in the source what a synthesis report names is: a loop by its label
// (one flattened into another by the outer's), or by the line Vitis HLS
// names it after (VITIS_LOOP_12_1), a module where its function is defined,
// one made of a loop (fir_Pipeline_MAC, fir_Outline_MAC) at that loop. The schedule's own
// lines first (null: there is none). Line 0: not found.
HlsPlace hls_source_place(const HlsSchedule* s, const std::vector<HlsFile>& sources, const std::string& name, const std::string& in, bool loop);

// ---------------------------------------------------------------- drawn (hlsscheddraw.cpp)

// The schedule as a diagram tab's page: a diagram a function (its large
// loops in diagrams of their own), a bar an operation over the cycles it
// takes. `file` and `line`: chosen as it opens, if an operation is of it.
DiagramPage hls_schedule_page(const HlsSchedule& s, const std::string& file, u32 line);

}  // namespace blit
