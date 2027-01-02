#pragma once
// An FPGA design's constraints, linked to what they are of: the clocks its
// registers run on (cdcsource.hpp finds them) and its top's ports; and what
// no constraint covers: a clock nothing says the speed of, a port with no
// pin or no timing.
//
// A constraint file's kind is a row of a table (kFormats): its ending, and
// its reader, which gives Constraints that say nothing of the file's own
// language: SDC and what is written in it (XDC, Lattice's PDC and LDC,
// Synplify's FDC, Quartus's QSF), Lattice's LPF, PCF, Gowin's CST. Pins are
// pins.hpp's to read. What a file says in a way blit cannot follow (a
// filter, a variable set elsewhere) is kept and marked, and nothing is said
// to be uncovered for it that it may cover.
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "cdcsource.hpp"
#include "common.hpp"
#include "diagrampage.hpp"
#include "hdlindex.hpp"
#include "pins.hpp"

namespace blit {

struct ConTarget {
    enum What : u8 { kPort, kClock, kNet, kPin, kCell, kInputs, kOutputs, kClocks, kEverything } what = kPort;  // (kInputs and those after it: all of them)
    std::string name;  // a name, or a pattern with * and ?
    bool left_out = false;  // (remove_from_collection: these are not of it)
};
struct Constraint {
    enum Kind : u8 {
        kClock,       // a clock's speed
        kMadeClock,   // one made from another (create_generated_clock)
        kInput,       // when inputs come
        kOutput,      // when outputs are wanted
        kFalse,       // paths not timed
        kMax,         // paths' own limit
        kMulticycle,  // paths given more cycles
        kApart,       // clocks that have nothing to do with each other
        kOther,
    } kind = kOther;
    std::string file;
    u32 line = 0;
    std::string command;  // its first word, as the file has it
    std::string name;     // a clock's
    double period = 0;    // a clock's, in ns (0: not said, or not known)
    double ratio = 0;     // a made clock's period over that of the one it is made from (0: not said)
    std::string value;    // the delay, the cycles
    std::vector<ConTarget> on, source, clock, from, to;  // (source: a made clock's; clock: the one a delay is from)
    std::vector<std::vector<ConTarget>> groups;
    bool known = true;    // (false: part of it blit cannot follow)
};
struct Constraints {
    std::vector<Constraint> list;
    std::vector<PinSetting> pins;  // (of every prop pins.hpp reads)
};
bool constraint_file(std::string_view path);
void constraints_read(const std::string& path, std::string_view text, Constraints* into);

// The top a project's constraints are for: `said` (the build's), else, of the
// modules with ports none instantiates (or only a testbench does), the one
// with the most of the ports they name.
std::string constraint_top(const HdlIndex& ix, const Constraints& c, const std::string& said);

// A top's port as the bits constraints name, its range worked out with the
// parameters' defaults ([W-1:0]). One whose bits cannot be told (a range of
// a package's constant, an array, a type by name) has those `settings` name,
// and `known` false; it is itself where they name none.
std::vector<PinPort> pins_of_port(const HdlModule& m, const HdlPort& p, const std::vector<PinSetting>& settings, bool* known = nullptr);

struct ConPort {
    std::string name, dir, range;
    HdlPlace at;
    size_t bits = 1, pinned = 0, timed = 0;  // how many of its bits have a pin, a delay (or a path that says they need none)
    bool clock = false;     // a clock comes in by it
    std::string pin, iostd;  // (one bit's, or the first's)
    std::string pin_file;    // where its pin is set
    u32 pin_line = 0;
    std::vector<size_t> by;  // the constraints on it (Constraints::list)
};
struct ConClock {
    std::string name;  // the design's, or the constraint's where the design has none
    int design = -1;   // (in ConLinks::clocks_of)
    enum State : u8 {
        kSet,      // a constraint says its speed
        kFollows,  // it is made from one that has it, as tools work out for themselves
        kNone,     // nothing says it
        kOutside,  // a constraint's alone: a clock outside the chip, for the delays
    } state = kNone;
    double period = 0;
    std::string why;         // in a few words
    std::vector<size_t> by;  // the constraints that say its speed
    std::vector<size_t> also;  // those that name it otherwise
};
struct ConProblem {
    std::string file;
    u32 line = 0, col = 0;
    std::string message;
};
struct ConLinks {
    std::string top;
    std::vector<CdcClock> clocks_of;
    std::vector<ConClock> clocks;  // those with no speed first
    std::vector<ConPort> ports;
    std::vector<ConProblem> problems;
    std::vector<std::string> on_nothing;  // each constraint's: what it names that is not in the design ("": all is)
};
ConLinks constraint_links(const HdlIndex& ix, const std::string& top, std::vector<CdcClock> clocks, const Constraints& c);

// ------------------------------------------- a clock given its constraint
// Whether a file of that kind can say how fast a clock is (not a .cst or a .qsf, which place pins alone).
bool constraint_times(std::string_view path);
// Of `files`, where clock `which` (of l.clocks) is to be constrained: the one
// that sets its pin, else the one that constrains another clock, else an
// .sdc, else the first that can say it ("": none can).
std::string constraint_clock_file(const ConLinks& l, const Constraints& c, size_t which, const std::vector<std::string>& files);
// The line that says it there, as that kind of file has it: create_clock (XDC,
// SDC and those written in it), FREQUENCY (LPF), set_frequency (PCF). Empty,
// and why, for a clock a register divides where create_clock is not how that is said.
std::string constraint_clock_line(const ConLinks& l, const Constraints& c, size_t which, std::string_view path, double period, std::string* why);
// A period as it is typed, in ns: "10", "10 ns", "0.5 us", or a frequency ("48 MHz"); none: it is not one.
std::optional<double> clock_period_typed(std::string_view text);

// As a diagram tab's page: paths from `root`; what the line `line` of `file`
// constrains, or the port or clock `name`, chosen.
DiagramPage constraint_page(const ConLinks& l, const Constraints& c, const std::string& root, const std::string& file, u32 line, const std::string& name);

}  // namespace blit
