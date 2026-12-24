#pragma once
// A run in fixed point compared with the same run in floating point, signal
// by signal: how far they are apart, from when on they are further apart
// than they may be, and how (the error grows; the fixed-point value stands
// at the end of its range, or went round it; or it is only too coarse).
// The two runs come from a model run twice (SlxFeature asks MATLAB, which
// writes them as one file of numbers and a list of them) or from two
// tables of signals over time, whatever made them (a C test's output, a
// testbench's, NumPy's).
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct FixSignal {
    std::string sid;   // the block it leaves, by its number in the model ("": from a table)
    u32 port = 1;      // and the block's port
    std::string name;  // the signal's own, a table's column
    std::string type;  // "sfix16_En12", as what ran it says
    double step = 0;   // the type's (one unit in the last place; 0: floating point, or not known)
    double lo = std::numeric_limits<double>::quiet_NaN(), hi = std::numeric_limits<double>::quiet_NaN();  // its range
    bool counted = false;        // its times are rows of a table that has none
    std::vector<double> t, v;    // fixed point
    std::vector<double> ft, fv;  // floating point
};

// "2 steps" (the type's; the floating signal's 0.1% where there is no type),
// "0.1%" (of the floating signal's largest value), "0.01".
struct FixTolerance {
    enum Kind : u8 { kSteps, kPart, kValue } kind = kSteps;
    double by = 2;
};
bool fix_tolerance_read(std::string_view text, FixTolerance* out);

struct FixResult {
    enum How : u8 { kWithin, kDrifts, kSaturates, kWraps, kApart } how = kWithin;
    size_t points = 0;
    double may = 0;         // how far apart they may be
    double step = 0;        // the type's, said or seen in its values
    double worst = 0, worst_t = 0;
    double first_t = 0;     // past `may` from here on (how is not kWithin)
    std::vector<double> t, held, error;  // the floating value at each of the fixed run's times, and what is left of it
};
FixResult fix_compare(const FixSignal& s, const FixTolerance& tol);
// "drifts from 0.34 s: 0.012 apart at most (49 steps of sfix16_En12)".
std::string fix_said(const FixSignal& s, const FixResult& r);

// A table of signals over time: a row of names, then one of numbers a time,
// between commas, semicolons or tabs. A first column named t or time is the
// time, else the rows are counted. False, and why.
struct FixTable {
    bool timed = false;
    std::vector<std::string> names;
    std::vector<double> t;
    std::vector<std::vector<double>> columns;
};
bool fix_table_read(std::string_view text, FixTable* out, std::string* why);
// The columns both have, by name (the fixed run's order).
std::vector<FixSignal> fix_tables(const FixTable& fixed, const FixTable& floating);

// What MATLAB wrote of a model run twice: the list of signals (JSON) and
// their numbers (doubles, one after another: matlabsession.cpp, 'fixfloat').
bool fix_run_read(std::string_view json, std::string_view numbers, std::vector<FixSignal>* out, std::string* why);

}  // namespace blit
