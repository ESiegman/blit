#pragma once
// The squarified treemap (Bruls, Huizing and van Wijk): sizes laid out as
// boxes filling a w x h box, each box's area its share of the whole, rows
// laid along the shorter side and kept as near square as they can be. The
// size view's treemap (sizemap.cpp) and the disk use's (diskuse.cpp) are
// both made of it.
#include <cstddef>
#include <span>
#include <vector>

namespace blit {

struct SquareBox {
    size_t item = 0;  // (its place in the sizes given)
    float x = 0, y = 0, w = 0, h = 0;
};

// The boxes of the sizes that are more than 0, largest first (equal ones in
// the order given), in the box at x, y, w wide and h high. None where it
// has no room.
std::vector<SquareBox> squarify(std::span<const double> sizes, float x, float y, float w, float h);

}  // namespace blit
