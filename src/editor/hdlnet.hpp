#pragma once
// A signal's drivers and loads through the elaborated design: yosys's
// netlist of it flattened (`proc; flatten; opt_clean; write_json`), in
// which every instance's nets are the design's own, a bit the same bit
// wherever a port carries it. For each instance of the signal's module,
// the signal's net there (found by where it is declared, as yosys's src
// keeps it); then the cells whose outputs are its bits (its drivers: an
// always block's flip-flop, an assign's operator, wherever in the design
// it is), the cells that read them, the design's own ports among them, and
// the other named nets that are some of the same bits (wired to it through
// ports and assigns: `u_cnt.q` is `n`). Knows nothing of how it is shown.
#include <string>
#include <vector>

#include "common.hpp"
#include "netlist.hpp"

namespace blit {

struct HdlNetRow {
    enum Kind : u8 { kDrives, kWired, kReads };
    Kind kind = kDrives;
    std::string instance;  // where in the design: "top.u_cnt" (the top's own: "top")
    std::string what;      // a cell's type ("$dff", "$add"), "input"/"output" for the design's ports, a wired net's name there
    std::string bits;      // where it is only some of the signal's bits: "[0]", "[3:2]" (else empty)
    std::string file;      // its place in the source, as yosys's src says it
    u32 line = 0, col = 0;
    bool own = false;      // a cell in the signal's own instance (its module's own lines say as much)
};

// The rows for `name` declared at decl_file:decl_line:decl_col (any column
// if 0), in the netlist's top (the flattened design: one module); `why`
// if none of its nets is that signal. Each place once, drivers first.
bool hdl_net_rows(const Netlist& nl, const std::string& name, const std::string& decl_file, u32 decl_line, u32 decl_col, std::vector<HdlNetRow>* out,
                  std::string* why);

}  // namespace blit
