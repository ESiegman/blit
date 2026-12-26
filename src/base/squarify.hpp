#pragma once
// The squarified treemap (Bruls, Huizing and van Wijk): sizes laid out as
// boxes filling a w x h box, each box's area its share of the whole, rows
// laid along the shorter side and kept as near square as they can be. The
// size view's treemap (sizemap.cpp), the disk use's (diskuse.cpp) and the
// FPGA modules' (moduleuse.cpp) are made of it.
#include <cstddef>
#include <functional>
#include <span>
#include <vector>

#include "common.hpp"

namespace blit {

struct SquareBox {
    size_t item = 0;  // (its place in the sizes given)
    float x = 0, y = 0, w = 0, h = 0;
};

// The boxes of the sizes that are more than 0, largest first (equal ones in
// the order given), in the box at x, y, w wide and h high. None where it
// has no room.
std::vector<SquareBox> squarify(std::span<const double> sizes, float x, float y, float w, float h);

// Treemaps within each other's boxes, `depth` levels of them: a tree's node
// laid out, then each of its boxes' nodes inside that box, `pad` in from its
// sides and `top` from its top (room for its name), where what is left is
// more than least_w by least_h.
struct SquareNest {
    static constexpr u32 kLeaf = ~0u;
    int depth = 1;
    float pad = 0, top = 0;
    float least_w = 8, least_h = 8;
    std::function<std::vector<double>(u32 node, int level)> sizes;       // what is in it (none: nothing laid out)
    std::function<u32(u32 node, const SquareBox& box, int level)> take;  // a box of it; the node to lay out within, or kLeaf
};
void squarify_nested(const SquareNest& nest, u32 node, float x, float y, float w, float h, int level = 1);

}  // namespace blit
