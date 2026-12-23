#pragma once
// blit's own checks of a design's logic, the same for Verilog and VHDL
// (rtlmodel.hpp's processes and assignments, whichever reader made them):
//   - a sensitivity list that leaves out a signal the process reads, or
//     that has a level among its edges;
//   - unsafe asynchronous resets: one decoded by logic that can glitch, one
//     taken high in one place and low in another, one that loads a signal,
//     and registers a reset leaves out where it resets the others beside
//     them (it becomes their enable);
//   - clocks made by logic that can glitch: a gate with no latch that
//     holds its enable, a choice between clocks, a counter decoded.
// Where a name's driver is not in sight, nothing is said of it.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hdlindex.hpp"
#include "rtlmodel.hpp"

namespace blit {

// The checks of one source, `path` its name in the design's index `ix` (for
// what its instances' ports are, and a VHDL architecture's entity; none:
// the source alone).
std::vector<HdlCheck> rtl_checks(const std::string& path, std::string_view text, const HdlIndex* ix = nullptr);

// A clocked process: its clock, its asynchronous resets, and what it does
// in one and at an edge. It points into the process it was read from.
struct RtlClocked {
    struct Reset {
        RtlExpr on;
        bool high = false;  // it resets when high
    };
    const RtlProcess* process = nullptr;
    std::optional<RtlExpr> clock;          // (none: which of its edges is the clock cannot be told)
    bool rising = true;
    std::vector<Reset> resets;
    const RtlExpr* reset_logic = nullptr;  // the resets' condition, where it is not an or of them
    const RtlStmt* choice = nullptr;       // the if between reset and clock
    std::vector<const std::vector<RtlStmt>*> in_reset, at_edge;
    bool wrong_level = false;              // the reset is tested for the other level than its edge starts it at
};
std::optional<RtlClocked> rtl_clocked(const RtlProcess& p);  // (none: combinational, a latch, or a testbench's)

// What the module's own processes use as a clock, and as an asynchronous
// reset (true: when high), into the module of its name.
void rtl_note_ports(const RtlFile& f, const std::map<std::string, HdlModule*>& modules);

}  // namespace blit
