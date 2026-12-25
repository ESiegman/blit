#include "boardshapes.hpp"

namespace blit {

void sketch_arc(std::vector<RasterPoint>* out, RasterPoint a, RasterPoint m, RasterPoint b) {
    const double ax = static_cast<double>(a.x), ay = static_cast<double>(a.y), mx = static_cast<double>(m.x), my = static_cast<double>(m.y), bx = static_cast<double>(b.x), by = static_cast<double>(b.y);
    const double d = 2 * (ax * (my - by) + mx * (by - ay) + bx * (ay - my));
    out->push_back(a);
    if (std::abs(d) > 1e-9) {
        const double cx = ((ax * ax + ay * ay) * (my - by) + (mx * mx + my * my) * (by - ay) + (bx * bx + by * by) * (ay - my)) / d;
        const double cy = ((ax * ax + ay * ay) * (bx - mx) + (mx * mx + my * my) * (ax - bx) + (bx * bx + by * by) * (mx - ax)) / d;
        const double r = std::hypot(ax - cx, ay - cy), turn = static_cast<double>(kSketchTurn);
        const double from = std::atan2(ay - cy, ax - cx);
        auto on = [&](double v) {  // (from `from`, the way that passes m)
            v -= from;
            while (v < 0) v += turn;
            return v;
        };
        double via = on(std::atan2(my - cy, mx - cx)), to = on(std::atan2(by - cy, bx - cx));
        if (via > to) to -= turn;
        const int n = std::clamp(static_cast<int>(std::abs(to) / 0.2), 2, 64);
        for (int i = 1; i < n; ++i) {
            const double t = from + to * i / n;
            out->push_back({static_cast<float>(cx + r * std::cos(t)), static_cast<float>(cy + r * std::sin(t))});
        }
    }
    out->push_back(b);
}

std::vector<RasterPoint> sketch_circle(RasterPoint c, float r) {
    std::vector<RasterPoint> out;
    constexpr int kPoints = 28;
    for (int i = 0; i <= kPoints; ++i) {
        const float t = kSketchTurn * static_cast<float>(i % kPoints) / kPoints;
        out.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)});
    }
    return out;
}

void sketch_bounds(BoardSketch* s) {
    SketchBounds b;
    for (const SketchShape& sh : s->shapes) b.add(sh);
    if (!b.any()) b = {0, 0, 1, 1};
    s->x0 = b.x0, s->y0 = b.y0, s->x1 = b.x1, s->y1 = b.y1;
}

}  // namespace blit
