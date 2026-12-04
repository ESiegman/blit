#pragma once
// An ILA (Vivado's Integrated Logic Analyzer) as the ILA tab shows it:
// its state as Vivado's Tcl session tells it (ila_state_tcl's answer), a
// probe's trigger condition in Vivado's own form (TRIGGER_COMPARE_VALUE:
// "eq8'h40", "neq4'b1x0x", "eq1'bR") and as the tab shows and edits it.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct IlaProbe {
    std::string name;
    u32 width = 0;
    std::string compare;  // TRIGGER_COMPARE_VALUE, as Vivado has it ("": a probe for data only, not for the trigger)
    std::string radix;    // DISPLAY_RADIX
};

struct IlaState {
    std::string part, device, ila, status, ltx;
    u32 depth = 0, windows = 1, position = 0;
    std::vector<IlaProbe> probes;
};

// The Tcl that connects (hw_server, the first target, its first FPGA, the
// probes file when one is given) and answers the state; the state read.
std::string ila_state_tcl(std::string_view ltx, bool connect);
bool ila_read_state(std::string_view text, IlaState* out, std::string* why);

// The operators the tab offers, in its order: ==, !=, <, <=, >, >=,
// rising, falling, either edge (those three for a one-bit probe), any.
enum class IlaOp : u8 { kEq, kNeq, kLt, kLtEq, kGt, kGtEq, kRising, kFalling, kEither, kAny };
struct IlaCompare {
    IlaOp op = IlaOp::kAny;
    u32 width = 1;
    char radix = 'h';   // b, h or u
    std::string value;  // digits in the radix (b and h: x for a bit, or four, that is any)
};
IlaCompare ila_compare_parse(std::string_view vivado, u32 width);
std::string ila_compare_text(const IlaCompare& c);   // Vivado's form
std::string ila_compare_shown(const IlaCompare& c);  // "== 40 (hex)", "rising", "any"
// The next operator (or the one before), as Left and Right step: the edges only for one bit.
IlaOp ila_op_step(IlaOp op, u32 width, int by);
// A value typed for a probe: "40", "0x40", "8'h40", "0b1x0x", "12" (unsigned): into c, or why not.
bool ila_value_typed(std::string_view typed, IlaCompare* c, std::string* why);

}  // namespace blit
