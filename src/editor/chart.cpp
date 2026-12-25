// Charts (chart.hpp): the axes' ranges from the data (or as given), even
// ticks, the plot's box after the room its labels, title and legend take,
// then grid, rules, series and the axes' words, as a drawing.
#include "chart.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

namespace blit {

namespace {

constexpr int kTicksMost = 8;
constexpr float kLineWidth = 2.0f;     // (a series' line, points)
constexpr float kMarkRadius = 3.6f;    // (a marker's: big enough to see and to point at)
constexpr float kRing = 1.6f;          // (the ring of the background round a marker, where it crosses a line or another)
constexpr float kBarMost = 24.0f;      // (a bar is no thicker than this: the rest of its band is air)
constexpr float kBarEnd = 3.0f;        // (a bar's rounded data end; its baseline end square)
constexpr size_t kMarksMost = 200'000;  // (marks kept for the pointer, at most)

bool usable(double v, bool log) { return std::isfinite(v) && (!log || v > 0); }

double snap(double v, double step) {
    const double r = std::round(v / step) * step;
    return std::fabs(r) < step * 1e-9 ? 0 : r;
}

// Decimals that tell ticks `step` apart.
int decimals(double step) {
    if (step >= 1) return 0;
    return std::clamp(static_cast<int>(std::ceil(-std::log10(step) - 1e-9)), 0, 12);
}

std::string fixed(double v, int places) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

// Clipped to the box: a segment's part inside it (Liang and Barsky), false if none.
bool clip(float x0, float y0, float x1, float y1, float bx, float by, float bw, float bh, float* out) {
    float t0 = 0, t1 = 1;
    const float dx = x1 - x0, dy = y1 - y0;
    const float p[4] = {-dx, dx, -dy, dy}, q[4] = {x0 - bx, bx + bw - x0, y0 - by, by + bh - y0};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0) {
            if (q[i] < 0) return false;
            continue;
        }
        const float t = q[i] / p[i];
        if (p[i] < 0) t0 = std::max(t0, t);
        else t1 = std::min(t1, t);
        if (t0 > t1) return false;
    }
    out[0] = x0 + t0 * dx, out[1] = y0 + t0 * dy, out[2] = x0 + t1 * dx, out[3] = y0 + t1 * dy;
    return true;
}

// The range an axis shows: as given, else the data's, widened a little
// (or to the next ticks), and never empty.
void range(const ChartAxis& a, double lo, double hi, bool from_zero, double* out_lo, double* out_hi) {
    if (!(lo <= hi)) lo = a.log ? 1 : 0, hi = a.log ? 10 : 1;
    if (a.log) {
        double l = std::isfinite(a.lo) && a.lo > 0 ? a.lo : std::pow(10.0, std::floor(std::log10(lo)));
        double h = std::isfinite(a.hi) && a.hi > 0 ? a.hi : std::pow(10.0, std::ceil(std::log10(hi)));
        if (h <= l) h = l * 10;
        *out_lo = l, *out_hi = h;
        return;
    }
    if (from_zero) lo = std::min(lo, 0.0), hi = std::max(hi, 0.0);
    if (hi == lo) {
        const double d = lo == 0 ? 1 : std::fabs(lo) * 0.1;
        lo -= d, hi += d;
    }
    double l = lo, h = hi;
    if (!std::isfinite(a.lo) || !std::isfinite(a.hi)) {
        const std::vector<double> t = chart_ticks(lo, hi, false, kTicksMost);
        const double step = t.size() > 1 ? t[1] - t[0] : (hi - lo);
        if (!std::isfinite(a.lo)) l = from_zero && lo == 0 ? 0 : std::floor(lo / step - 1e-9) * step;
        if (!std::isfinite(a.hi)) h = from_zero && hi == 0 ? 0 : std::ceil(hi / step + 1e-9) * step;
    }
    if (std::isfinite(a.lo)) l = a.lo;
    if (std::isfinite(a.hi)) h = a.hi;
    if (h <= l) h = l + 1;
    *out_lo = l, *out_hi = h;
}

}  // namespace

