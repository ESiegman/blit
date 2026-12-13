// A Vivado block design (IP Integrator's .bd, JSON since Vivado 2017) read
// as a page: its blocks and the connections between them drawn as a
// flowchart (Mermaid's, which the Markdown preview draws), the blocks' IP
// and versions, the address map each master sees, and the nets that go to
// many pins (clocks, resets) listed rather than drawn.
#pragma once

#include <string>
#include <string_view>

namespace blit {

// The page, as Markdown; empty (and why) when it is not a block design.
std::string bd_markdown(std::string_view json_text, std::string* why);

}  // namespace blit
