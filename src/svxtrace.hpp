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

}  // namespace blit
