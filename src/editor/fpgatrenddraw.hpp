#pragma once
// An FPGA design's trend by commit (fpgahistory.hpp) as a picture: a graph
// a number (LUTs, slack, a clock), one under another over the same
// commits, the worst step of each marked with its change and commit.
#include "fpgahistory.hpp"
#include "treemapdraw.hpp"

namespace blit {

// The last `most` points are drawn, `w` points wide.
Drawing fpga_trend_draw(const FpgaTrend& t, const PictureStyle& s, float w = 960, size_t most = 60);

}  // namespace blit
