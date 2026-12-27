#pragma once
// The FPGA boards New Project knows (fpgaboards.hpp's) as pinout
// cards: the FPGA's pin at each switch, LED, button and Pmod pin.
#include <vector>

#include "pinouts.hpp"

namespace blit {

struct FpgaBoard;

PinoutCard pinout_of(const FpgaBoard& b);
std::vector<PinoutCard> fpga_pinouts();  // every one

}  // namespace blit
