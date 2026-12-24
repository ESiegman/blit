#pragma once
// A WaveDrom timing diagram read as data (WaveJSON: wavedrom.cpp draws it),
// and its named constraints checked against the waves. They are a list
// beside "signal", which WaveDrom itself passes over:
//
//   { signal: [
//       { name: 'clk', wave: 'p....' },
//       { name: 'd',   wave: 'x.3.x', phase: 0.2 } ],
//     config: { cell: '10ns' },
//     constraints: [
//       'tSU: setup d before clk rise >= 3ns',
//       'tH: hold d after clk rise >= 2ns',
//       'tCO: clk rise to q change <= 8ns',
//       'tCS: cs low >= 40ns',
//       'tAB: a to b 2ns..5ns' ] }
//
// a and b there are points the signals' "node" strings name. An edge is a
// signal's rise, fall or change. A limit is >=, <=, >, <, = or a range; in
// cells where it has no unit, else config's `cell` says how long one is.
//
// What is measured: setup, from the data's last change to each such edge
// of the clock (a change drawn at the edge itself is one it causes: it
// counts for hold), at the edges where the data is known; A to B, from
// each A to the first B after it, before the next A. Where a gap (|) in
// either wave lies between, the time is longer than it is drawn: only what is sure is said.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

struct TimingRow {
    std::string name, wave, node;
    std::vector<std::string> data;
    double period = 1, phase = 0;
    u32 depth = 0;
    bool heading = false;  // a group's name
};

struct TimingMeasure {
    enum State : u8 { kMet, kBroken, kUnsure };  // (unsure: a gap in between)
    double from = 0, to = 0;  // in cells, as drawn
    u8 state = kMet;
    double took() const { return to - from; }
};

struct TimingCheck {
    std::string name, rule;  // "tSU", "setup d before clk rise >= 3ns"
    std::string limit;       // "\xE2\x89\xA5 3 ns"
    std::string error;       // it does not read, or names what is not there
    int row = -1;            // the signal it is about (its data, what goes low, B's)
    std::vector<TimingMeasure> at;
    u32 line = 0;            // in the source, from 1
    bool broken() const;
};

struct WaveArrow {  // WaveDrom's "edge": 'a~>b text'
    double from = 0, to = 0;
    int from_row = -1, to_row = -1;
    std::string shape, text;
};

struct WaveNode {  // a named point (WaveDrom shows those in lower case)
    char name = 0;
    int row = -1;
    double at = 0;
};

struct WaveDiagram {
    std::vector<TimingRow> rows;
    std::string head, foot;
    double hscale = 1;
    double cell = 0;  // a cell's length in seconds (0: not said)
    std::vector<WaveNode> nodes;
    std::vector<WaveArrow> arrows;
    std::vector<TimingCheck> checks;  // checked as it is read
};
// False: it is not WaveJSON, and why in `err`.
bool wavedrom_read(std::string_view source, WaveDiagram* out, std::string* err);

// A length in cells as it is said: "3 ns", or "1.5 cells".
std::string timing_text(double cells, double cell_seconds);
// The checks that are broken or do not read, a line each: "tSU: 2 ns at 40 ns, needs >= 3 ns".
std::vector<std::string> timing_broken(const WaveDiagram& d);
// "2 of 3 constraints hold", and so on.
std::string timing_summary(const WaveDiagram& d);

// The diagram as a diagram tab's page: each constraint a node (Enter goes to
// its line), every measure as its tables.
DiagramPage timing_page(const std::string& name, std::string_view source, const std::string& file, u32 first_line);

}  // namespace blit
