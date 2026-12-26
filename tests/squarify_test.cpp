// The squarified treemap (src/base/squarify.hpp): every size given a box
// whose area is its share, the boxes filling the whole without overlapping,
// the largest first, and nothing for sizes of 0 or no room.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "squarify.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string boxes(const std::vector<SquareBox>& v) {
    std::string out;
    char b[96];
    for (const SquareBox& s : v) {
        std::snprintf(b, sizeof b, "%zu:%.2f,%.2f %.2fx%.2f|", s.item, s.x, s.y, s.w, s.h);
        out += b;
    }
    return out;
}

int main() {
    // (The paper's own example: 6 6 4 3 2 2 1 in a 6 x 4 box.)
    const std::vector<double> paper = {6, 6, 4, 3, 2, 2, 1};
    const std::vector<SquareBox> p = squarify(paper, 0, 0, 6, 4);
    check("the paper's example", boxes(p), "0:0.00,0.00 3.00x2.00|1:0.00,2.00 3.00x2.00|2:3.00,0.00 1.71x2.33|3:4.71,0.00 1.29x2.33|"
                                         "4:3.00,2.33 1.20x1.67|5:4.20,2.33 1.20x1.67|6:5.40,2.33 0.60x1.67|");
    // Each area its share; none outside; none overlapping.
    const std::vector<double> sizes = {500, 120, 120, 80, 64, 40, 9, 3, 1};
    const std::vector<SquareBox> b = squarify(sizes, 10, 20, 300, 200);
    double total = 0;
    for (const double s : sizes) total += s;
    bool areas = b.size() == sizes.size(), inside = true, apart = true;
    for (const SquareBox& s : b) {
        if (std::fabs(s.w * s.h - sizes[s.item] / total * 300 * 200) > 0.5) areas = false;
        if (s.x < 10 - 0.01f || s.y < 20 - 0.01f || s.x + s.w > 310 + 0.01f || s.y + s.h > 220 + 0.01f) inside = false;
    }
    for (size_t i = 0; i < b.size(); ++i)
        for (size_t k = i + 1; k < b.size(); ++k) {
            const float ox = std::min(b[i].x + b[i].w, b[k].x + b[k].w) - std::max(b[i].x, b[k].x);
            const float oy = std::min(b[i].y + b[i].h, b[k].y + b[k].h) - std::max(b[i].y, b[k].y);
            if (ox > 0.01f && oy > 0.01f) apart = false;
        }
    check("areas are shares", areas ? "yes" : "no", "yes");
    check("all inside", inside ? "yes" : "no", "yes");
    check("none overlap", apart ? "yes" : "no", "yes");
    check("largest first", std::to_string(b.front().item), "0");
    // Equal sizes keep their order; sizes of 0 (and below) get no box.
    const std::vector<double> ties = {0, 5, 5, -1, 5};
    std::string order;
    for (const SquareBox& s : squarify(ties, 0, 0, 30, 10)) order += std::to_string(s.item);
    check("ties in order, none for 0", order, "124");
    check("no room", boxes(squarify(sizes, 0, 0, 0.5f, 100)), "");
    check("nothing", boxes(squarify(std::vector<double>{}, 0, 0, 10, 10)), "");
    check("one: the whole", boxes(squarify(std::vector<double>{7}, 1, 2, 30, 40)), "0:1.00,2.00 30.00x40.00|");
    // Within each other: a tree of 0 (1 and 2), 1 (3 and 4), 2 (a leaf), each box's inside its own.
    std::string nested;
    SquareNest nest;
    nest.pad = 2, nest.top = 10;
    nest.sizes = [](u32 node, int) { return node == 0 ? std::vector<double>{3, 1} : std::vector<double>{1, 1}; };
    nest.take = [&](u32 node, const SquareBox& s, int level) {
        const u32 n = node == 0 ? static_cast<u32>(s.item) + 1 : static_cast<u32>(s.item) + 3;
        char line[96];
        std::snprintf(line, sizeof line, "%u of %u, level %d: %.0f,%.0f %.0fx%.0f|", n, node, level, s.x, s.y, s.w, s.h);
        nested += line;
        return n == 1 ? n : SquareNest::kLeaf;
    };
    const auto laid = [&](int depth, float w, float h) {
        nested.clear(), nest.depth = depth;
        squarify_nested(nest, 0, 0, 0, w, h);
        return nested;
    };
    check("two levels: the second inside the first's box", laid(2, 200, 100), "1 of 0, level 1: 0,0 150x100|3 of 1, level 2: 2,10 73x88|4 of 1, level 2: 75,10 73x88|2 of 0, level 1: 150,0 50x100|");
    check("one level", laid(1, 200, 100), "1 of 0, level 1: 0,0 150x100|2 of 0, level 1: 150,0 50x100|");
    check("no room for what is in it", laid(2, 200, 20), "1 of 0, level 1: 0,0 150x20|2 of 0, level 1: 150,0 50x20|");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("squarify: all passed\n");
    return failed ? 1 : 0;
}
