#pragma once
// A captured frame's command buffers as a graph (gpugraph.hpp): what was
// recorded in them, and what the program said must come after what, by its
// barriers, events, semaphores and fences. What no arrow joins, the GPU may
// do at the same time, or in either order.
#include <string>

#include "gfxframe.hpp"
#include "gpugraph.hpp"

namespace blit {

// False, with why, where the API keeps no command buffers (OpenGL,
// Direct3D 11: the driver orders the work itself), or the capture's calls
// cannot be read. Nodes' events are GfxFrame::events'.
bool gfx_command_graph(const GfxFrame& f, GpuGraph* out, std::string* why);

}  // namespace blit
