// Buffers of numbers made a chart (numplot.hpp).
#include "numplot.hpp"

#include <algorithm>
#include <cmath>

namespace blit {

ChartSeries::Kind num_plot_kind(bool markers, bool has_x, const ChartValues& xs) {
    if (markers) return ChartSeries::kMarkers;
    if (!has_x) return ChartSeries::kLine;
    double last = -INFINITY;
    for (size_t i = 0; i < xs.size(); ++i) {
        const double x = xs[i];
        if (!std::isfinite(x)) continue;
        if (x < last) return ChartSeries::kMarkers;
        last = x;
    }
    return ChartSeries::kLine;
}

void num_series(const NumColumn* x, const std::vector<const NumColumn*>& ys, bool markers, u64 first, size_t from, size_t n, Chart* c) {
    const auto part = [&](const NumColumn& v) {
        return v.even ? ChartValues::even(v.start + v.step * static_cast<double>(from), v.step, n) : ChartValues(v.span.part(from, n));
    };
    const ChartValues xs = x ? part(*x) : ChartValues::even(static_cast<double>(first), 1, n);
    const ChartSeries::Kind kind = num_plot_kind(markers, x != nullptr, xs);
    for (const NumColumn* y : ys) {
        ChartSeries se;
        se.kind = kind;
        se.x = xs;
        se.y = part(*y);
        se.name = y->name;
        c->series.push_back(std::move(se));
    }
}

namespace {
size_t rows_of(const NumPlot& p) {
    size_t n = 0;
    for (const NumColumn& c : p.cols)
        if (!c.even) n = std::max(n, c.span.size());
    return n;
}
}  // namespace

Chart num_chart(const NumPlot& p) {
    Chart c;
    const NumColumn* x = p.x && !p.cols.empty() ? &p.cols.front() : nullptr;
    std::vector<const NumColumn*> ys;
    for (size_t i = x ? 1 : 0; i < p.cols.size(); ++i) ys.push_back(&p.cols[i]);
    num_series(x, ys, p.markers, 1, 0, rows_of(p), &c);
    c.x.title = x ? x->name : std::string();
    if (c.series.size() == 1) c.y.title = std::exchange(c.series[0].name, {});
    return c;
}

std::string num_plot_said(const NumPlot& p) {
    std::string out;
    for (size_t i = p.x ? 1 : 0; i < p.cols.size(); ++i) out += (out.empty() ? "" : ", ") + p.cols[i].name;
    if (p.x && !p.cols.empty()) out += " over " + p.cols.front().name;
    const size_t n = rows_of(p);
    return out + ", " + std::to_string(n) + (n == 1 ? " point" : " points");
}

}  // namespace blit
