// A Vivado block design (IP Integrator's .bd, JSON since Vivado 2017) read
// as a diagram tab's page (diagrampage.hpp): its blocks and the
// connections between them drawn as a flowchart, each block's IP and
// version said when it is chosen; and as its tables, the blocks, the
// address map each master sees, and the nets that go to many pins
// (clocks, resets) listed rather than drawn.
#pragma once

#include <string>
#include <string_view>

#include "diagrampage.hpp"

namespace blit {

// The page; no diagrams (and why) when it is not a block design.
DiagramPage bd_page(std::string_view json_text, std::string* why);

}  // namespace blit
