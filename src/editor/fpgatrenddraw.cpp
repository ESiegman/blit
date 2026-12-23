// The trend by commit drawn (fpgatrenddraw.hpp).
#include "fpgatrenddraw.hpp"

#include <algorithm>
#include <cmath>

namespace blit {

Drawing fpga_trend_draw(const FpgaTrend& t, const PictureStyle& s, float w, size_t most) {
    const DiagramFont& font = *s.font;
    const DiagramPalette& pal = s.palette;
    const float size = s.size, small = size * 0.82f;
    const size_t first = t.points.size() > most ? t.points.size() - most : 0, shown = t.points.size() - first;
    Drawing dr;
    dr.w = w;
    std::string head = t.task + ": " + std::to_string(shown) + (shown == 1 ? " build by commit" : " builds by commit");
    if (first) head += ", the last of " + std::to_string(t.points.size());
    dr.text(text_to_fit(head, size, w - 8, true, font), 4, size * 1.4f, size, pal.of(kMdText), font, 0, true);

    // (The scale's numbers at the left, a last value's room at the right.)
    float left = 0;
    for (const TrendMetric& m : t.metrics)
        for (size_t p = first; p < t.points.size(); ++p)
            if (const double v = t.points[p].value[static_cast<size_t>(&m - t.metrics.data())]; !std::isnan(v)) left = std::max(left, font.width(trend_value(m, v), small));
    left += size * 1.6f;
    const float right = w - size * 1.5f, most_tall = size * 5.2f;
    const float step = shown > 1 ? (right - left - size) / static_cast<float>(shown - 1) : 0;
    auto x_of = [&](size_t p) { return shown > 1 ? left + size * 0.5f + step * static_cast<float>(p - first) : (left + right) / 2; };

    float y = size * 2.6f;
    for (size_t m = 0; m < t.metrics.size(); ++m) {
        const TrendMetric& metric = t.metrics[m];
        double lo = 0, hi = 0;
        size_t last = t.points.size();
        for (size_t p = first; p < t.points.size(); ++p) {
            const double v = t.points[p].value[m];
            if (std::isnan(v)) continue;
            if (last == t.points.size()) lo = hi = v;
            lo = std::min(lo, v), hi = std::max(hi, v), last = p;
        }
        if (last == t.points.size()) continue;  // (no value in what is shown)
        const TrendStep* worst = nullptr;
        for (const TrendStep& x : t.worse)
            if (x.metric == m && x.point >= first) worst = &x;
        const float tall = hi > lo ? most_tall : size;  // (one that never changed: a line is enough)
        const float base = y + size * 1.9f + tall;
        auto y_of = [&](double v) { return hi > lo ? base - tall * static_cast<float>((v - lo) / (hi - lo)) : base - tall / 2; };

        // Its name and what it is now, and at the right what made it worse.
        dr.text(metric.name, 4, y + size, size * 0.95f, pal.of(kMdText), font, 0, true);
        const float name_w = font.width(metric.name, size * 0.95f, true);
        dr.text(trend_value(metric, t.points[last].value[m]) + " now", 4 + name_w + size * 0.8f, y + size, small, pal.of(kMdMuted), font);
        if (worst) {
            const std::string& c = t.points[worst->point].commit;
            dr.text(trend_change(metric, worst->before, worst->now) + (c.empty() ? " not committed yet" : " at " + c.substr(0, 8)), right, y + size, small, pal.of(kMdError), font, 2, true);
        }
        // The scale: its ends, as lines across.
        for (const double v : {lo, hi}) {
            RasterPath line;
            line.move_to(left, y_of(v)), line.line_to(right, y_of(v));
            dr.shape(std::move(line), {}, pal.tone(kMdMuted, 0.4f), 1);
            dr.text(trend_value(metric, v), left - size * 0.7f, y_of(v) + small * 0.35f, small, pal.of(kMdMuted), font, 2);
            if (hi <= lo) break;
        }
        // Each point joined to those before it by history.
        for (size_t p = first; p < t.points.size(); ++p) {
            const TrendPoint& x = t.points[p];
            if (std::isnan(x.value[m])) continue;
            for (const u32 b : x.before) {
                if (b < first || std::isnan(t.points[b].value[m])) continue;
                const bool bad = worst && worst->point == p && worst->from == b;
                RasterPath line;
                line.move_to(x_of(b), y_of(t.points[b].value[m])), line.line_to(x_of(p), y_of(x.value[m]));
                dr.shape(std::move(line), {}, pal.of(bad ? kMdError : kMdAccent), bad ? 2.5f : 1.75f, x.commit.empty() ? std::vector<float>{4, 3} : std::vector<float>{}, RasterStroke::kRound);
            }
        }
        for (size_t p = first; p < t.points.size(); ++p) {
            const TrendPoint& x = t.points[p];
            if (std::isnan(x.value[m])) continue;
            const bool bad = worst && worst->point == p;
            const float r = bad ? 5.f : step > 0 && step < 14 ? 2.5f : 3.5f;
            RasterPath dot;
            dot.ellipse(x_of(p), y_of(x.value[m]), r, r);
            const DiagramColour c = pal.of(bad ? kMdError : kMdAccent);
            // (What is not committed yet: a ring.)
            dr.shape(std::move(dot), x.commit.empty() ? pal.tone(kMdText, 0) : c, x.commit.empty() ? c : pal.tone(kMdText, 0), 1.5f);
        }
        y = base + size * 2.1f;
    }
    // The commits, as many as fit.
    const float hash_w = font.width("00000000", small) + size;
    const size_t every = step > 0 ? static_cast<size_t>(std::max(1.f, std::ceil(hash_w / step))) : 1;
    float rightmost = w;
    for (size_t p = t.points.size(); p-- > first;) {
        if ((t.points.size() - 1 - p) % every) continue;
        const std::string& c = t.points[p].commit;
        const std::string label = c.empty() ? std::string("now") : c.substr(0, 8);
        const float half = font.width(label, small) / 2;
        const float at = std::clamp(x_of(p), half + 4, w - half - 4);
        if (at + half > rightmost) continue;
        rightmost = at - half - size * 0.5f;
        dr.text(label, at, y + size * 0.4f, small, pal.of(kMdMuted), font, 1);
    }
    dr.h = y + size * 1.2f;
    return dr;
}

}  // namespace blit
