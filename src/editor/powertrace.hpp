#pragma once
// A board's current over time, whichever meter measured it, in one shape: a
// VCD blit wrote (a PPK2's recording, an instrument's readings logged, the
// supply rails') or any other with a current in it, or the CSV a meter's
// own program saves. What a file's columns or signals are is read from
// their names and units, so no meter is named here. What is made of it, the
// sleeps and the battery's life: powerlife.hpp.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct PowerTrace {
    std::string name;  // the signal or the column the current is
    // Each sample's time in seconds and its microamps: it stands for the
    // time since the one before it (the first, for as long as the second).
    std::vector<double> at;
    std::vector<float> ua;
    double start = 0;  // when the first begins
    double volts = 0;  // the board's (0: the file does not say)
    bool timed = false;
    i64 unix_ns = 0;   // (timed) time 0 by the wall clock
    // The logic inputs measured beside it: each change, and what it is from then.
    struct Input {
        std::string name;
        std::vector<std::pair<double, bool>> edges;
    };
    std::vector<Input> inputs;

    double end() const { return at.empty() ? start : at.back(); }
    double seconds() const { return end() - start; }
    // Microcoulombs from one time to another.
    double charge(double from, double to) const;
};

// Read from a file's text, VCD or CSV by what is in it. `want`: which
// current, by name, where it has several; those it has are left in `others`
// when none is chosen (then false, and why empty). False, and why.
bool power_trace_read(std::string_view text, const std::string& want, PowerTrace* out, std::vector<std::string>* others, std::string* why);
// Whether a VCD's header has a current in it.
bool power_trace_vcd(std::string_view head);

// "20 uA", "1.5mA", "300 nA", "0.02 A" as microamps.
bool current_parse(std::string_view text, double* ua);
// A line's date and time at its start, in Unix ns, and the line after it:
// "2026-12-23 14:02:03.120 " by the clock here, "2026-12-23T14:02:03.120Z"
// and "...+01:00" by the one they name.
bool wall_time_read(std::string_view* line, i64* unix_ns);

}  // namespace blit
