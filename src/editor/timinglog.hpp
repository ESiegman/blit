#pragma once
// Setup and hold violations out of a timing simulation's log, and where in
// a dump each one is (the wave tab marks them: wavetabs.cpp). What every
// simulator prints is one of two things, so one reader does for all:
//
//   - a Verilog timing check written out, with the times that broke it:
//     `$setup( posedge D:12345 ps, posedge CK:12400 ps, 100 ps )` (Questa),
//     `$setuphold<hold>( posedge CK:100 NS, ... )` (Xcelium),
//     `hold(of setuphold)((posedge clk):31190, d:31220, 50)` (CVC), VCS's
//     with `limit: 1000`, the Vivado simulator's with no times in it. The
//     instance and, where the check has none, the time are said beside it:
//     kSays (timinglog.cpp) has the words, a row each;
//   - VITAL's report (IEEE 1076.4, any VHDL simulator): `SETUP HIGH
//     VIOLATION ON D WITH RESPECT TO CLK;`, `Expected := ... Observed := ...
//     At : ...`.
//
// Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Wave;

// A time as a log writes it (Wave::time_of reads it in a dump's unit).
struct LogTime {
    bool given = false;
    u64 digits = 0;
    u32 frac = 0;       // digits after the point
    bool unit = false;  // (none: in the simulation's own unit)
    u32 mult = 1;
    i32 exp = 0;
    std::string text() const;  // "12.5 ns"
};
// The time `s` starts with; how much of it that was (0: none).
size_t log_time(std::string_view s, LogTime* out);

struct TimingViolation {
    // (kSetupHold: a check of both that does not say which was broken.)
    enum Kind : u8 { kSetup, kHold, kSetupHold, kRecovery, kRemoval, kRecRem, kWidth, kPeriod, kSkew, kNoChange } kind = kSetup;
    std::string scope;        // the cell: "tb.dut.q_reg[3]" (dots between, no escapes; "": not said)
    std::string data, clock;  // the ports the check names ("D", "CK"); a pulse's or a period's has only data
    LogTime data_at, clock_at, at;  // when each changed; `at`: when it was said to be broken
    LogTime limit;
    std::string file;         // the cell model's source, as written
    u32 line = 0;
};
std::string_view timing_kind_name(TimingViolation::Kind k);  // "setup", "hold", ...

std::vector<TimingViolation> timing_violations(std::string_view log);

// One found in a dump: the stretch from the first of the two changes to
// the second, and the signals it is marked on.
struct TimingMark {
    u64 from = 0, to = 0;
    TimingViolation::Kind kind = TimingViolation::kSetup;
    struct On {
        u32 var = 0;
        i32 bit = -1;  // (of the lane, from its lowest; -1: all of it)
    };
    std::vector<On> on;
    std::string text;  // "hold tb.dut.q_reg[3].D: 30 after clk, needs 50"
};
// In the order of their times; those outside the dump, or with no time, left
// out (*missed counts them). A cell's port is looked for by its path, and
// the register a cell is named for by the names synthesis gives (q_reg[3],
// q_reg_3_: q's bit 3 in the scope above). Hold the wave's lock shared.
std::vector<TimingMark> timing_marks(const Wave& w, const std::vector<TimingViolation>& all, size_t* missed);

// The marks as the text of a row: a box a violation, those that overlap one
// box that counts them. (Times rise; "" where there is none.)
std::vector<std::pair<u64, std::string>> timing_row(const std::vector<TimingMark>& marks);

}  // namespace blit
