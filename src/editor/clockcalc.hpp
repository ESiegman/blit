#pragma once
// A clock worked out: the settings of a chip's PLL (an FPGA's or a
// microcontroller's) that come nearest to the frequencies asked for, how far
// off each is, the buses below it, and the code that sets it (appclocks.cpp).
//
// Every PLL has the same shape here:
//
//   PFD = in / d,  VCO = PFD * m (* post, where the feedback is taken after
//   the VCO's own divider),  an output = VCO / its divider (/ a second one)
//
// and is described in JSON: blit's own in clocks/*.json, a file for each
// maker, and a project's in .blit/clocks.json (docs/embedded.md, "Describing
// a PLL"). No chip is named in code. Reads and runs nothing.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bustiming.hpp"
#include "common.hpp"

namespace blit {

struct ClockSpan {
    double from = 0, to = 0;  // (0 and 0: any)
    bool has(double v) const { return (!from && !to) || (v >= from * (1 - 1e-9) && v <= to * (1 + 1e-9)); }
};

struct ClockOutput {
    std::string name, what;  // "R", "SYSCLK"
    TimingRange div, then;   // (then: a second divider after it, never the larger of the two)
    ClockSpan hz;
    std::string from;        // the output it divides ("": the VCO)
    int port = 0;            // its clk_out in the module written
};
struct ClockBus {
    std::string name, from;  // "APB1", from "AHB" ("": the first output)
    double most = 0;
    TimingRange div;
};
// What is written for it: lines with ${expression} in them, and ${@WORD};
// "?NAME:line" only where that output, source or mode is used, "!NAME:line" where not.
struct ClockCode {
    std::vector<std::string> lines;
    bool verilog = false;  // a module of its own, with clk_in, reset, clk_out0... and locked; else C, put at the cursor
};

// One way a PLL is set: its source, its speed grade and its mode chosen.
struct ClockSetup {
    std::string source, grade, mode;  // "HSE", "-1", "" (each "": it has but one)
    double hz = 0;                    // the usual clock in
    ClockSpan in, pfd, vco;
    TimingRange d, m, post;
    std::string post_output;          // whose divider `post` is ("": of no output that can be asked for)
    enum Prefer : u8 { kHigh, kLow, kNear } prefer = kHigh;  // of settings as good, the VCO's: the fastest, the slowest, the nearest to
    double prefer_hz = 0;
    bool whole_first = false;         // of settings as good, one with a whole m
    std::vector<ClockOutput> outputs;
    std::vector<ClockBus> buses;
    std::vector<std::pair<std::string, std::string>> set;    // a setting's name and the expression for it
    std::vector<std::pair<std::string, std::string>> words;  // for the code
    std::string file = "clk_pll";     // the module's name
    std::shared_ptr<const ClockCode> code;
};
struct ClockUnit {
    std::string name, clock, note, usual;  // (clock: what it is made from; usual: outputs to begin with, as typed)
    std::vector<std::string> chips;        // how a run configuration's chip or an FPGA's part starts: "stm32f4", "xc7a"
    std::vector<std::string> files;        // or what a project for it has: ".pcf"
    std::vector<std::string> ioc;          // where a CubeMX project says the clock in
    std::vector<ClockSetup> setups;        // the usual source and grade first
};

// JSON's "plls"; what is wrong with it in errors, a line each.
std::vector<ClockUnit> clock_units_read(std::string_view json, std::vector<std::string>* errors);
const std::vector<ClockUnit>& clock_units();  // those built in

// What is asked: "100 -> 25, 148.5" or "8MHz 168M 48M", in MHz where no unit
// is said, a source by its name in place of the clock in ("HSI 170", or
// "HSE=25 168" with its clock), "-"
// for an output that is not wanted; "Q=48MHz" an output by its name,
// "grade=-2"; and settings to check: "d=8 m=336 p=2 q=7".
struct ClockAsk {
    std::string source, grade;
    double in = 0;
    std::vector<double> outs;                         // in the outputs' order (0: not wanted)
    std::vector<std::pair<std::string, double>> named;  // (the name in small letters)
    std::vector<std::pair<std::string, double>> fixed;  // dividers said: "d", "m", an output's
};
bool clock_ask_read(std::string_view text, const ClockUnit& unit, ClockAsk* out, std::string* why);

struct ClockMade {
    size_t output = 0;  // of the setup's
    double want = 0;    // (0: only its divider was said)
    double div = 1, then = 1, hz = 0;
    double error() const { return want ? hz / want - 1 : 0; }
};
struct ClockWay {
    const ClockSetup* setup = nullptr;
    double in = 0, d = 1, m = 0, post = 1, pfd = 0, vco = 0;
    double error = 0;  // its outputs', added up
    std::vector<ClockMade> outs;
    struct Bus {
        std::string name;
        double div = 1, hz = 0;
        bool over = false;  // faster than it may be
    };
    std::vector<Bus> buses;
    std::vector<std::pair<std::string, std::string>> set;  // worked out
    std::vector<std::string> wrong;                        // what the chip's limits say against it
};
struct ClockAnswer {
    std::vector<ClockWay> ways;  // the best first (one, where d and m were both said)
    std::string why;             // (none: why)
};
// (The unit is to outlive the answer.)
ClockAnswer clock_solve(const ClockUnit& unit, const ClockAsk& ask);

std::string clock_mhz(double hz);  // "148.4375"
// The code for a way ("": the PLL has none), as `name`; and where it is a
// module, an instance of it, each line after `indent`, on `clk`.
std::string clock_code(const ClockWay& w, const std::string& name);
std::string clock_instance(const ClockWay& w, const std::string& name, const std::string& indent, const std::string& clk);

// The answer as the tab's lines; style and way as TimingLine's.
std::vector<TimingLine> clock_page(const ClockUnit& unit, const ClockAnswer& a, size_t chosen);

}  // namespace blit
