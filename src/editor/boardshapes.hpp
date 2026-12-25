#pragma once
// The outlines of a board's arcs and circles, and how far a drawing of them
// goes: what reading a design needs of boardsketch.hpp, apart from what
// draws it.
#include <algorithm>
#include <cmath>

#include "boardsketch.hpp"

namespace blit {

constexpr float kSketchTurn = 6.28318530718f;

struct SketchBounds {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    bool any() const { return x0 <= x1; }
    void add(RasterPoint p, float r = 0) {
        x0 = std::min(x0, p.x - r), y0 = std::min(y0, p.y - r);
        x1 = std::max(x1, p.x + r), y1 = std::max(y1, p.y + r);
    }
    void add(const SketchShape& s) {
        for (const RasterPoint& p : s.pts) add(p, s.width / 2);
        if (s.text.empty() || s.pts.empty()) return;
        // (About as wide as it will be: which way it runs is by its angle and side.)
        const float len = s.size * 0.62f * static_cast<float>(s.text.size()), from = s.align == 0 ? 0 : s.align == 1 ? -len / 2 : -len;
        const float a = s.angle * kSketchTurn / 360, dx = std::cos(a), dy = -std::sin(a);
        add({s.pts[0].x + dx * from, s.pts[0].y + dy * from}, s.size / 2);
        add({s.pts[0].x + dx * (from + len), s.pts[0].y + dy * (from + len)}, s.size / 2);
    }
    float area() const { return (x1 - x0) * (y1 - y0); }
    bool holds(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};

}  // namespace blit
