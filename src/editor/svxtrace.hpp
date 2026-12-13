#pragma once
// Where an X came from (appsv.cpp asks it from a wave tab): from a signal
// that is X or Z at a time, back through what drives it in the design's
// sources (hdlindex.hpp: the module each instance in the path is, the
// lines that assign the signal, an instance's output wired to it, an input
// port's connection in the instance above), each step the signal its
// driver reads that is X or Z at that time too, until one whose driver
// reads none: where the X starts (a register never reset, a signal with no
// driver, an input given X from above). Read from the sources' text, as
// the drivers and loads are, and the values as the dump has them. Knows no
// window.
#include <functional>
#include <string>
#include <vector>

#include "common.hpp"
#include "hdlindex.hpp"

namespace blit {

struct XStep {
    std::string path;   // the signal, as the dump names it (tb.dut.u_rx.q)
    std::string value;  // its bits at the time (most significant first: "xx01")
    HdlPlace at;        // the line that drives it (else where it is declared)
    std::string line;   // that line, trimmed
    std::string why;    // the last step's: why the X starts there
};

// The chain from `start` back (at most `most` steps). `read` gives a
// source's text; `value` a path's bits at the time (false: the dump has no
// such signal). The first step is `start` itself; a start that is neither X
// nor Z is one step, said so.
std::vector<XStep> x_trace(const HdlIndex& ix, const std::function<bool(const std::string& file, std::string* text)>& read,
                           const std::function<bool(const std::string& path, std::string* bits)>& value, const std::string& start, u32 most = 32);

bool x_unknown(std::string_view bits);  // any x or z in it

// Why a signal has the value it has at a time: the assignment that gave it
// that value (an always block's or an assign's), the conditions on the way
// to it (each if and else, each case's item) and whether each held, what
// its right side read and their values, when it took it, and, for a
// register that kept it since, what its clock's last edge did. Read from
// the sources' text as x_trace reads them; a register's inputs sampled
// just before the edge that set it (an asynchronous reset's: at it), a
// combinational one's at the time. Names in a condition worked out as the
// dump has them, else as the module's parameters or an enum's names.
struct WhyCond {
    std::string text;    // the condition as written ("en && !busy", "state == IDLE")
    std::string shown;   // as shown: "if (en && !busy)", "else of if (rst)", "case (state) IDLE:"
    bool want = true;    // true: it must hold (an if's branch, a case's item); false: it must not (an else)
    bool known = false;  // its value worked out
    bool held = false;   // (known) it went the way the path needs
    HdlPlace at;
};
struct WhyRead {
    std::string name, path, value;  // the name read, the dump's path, its bits (empty: not in the dump)
};
struct WhyValue {
    std::string path, value;  // as the dump has it at the time
    u64 since = 0;            // when it took that value
    u64 sampled = 0;          // when the inputs were read for it
    bool sequential = false;  // set by a clock's edge
    std::string clock;        // (sequential) the clock's path
    HdlPlace at;              // the assignment that set it (else where it is declared)
    std::string line;         // that line, trimmed
    std::string rhs;          // its right side, as written
    std::string rhs_value;    // what it works out to at the sample time (empty: not worked out)
    std::vector<WhyCond> conds;  // the conditions that chose it, outermost first
    std::vector<WhyRead> reads;  // the names its right side reads (and its conditions), with their values
    std::string held;         // (a register that has kept the value since) what the last edge did
    std::string why;          // when no assignment explains it: why not (an input, an instance's output, no driver)
    std::vector<std::string> follow;  // the paths worth asking why of next (a port inside, the signal above)
    bool sure = true;         // false: more than one assignment could have set it, or a condition could not be worked out
};

// `value(path, t, bits, since)`: a path's bits at time t and since when it
// has had them (false: the dump has no such path, or no value then).
using WhyDump = std::function<bool(const std::string& path, u64 t, std::string* bits, u64* since)>;
WhyValue why_value(const HdlIndex& ix, const std::function<bool(const std::string& file, std::string* text)>& read, const WhyDump& value, const std::string& path, u64 t);

}  // namespace blit