float ChartFrame::to_x(double v) const {
    const double t = xlog ? (std::log10(v) - std::log10(x0)) / (std::log10(x1) - std::log10(x0)) : (v - x0) / (x1 - x0);
    return px + static_cast<float>(t) * pw;
}

float ChartFrame::to_y(double v) const {
    const double t = ylog ? (std::log10(v) - std::log10(y0)) / (std::log10(y1) - std::log10(y0)) : (v - y0) / (y1 - y0);
    return py + ph - static_cast<float>(t) * ph;
}

double ChartFrame::from_x(float p) const {
    const double t = (p - px) / pw;
    return xlog ? std::pow(10.0, std::log10(x0) + t * (std::log10(x1) - std::log10(x0))) : x0 + t * (x1 - x0);
}

double ChartFrame::from_y(float p) const {
    const double t = (py + ph - p) / ph;
    return ylog ? std::pow(10.0, std::log10(y0) + t * (std::log10(y1) - std::log10(y0))) : y0 + t * (y1 - y0);
}

i64 ChartFrame::nearest(float x, float y, float reach) const {
    i64 best = -1;
    float bd = reach * reach;
    for (size_t i = 0; i < marks.size(); ++i) {
        const float dx = marks[i].x - x, dy = marks[i].y - y, d = dx * dx + dy * dy;
        if (d <= bd) bd = d, best = static_cast<i64>(i);
    }
    return best;
}

std::string chart_number(double v) {
    if (!std::isfinite(v)) return std::isnan(v) ? "NaN" : v > 0 ? "inf" : "-inf";
    const double a = std::fabs(v);
    char b[64];
    if (a == 0) return "0";
    if (a >= 9999.5) {  // (what four digits round up to 1e+04 too)
        static const char* const kUnit[] = {"k", "M", "G", "T", "P", "E"};
        int u = -1;
        double s = a;
        while (s >= 999.5 && u < 5) s /= 1000, ++u;  // (what three digits round up to 1000: the next unit's 1)
        if (s >= 999.5) std::snprintf(b, sizeof b, "%.3g", v);  // (past them all)
        else std::snprintf(b, sizeof b, "%.3g%s", v < 0 ? -s : s, kUnit[u]);
        return b;
    }
    if (a < 1e-3) {
        std::snprintf(b, sizeof b, "%.2g", v);
        return b;
    }
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

namespace {

// A tick's word, with as many digits as tell it from the next one, `step`
// away: from 10,000 on in thousands, millions..., unless that takes more
// than two decimals (then in a smaller unit, or none).
std::string tick_word(double v, double step) {
    static const char* const kUnit[] = {"", "k", "M", "G", "T", "P", "E"};
    const double a = std::fabs(v);
    char b[64];
    if (a >= 1e21 || step < 1e-12) {
        const int digits = a > step ? static_cast<int>(std::ceil(std::log10(a / step) - 1e-9)) + 1 : 1;
        std::snprintf(b, sizeof b, "%.*g", std::clamp(digits, 1, 17), v);
        return b;
    }
    int u = 0;
    double by = 1;
    if (a >= 1e4)
        while (u < 6 && a >= by * 1000 * (1 - 1e-12) && decimals(step / (by * 1000)) <= 2) by *= 1000, ++u;
    std::string s = fixed(v / by, decimals(step / by));
    if (u && s.find('.') != std::string::npos) {  // ("1M" beside "1.5M")
        s.erase(s.find_last_not_of('0') + 1);
        if (s.back() == '.') s.pop_back();
    }
    return s + kUnit[u];
}

}  // namespace

std::vector<double> chart_ticks(double lo, double hi, bool log, int most, std::vector<std::string>* labels) {
    std::vector<double> out;
    if (labels) labels->clear();
    if (!(lo < hi) || !std::isfinite(lo) || !std::isfinite(hi) || most < 1) return out;
    if (log) {
        if (lo <= 0) return out;
        const int d0 = static_cast<int>(std::ceil(std::log10(lo) - 1e-9)), d1 = static_cast<int>(std::floor(std::log10(hi) + 1e-9));
        const int every = std::max(1, (d1 - d0 + most) / most);
        for (int d = d0; d <= d1; d += every) {
            out.push_back(std::pow(10.0, d));
            if (labels) labels->push_back(d >= -3 && d < 19 ? chart_number(out.back()) : "1e" + std::to_string(d));
        }
        return out;
    }
    const double raw = (hi - lo) / most;
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    double step = mag;
    for (const double k : {1.0, 2.0, 5.0, 10.0})
        if (k * mag >= raw - 1e-12 * mag) {
            step = k * mag;
            break;
        }
    const double first = std::ceil(lo / step - 1e-9) * step;
    const bool big = std::max(std::fabs(lo), std::fabs(hi)) >= 1e4;
    for (double v = first; v <= hi + step * 1e-9 && out.size() < 1000; v += step) {
        const double t = snap(v, step);
        out.push_back(t);
        if (labels) labels->push_back(big || step < 1e-12 ? tick_word(t, step) : fixed(t, decimals(step)));
    }
    return out;
}

bool chart_layout(const Chart& c, const DiagramStyle& style, float w, float h, Drawing* out, ChartFrame* frame, std::string* err) {
    const DiagramFont& font = *style.font;
    const DiagramPalette& pal = style.palette;
    const float s = style.size, small = s * 0.9f, line = font.line(s);
    *out = Drawing{};
    out->w = w, out->h = h;
    ChartFrame& f = *frame;
    f = ChartFrame{};
    f.xlog = c.x.log, f.ylog = c.y.log;

    // The data's extent.
    const bool cats = !c.x.names.empty();
    double xlo = INFINITY, xhi = -INFINITY, ylo = INFINITY, yhi = -INFINITY;
    bool bars = false, area = false;
    for (const ChartSeries& se : c.series) {
        bars = bars || se.kind == ChartSeries::kBars;
        area = area || se.kind == ChartSeries::kArea;
        for (size_t i = 0; i < se.x.size() && i < se.y.size(); ++i) {
            if (!usable(se.x[i], c.x.log) || !usable(se.y[i], c.y.log)) continue;
            xlo = std::min(xlo, se.x[i]), xhi = std::max(xhi, se.x[i]);
            ylo = std::min(ylo, se.y[i]), yhi = std::max(yhi, se.y[i]);
        }
    }
    if (!(xlo <= xhi)) return *err = "nothing to plot: no numbers", false;
    if (cats) {
        f.x0 = -0.5, f.x1 = static_cast<double>(c.x.names.size()) - 0.5;
    } else {
        range(c.x, xlo, xhi, false, &f.x0, &f.x1);
    }
    range(c.y, ylo, yhi, (bars || area) && !c.y.log, &f.y0, &f.y1);

    std::vector<std::string> xl, yl;
    std::vector<double> xt, yt = chart_ticks(f.y0, f.y1, c.y.log, kTicksMost, &yl);
    if (cats) {
        for (size_t i = 0; i < c.x.names.size(); ++i) xt.push_back(static_cast<double>(i)), xl.push_back(c.x.names[i]);
    } else {
        xt = chart_ticks(f.x0, f.x1, c.x.log, kTicksMost, &xl);
    }

    // The series' colours and names.
    const std::vector<u8> inks = diagram_series(pal);
    std::vector<DiagramColour> colour(c.series.size());
    for (size_t i = 0; i < c.series.size(); ++i) colour[i] = pal.of(c.series[i].ink != kChartNextInk ? c.series[i].ink : inks.empty() ? static_cast<u8>(kMdAccent) : inks[i % inks.size()]);
    const bool legend = c.series.size() > 1 || (c.series.size() == 1 && !c.series[0].name.empty() && c.y.title.empty());

    // Room: the title, a row with the y axis' title and the legend, the
    // y labels' width at the left, the x labels and title below.
    const float pad = s * 0.6f;
    float top = pad + (c.title.empty() ? 0 : line * 1.3f) + (legend || !c.y.title.empty() ? line * 1.2f : line * 0.4f);
    float yw = 0;
    for (const std::string& t : yl) yw = std::max(yw, font.width(t, small));
    const float left = pad + yw + s * 0.6f;
    float right = pad + s * 0.5f;
    if (!xl.empty()) right = std::max(right, pad + font.width(xl.back(), small) / 2);
    for (const ChartRule& r : c.rules)
        if (!r.name.empty()) right = std::max(right, pad);
    const float bottom = pad + line * 1.1f + (c.x.title.empty() ? 0 : line * 1.1f);
    f.px = left, f.py = top, f.pw = w - left - right, f.ph = h - top - bottom;
    if (f.pw < s * 4 || f.ph < s * 3) return *err = "too small to plot in", false;

    // (Recessive: hairlines a step off the background, across only; the
    // baseline a little stronger; the data the one thing that is loud.)
    const DiagramColour grid = pal.tone(kMdMuted, 0.13f), axis = pal.tone(kMdMuted, 0.42f), muted = pal.of(kMdMuted), text = pal.of(kMdText);
    // The grid, and the ticks' words.
    {
        RasterPath g;
        for (size_t i = 0; i < yt.size(); ++i) {
            const float y = f.to_y(yt[i]);
            if (y < f.py - 0.5f || y > f.py + f.ph + 0.5f) continue;
            g.move_to(f.px, y), g.line_to(f.px + f.pw, y);
            out->text(yl[i], f.px - s * 0.4f, y + small * 0.35f, small, muted, font, 2);
        }
        // (the x axis' words: thinned so they do not run into each other)
        float last_end = -INFINITY;
        for (size_t i = 0; i < xt.size(); ++i) {
            const float x = f.to_x(xt[i]);
            if (x < f.px - 0.5f || x > f.px + f.pw + 0.5f) continue;
            const float tw = font.width(xl[i], small);
            if (x - tw / 2 < last_end + s * 0.8f) continue;
            out->text(xl[i], x, f.py + f.ph + line * 0.95f, small, muted, font, 1);
            last_end = x + tw / 2;
        }
        out->shape(std::move(g), {}, grid, 1);
        RasterPath box;
        box.move_to(f.px, f.py + f.ph), box.line_to(f.px + f.pw, f.py + f.ph);
        out->shape(std::move(box), {}, axis, 1);
    }

    // The rules, their names along them: a name that would cover one
    // already written moved along its line (or under it, at its end).
    std::vector<std::array<float, 4>> named;  // (x0, y0, x1, y1 of each written)
    auto clear_of = [&](float x0, float y0, float x1, float y1) {
        for (const auto& n : named)
            if (x0 < n[2] && x1 > n[0] && y0 < n[3] && y1 > n[1]) return false;
        return true;
    };
    for (const ChartRule& r : c.rules) {
        if (!usable(r.x0, c.x.log) || !usable(r.x1, c.x.log) || !usable(r.y0, c.y.log) || !usable(r.y1, c.y.log)) continue;
        float seg[4];
        if (!clip(f.to_x(r.x0), f.to_y(r.y0), f.to_x(r.x1), f.to_y(r.y1), f.px, f.py, f.pw, f.ph, seg)) continue;
        RasterPath p;
        p.move_to(seg[0], seg[1]), p.line_to(seg[2], seg[3]);
        const DiagramColour rc = pal.of(r.ink);
        out->shape(std::move(p), {}, rc, 1.2f, r.dashed ? std::vector<float>{4, 3} : std::vector<float>{});
        if (!r.name.empty()) {
            const float tw = font.width(r.name, small);
            const float t0 = std::clamp(r.label_at, 0.0f, 1.0f);
            const int align = t0 < 0.5f ? 0 : 2;
            // (Where it may go, in turn: along its line from label_at, over it
            // and then under it; the first clear of the names written.)
            float bx = 0, by = 0;
            bool placed = false;
            for (int k = 0; k < 12 && !placed; ++k) {
                const float t = std::clamp(align == 0 ? t0 + 0.07f * static_cast<float>(k / 2) : t0 - 0.1f * static_cast<float>(k / 2), 0.0f, 1.0f);
                const float lx = seg[0] + (seg[2] - seg[0]) * t, ly = seg[1] + (seg[3] - seg[1]) * t;
                const bool under = k % 2 == 1;
                if (align == 2) {
                    bx = std::min(lx, f.px + f.pw - 2) - tw;
                    by = std::clamp(under ? ly + small * 1.15f : ly - small * 0.4f, f.py + small, f.py + f.ph - 2);
                } else {
                    if (under) continue;  // (on its line: under it is the next line's)
                    bx = std::max(lx + 2, f.px + 2);
                    by = std::clamp(ly + small * 0.35f, f.py + small, f.py + f.ph - 2);
                }
                placed = clear_of(bx - small * 0.25f, by - small * 0.95f, bx + tw + small * 0.25f, by + small * 0.35f);
            }
            named.push_back({bx - small * 0.25f, by - small * 0.95f, bx + tw + small * 0.25f, by + small * 0.35f});
            if (align == 0) {  // (on its line, over a patch of the background: lines close together cross a name beside them)
                RasterPath bg;
                bg.rect(bx - small * 0.25f, by - small * 0.95f, tw + small * 0.5f, small * 1.3f, small * 0.2f);
                out->shape(std::move(bg), DiagramColour{pal.bg[0], pal.bg[1], pal.bg[2], 1});
            }
            out->text(r.name, bx, by, small, rc, font, 0);
        }
    }

    // The series.
    const size_t nbars = static_cast<size_t>(std::count_if(c.series.begin(), c.series.end(), [](const ChartSeries& se) { return se.kind == ChartSeries::kBars; }));
    size_t bar_k = 0;
    const float base_y = c.y.log ? f.py + f.ph : std::clamp(f.to_y(0), f.py, f.py + f.ph);
    for (size_t si = 0; si < c.series.size(); ++si) {
        if (style.stop.stop_requested()) return *err = "stopped", false;
        const ChartSeries& se = c.series[si];
        const DiagramColour col = colour[si];
        // Its points on the plot, in order (a line of many: the first, least,
        // most and last of each point's width across).
        struct P {
            float x, y;
            u32 i;
        };
        std::vector<P> pts;
        const size_t n = std::min(se.x.size(), se.y.size());
        bool rising = true;
        for (size_t i = 1; i < n && rising; ++i) rising = !(se.x[i] < se.x[i - 1]);
        const bool thin = (se.kind == ChartSeries::kLine || se.kind == ChartSeries::kArea || se.kind == ChartSeries::kStep) && rising && n > static_cast<size_t>(f.pw) * 4;
        // (thinned: each half point across keeps its first, lowest, highest and last)
        struct Bucket {
            i64 col = INT64_MIN;
            P first{}, lo{}, hi{}, last{};
        } bk;
        auto flush = [&] {
            if (bk.col == INT64_MIN) return;
            P four[4] = {bk.first, bk.lo, bk.hi, bk.last};
            std::sort(four, four + 4, [](const P& a, const P& b) { return a.i < b.i; });
            for (int k = 0; k < 4; ++k)
                if (k == 0 || four[k].i != four[k - 1].i) pts.push_back(four[k]);
        };
        for (size_t i = 0; i < n; ++i) {
            if (!usable(se.x[i], c.x.log) || !usable(se.y[i], c.y.log)) continue;
            const P p{f.to_x(se.x[i]), f.to_y(se.y[i]), static_cast<u32>(i)};
            if (!thin) {
                pts.push_back(p);
                continue;
            }
            const i64 half = static_cast<i64>(std::floor(p.x * 2));
            if (half != bk.col) {
                flush();
                bk.col = half, bk.first = bk.lo = bk.hi = bk.last = p;
                continue;
            }
            if (p.y > bk.lo.y) bk.lo = p;  // (y grows downwards: the lowest value is the largest y)
            if (p.y < bk.hi.y) bk.hi = p;
            bk.last = p;
        }
        if (thin) flush();
        if (pts.empty()) continue;
        auto mark = [&](float x, float y, u32 i) {
            if (f.marks.size() < kMarksMost && f.inside(x, y)) f.marks.push_back({static_cast<u32>(si), i, x, y});
        };
        if (se.kind == ChartSeries::kBars) {
            const double band = (cats ? 1.0 : (f.x1 - f.x0) / std::max<size_t>(n, 1)) * 0.8;
            const float slot = std::max(1.0f, static_cast<float>(band / std::max<size_t>(nbars, 1) * f.pw / (f.x1 - f.x0)));
            const float off = (static_cast<float>(bar_k) - static_cast<float>(nbars) / 2) * slot;
            const float bw = std::min(slot - std::min(2.0f, slot * 0.25f), kBarMost);  // (a gap of the background between bars side by side)
            RasterPath p;
            for (const P& q : pts) {
                const float x = q.x + off + (slot - bw) / 2;
                const float y0 = std::min(q.y, base_y), y1 = std::max(q.y, base_y);
                if (x + bw < f.px || x > f.px + f.pw) continue;
                const float bx = std::max(x, f.px), by = std::max(y0, f.py), w2 = std::min(bw, f.px + f.pw - bx), h2 = std::min(y1, f.py + f.ph) - by;
                if (w2 <= 0 || h2 <= 0) continue;
                // Rounded at its data end, square where it stands on the baseline.
                const float r = std::min({kBarEnd, w2 / 2, h2});
                p.rect(bx, by, w2, h2, r);
                if (h2 > r) p.rect(bx, q.y < base_y ? by + h2 / 2 : by, w2, h2 / 2);
                mark(x + bw / 2, q.y, q.i);
            }
            out->shape(std::move(p), col);
            ++bar_k;
            continue;
        }
        if (se.kind == ChartSeries::kMarkers) {
            RasterPath p, ring;
            const bool few = pts.size() <= 4000;  // (rings only where the dots are few enough to be told apart)
            for (const P& q : pts) {
                if (!f.inside(q.x, q.y)) continue;
                if (few) ring.ellipse(q.x, q.y, kMarkRadius + kRing, kMarkRadius + kRing);
                p.ellipse(q.x, q.y, kMarkRadius, kMarkRadius);
                mark(q.x, q.y, q.i);
            }
            if (few) out->shape(std::move(ring), DiagramColour{pal.bg[0], pal.bg[1], pal.bg[2], 1});
            out->shape(std::move(p), col);
            continue;
        }
        // A line (as steps), and an area under it.
        std::vector<RasterPoint> line_pts;
        for (size_t k = 0; k < pts.size(); ++k) {
            if (se.kind == ChartSeries::kStep && k > 0) line_pts.push_back({pts[k].x, pts[k - 1].y});
            line_pts.push_back({pts[k].x, pts[k].y});
            mark(pts[k].x, pts[k].y, pts[k].i);
        }
        if (se.kind == ChartSeries::kArea && line_pts.size() > 1) {
            RasterPath a;
            a.move_to(line_pts.front().x, base_y);
            for (const RasterPoint& q : line_pts) a.line_to(std::clamp(q.x, f.px, f.px + f.pw), std::clamp(q.y, f.py, f.py + f.ph));
            a.line_to(line_pts.back().x, base_y);
            a.close();
            DiagramColour fill = col;
            fill.a = 0.14f;  // (a wash under the line, not a block)
            out->shape(std::move(a), fill);
        }
        RasterPath p;
        bool open = false;
        for (size_t k = 1; k < line_pts.size(); ++k) {
            float seg[4];
            if (!clip(line_pts[k - 1].x, line_pts[k - 1].y, line_pts[k].x, line_pts[k].y, f.px, f.py, f.pw, f.ph, seg)) {
                open = false;
                continue;
            }
            if (!open) p.move_to(seg[0], seg[1]);
            p.line_to(seg[2], seg[3]);
            open = seg[2] == line_pts[k].x && seg[3] == line_pts[k].y;
        }
        out->shape(std::move(p), {}, col, kLineWidth, {}, RasterStroke::kRound);
        // Its last point a dot, ringed in the background: where the line ends up.
        if (const RasterPoint& e = line_pts.back(); f.inside(e.x, e.y)) {
            RasterPath ring, dot;
            ring.ellipse(e.x, e.y, kMarkRadius + kRing, kMarkRadius + kRing);
            dot.ellipse(e.x, e.y, kMarkRadius, kMarkRadius);
            out->shape(std::move(ring), DiagramColour{pal.bg[0], pal.bg[1], pal.bg[2], 1});
            out->shape(std::move(dot), col);
        }
    }

    // The words: the title, the y axis' over it, the legend at the right, the x axis' under it.
    float y = pad + line * 0.8f;
    if (!c.title.empty()) {
        out->text(c.title, w / 2, y, s, text, font, 1, true);
        y += line * 1.3f;
    }
    if (!c.y.title.empty()) out->text(c.y.title, pad, y, small, muted, font, 0);
    if (legend) {
        float x = w - right;
        for (size_t i = c.series.size(); i-- > 0;) {
            const std::string& name = c.series[i].name.empty() ? std::string("series ") + std::to_string(i + 1) : c.series[i].name;
            const float tw = font.width(name, small);
            if (x - tw - s * 1.6f < pad + font.width(c.y.title, small) + s) break;
            out->text(name, x, y, small, text, font, 2);
            x -= tw + s * 0.4f;
            RasterPath sw;  // (its key: a short line for a line, a swatch for bars and areas, a dot for markers)
            const ChartSeries::Kind k = c.series[i].kind;
            if (k == ChartSeries::kLine || k == ChartSeries::kStep) sw.rect(x - s * 0.9f, y - small * 0.38f, s * 0.9f, std::max(kLineWidth, small * 0.16f), small * 0.08f);
            else if (k == ChartSeries::kMarkers) sw.ellipse(x - s * 0.45f, y - small * 0.3f, kMarkRadius, kMarkRadius);
            else sw.rect(x - s * 0.8f, y - small * 0.7f, s * 0.8f, small * 0.7f, small * 0.15f);
            out->shape(std::move(sw), colour[i]);
            x -= s * 0.8f + s * 1.2f;
        }
    }
    if (!c.x.title.empty()) out->text(c.x.title, f.px + f.pw / 2, h - pad - line * 0.1f, small, muted, font, 1);
    return true;
}

bool chart_picture(const Chart& c, const ChartLooks& looks, int w, int h, std::stop_token stop, ChartFrame* frame, std::vector<u8>* rgba, std::string* err) {
    DiagramFont font;
    font.open(looks.font_path, looks.font_index, font_fallbacks());
    DiagramStyle st;
    st.font = &font;
    st.size = looks.size;
    st.palette = looks.pal;
    st.stop = stop;
    Drawing d;
    if (!chart_layout(c, st, static_cast<float>(w) / looks.density, static_cast<float>(h) / looks.density, &d, frame, err)) return false;
    if (stop.stop_requested()) return false;
    RasterImage img(w, h);
    diagram_paint(d, looks.density, font, &img);
    *rgba = std::move(img.pixels());
    return true;
}

}  // namespace blit
