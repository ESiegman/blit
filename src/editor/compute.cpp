#include "compute.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "chart.hpp"
#include "grid.hpp"
#include "look.hpp"
#include "sql.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr int kSchemaMajor = 2;      // (compute_metadata.schema_version: 2.5.0 when written)
constexpr u32 kNameMost = 44;        // (a metric's name column, cells at most)
constexpr u32 kBar = 10;             // (a percent of peak's bar, cells)
constexpr u32 kShareBar = 8;         // (a kernel's share's bar)
constexpr u32 kDescWidth = 64;       // (the description box's lines, cells)
constexpr std::string_view kPercentOfPeak = "Percent of Peak";
constexpr u32 kRoofRows = kComputeRoofRows;
constexpr double kAiLeast = 0.01, kAiMost = 1000;  // (its x axis, FLOPs per byte, as rocprof-compute draws it)

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

double number(const std::string& s) {
    if (s.empty()) return NAN;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return end == s.c_str() ? NAN : v;
}

// A metric's value as the report writes it: whole numbers with commas, two
// places otherwise, very large and very small ones with an exponent.
std::string value_text(double v) {
    if (!std::isfinite(v)) return {};
    const double a = std::fabs(v);
    char b[64];
    if (a == 0) return "0";
    if (a >= 1e12 || a < 1e-3) {
        std::snprintf(b, sizeof b, "%.3e", v);
        return b;
    }
    if (v == std::floor(v)) return (v < 0 ? "-" : "") + commas(static_cast<u64>(a));
    std::snprintf(b, sizeof b, "%.2f", a);
    const std::string s = b;
    const size_t dot = s.find('.');
    return (v < 0 ? "-" : "") + commas(std::strtoull(s.substr(0, dot).c_str(), nullptr, 10)) + s.substr(dot);
}

std::string duration(double ns) {
    char b[64];
    if (!std::isfinite(ns) || ns <= 0) return "0";
    if (ns < 1e3) std::snprintf(b, sizeof b, "%.0f ns", ns);
    else if (ns < 1e6) std::snprintf(b, sizeof b, "%.2f \xC2\xB5s", ns / 1e3);
    else if (ns < 1e9) std::snprintf(b, sizeof b, "%.2f ms", ns / 1e6);
    else std::snprintf(b, sizeof b, "%.2f s", ns / 1e9);
    return b;
}

// A bar of `cells` cells filled to f (0 to 1), in eighths.
std::string bar(double f, u32 cells) {
    static const char* const kEighth[] = {"", "\xE2\x96\x8F", "\xE2\x96\x8E", "\xE2\x96\x8D", "\xE2\x96\x8C", "\xE2\x96\x8B", "\xE2\x96\x8A", "\xE2\x96\x89"};
    if (!std::isfinite(f)) return {};
    const u64 eighths = static_cast<u64>(std::lround(std::clamp(f, 0.0, 1.0) * cells * 8));
    std::string s;
    for (u64 k = 0; k < eighths / 8; ++k) s += "\xE2\x96\x88";
    return s + kEighth[eighths % 8];
}

std::string pad_left(const std::string& s, u32 w) {
    const u32 n = width_of(s);
    return n >= w ? s : std::string(w - n, ' ') + s;
}

// "2.10.3" before "2.9" is wrong as text: compared part by part, as numbers.
bool id_less(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const unsigned long x = std::strtoul(a.c_str() + i, nullptr, 10), y = std::strtoul(b.c_str() + j, nullptr, 10);
        if (x != y) return x < y;
        i = a.find('.', i), j = b.find('.', j);
        if (i == std::string::npos || j == std::string::npos) return i == std::string::npos && j != std::string::npos;
        ++i, ++j;
    }
    return a.size() < b.size();
}

std::unique_ptr<SqlTable> ask(SqlDb& db, const std::string& sql, std::stop_token stop, std::string* why) {
    bool cut = false;
    return db.query(sql, ~0ull, stop, {}, &cut, why);
}

const std::vector<std::pair<std::string, double>>* values_of(const ComputeValues* vals, i64 metric) {
    if (!vals) return nullptr;
    const auto it = vals->of.find(metric);
    return it == vals->of.end() ? nullptr : &it->second;
}

const std::string* said_of(const ComputeValues* vals, i64 metric) {
    if (!vals) return nullptr;
    const auto it = vals->said.find(metric);
    return it == vals->said.end() ? nullptr : &it->second;
}

// A table's value columns: the names its metrics' values have, in the order first seen.
std::vector<std::string> columns_of(const ComputeModel& m, const ComputeTable& t, const ComputeValues* vals) {
    std::vector<std::string> cols;
    for (const u32 k : t.metrics)
        if (const auto* vs = values_of(vals, m.metrics[k].uuid))
            for (const auto& [name, v] : *vs)
                if (std::ranges::find(cols, name) == cols.end()) cols.push_back(name);
    return cols;
}

std::string cell_text(const std::string& col, double v) {
    if (col == kPercentOfPeak) {
        if (!std::isfinite(v)) return {};
        char b[32];
        std::snprintf(b, sizeof b, "%.1f%%", v);
        return b;
    }
    return value_text(v);
}

double value_in(const std::vector<std::pair<std::string, double>>* vs, const std::string& col) {
    if (vs)
        for (const auto& [name, v] : *vs)
            if (name == col) return v;
    return NAN;
}

// Where the cursor may be: a metric, a note, or the roofline.
bool stop_at(const ComputeView::Line& l) { return l.kind == ComputeView::Line::kRow || l.kind == ComputeView::Line::kNoteTitle || l.kind == ComputeView::Line::kRoofTitle || l.kind == ComputeView::Line::kMemTitle; }
bool block_at(const ComputeView::Line& l) { return l.kind == ComputeView::Line::kBlock || l.kind == ComputeView::Line::kRoofTitle || l.kind == ComputeView::Line::kMemTitle; }

u32 first_row_of(const ComputeView& v, size_t from) {
    for (size_t i = from; i < v.lines.size(); ++i)
        if (stop_at(v.lines[i])) return static_cast<u32>(i);
    return v.cur;
}

void choose(ComputeView& v, i64 to, ComputeAct& a) {
    const i64 n = v.m ? static_cast<i64>(v.m->kernels.size()) : 0;
    const u32 k = static_cast<u32>(std::clamp<i64>(to, 0, n ? n - 1 : 0));
    if (k != v.kernel) {
        v.kernel = k;
        a.kind = ComputeAct::kChoose;
    }
}

// The cursor moved by `by` metrics (rows of the blocks).
void step(ComputeView& v, i64 by) {
    if (v.lines.empty()) return;
    i64 i = v.cur;
    const i64 dir = by < 0 ? -1 : 1;
    for (i64 left = std::abs(by); left > 0;) {
        i64 j = i + dir;
        while (j >= 0 && j < static_cast<i64>(v.lines.size()) && !stop_at(v.lines[static_cast<size_t>(j)])) j += dir;
        if (j < 0 || j >= static_cast<i64>(v.lines.size())) break;
        i = j, --left;
    }
    v.cur = static_cast<u32>(i);
}

// The cursor to block `no`'s first metric, its title at the top.
bool jump(ComputeView& v, std::string_view no) {
    for (size_t i = 0; i < v.lines.size(); ++i) {
        const ComputeView::Line& l = v.lines[i];
        if ((l.kind == ComputeView::Line::kBlock && v.m->tables[l.table].block_no == no) || (l.kind == ComputeView::Line::kRoofTitle && no == v.m->roof_no) || (l.kind == ComputeView::Line::kMemTitle && no == "3")) {
            v.cur = first_row_of(v, i);
            v.btop = static_cast<u32>(i);
            v.blocks = true;
            return true;
        }
    }
    return false;
}

// The next (or previous) block from the cursor's.
void next_block(ComputeView& v, int dir) {
    if (v.lines.empty()) return;
    i64 i = v.cur;
    // (back: first to the cursor's own block's title)
    while (i >= 0 && !block_at(v.lines[static_cast<size_t>(i)])) --i;
    if (dir > 0) {
        for (size_t j = static_cast<size_t>(std::max<i64>(i, 0)) + 1; j < v.lines.size(); ++j)
            if (block_at(v.lines[j])) {
                v.cur = first_row_of(v, j), v.btop = static_cast<u32>(j);
                return;
            }
    } else {
        for (i64 j = i - 1; j >= 0; --j)
            if (block_at(v.lines[static_cast<size_t>(j)])) {
                v.cur = first_row_of(v, static_cast<size_t>(j)), v.btop = static_cast<u32>(j);
                return;
            }
    }
}

// Compared: a table's column the change is of (its first that is not a
// percent of peak), and a metric's value there in the baseline, now, and
// by how much it changed (small: less than v.small_pct, or in neither).
std::string main_col(const std::vector<std::string>& cols) {
    for (const std::string& c : cols)
        if (c != kPercentOfPeak) return c;
    return cols.empty() ? std::string() : cols[0];
}

struct Change {
    double before = NAN, after = NAN, pct = NAN;
    bool small = true;
};

// The baseline's words, for a metric whose value is text (null: none).
const std::string* said_before(const ComputeView& v, const ComputeMetric& mt) {
    if (!v.m || !v.m->base) return nullptr;
    const auto it = v.m->base->by_id.find(mt.id);
    return it == v.m->base->by_id.end() ? nullptr : said_of(v.base_vals.get(), v.m->base->metrics[it->second].uuid);
}

Change change_of(const ComputeView& v, const ComputeMetric& mt, const std::string& col) {
    Change c;
    if (!v.m || !v.m->base || col.empty()) return c;
    if (const std::string *is = said_of(v.vals.get(), mt.uuid), *was = said_before(v, mt); is || was) {
        c.small = is && was && *is == *was;
        return c;
    }
    const auto* now = values_of(v.vals.get(), mt.uuid);
    std::string of = col;
    if (!v.m->each.empty() && !std::isfinite(value_in(now, of))) of = kPercentOfPeak;  // (a report's metric has the one or the other)
    c.after = value_in(now, of);
    const ComputeModel& b = *v.m->base;
    if (const auto it = b.by_id.find(mt.id); it != b.by_id.end()) {
        const ComputeMetric& was = b.metrics[it->second];
        const auto* then = values_of(v.base_vals.get(), was.uuid);
        c.before = value_in(then, of);
        if (!std::isfinite(c.before) && (of == "Avg" || of == "Value")) c.before = value_in(then, of == "Avg" ? "Value" : "Avg");  // (a report of one kernel has no average)
        c.before *= was.scale / mt.scale;
    }
    const bool had = std::isfinite(c.before), has = std::isfinite(c.after);
    if (had && has) {
        if (c.before == 0) c.pct = c.after == 0 ? 0 : c.after > 0 ? INFINITY : -INFINITY;
        else c.pct = (c.after - c.before) / std::fabs(c.before) * 100;
        c.small = std::fabs(c.pct) < v.small_pct;
    } else {
        c.small = had == has;  // (in one and not the other: a change)
    }
    return c;
}

std::string pct_text(double pct) {
    if (std::isnan(pct)) return {};
    if (std::isinf(pct)) return pct > 0 ? "from 0" : "to 0";
    char b[32];
    std::snprintf(b, sizeof b, "%+.1f%%", pct);
    if (b[0] == '-') return "\xE2\x88\x92" + std::string(b + 1);  // (a minus sign)
    return b;
}

// The note at the cursor (null: something else is).
const ComputeNote* note_at(const ComputeView& v) {
    if (!v.vals || v.cur >= v.lines.size() || v.lines[v.cur].kind != ComputeView::Line::kNoteTitle) return nullptr;
    const u32 i = v.lines[v.cur].metric;
    return i < v.vals->notes.size() ? &v.vals->notes[i] : nullptr;
}

// A note whole, as text.
std::string note_text(const ComputeView& v, u32 i) {
    if (!v.vals || i >= v.vals->notes.size()) return {};
    const ComputeNote& n = v.vals->notes[i];
    std::string out = n.title;
    for (const std::string& p : n.text) out += "\n" + p;
    return out;
}

double time_pct(double before, double after) {
    if (!(before > 0)) return after > 0 ? INFINITY : NAN;
    return (after - before) / before * 100;
}

std::string row_text(const ComputeView& v, u32 line) {
    const ComputeView::Line& l = v.lines[line];
    const ComputeMetric& mt = v.m->metrics[l.metric];
    const ComputeTable& t = v.m->tables[l.table];
    const auto* vs = values_of(v.vals.get(), mt.uuid);
    std::string out = mt.id + " " + mt.name;
    for (const std::string& c : columns_of(*v.m, t, v.vals.get())) {
        const std::string s = cell_text(c, value_in(vs, c));
        if (!s.empty()) out += " " + c + " " + s;
    }
    if (const std::string* w = said_of(v.vals.get(), mt.uuid)) out += " " + *w;
    if (!mt.unit.empty()) out += " " + mt.unit;
    if (v.m->base) {
        const std::string col = main_col(columns_of(*v.m, t, v.vals.get()));
        const Change c = change_of(v, mt, col);
        const std::string* was = said_before(v, mt);
        out += " | baseline " + (was ? *was : std::isfinite(c.before) ? cell_text(col, c.before) : std::string("none"));
        if (!std::isnan(c.pct)) out += " " + pct_text(c.pct);
        if (!c.small) out += " (changed)";
    }
    return out;
}

}  // namespace

double ComputeRoof::peak(const std::string& type, bool matrix_ops) const {
    const std::string unit = type.starts_with("I") ? "Ops" : "Flops";
    std::string key = type + unit;
    if (matrix_ops) {
        std::string t = type;
        if (t.starts_with("FP")) t = "F" + t.substr(2);
        else if (t.starts_with("MXFP")) t = "MXF" + t.substr(4);
        key = matrix + t + unit;
    }
    const auto it = peaks.find(key);
    return it == peaks.end() ? NAN : it->second;
}

u32 compute_roof_types(const ComputeModel& m) { return static_cast<u32>(m.roof.plots.empty() ? m.roof.types.size() : m.roof.plots.size()); }

std::string compute_roof_type(const ComputeModel& m, u32 type) {
    const u32 n = compute_roof_types(m);
    if (!n) return {};
    return m.roof.plots.empty() ? m.roof.types[std::min(type, n - 1)] : m.roof.plots[std::min(type, n - 1)].name;
}

namespace {

// A plot the file describes: its ceilings, each under the memory that leads up to it, and what each kernel reached.
void plot_chart(const ComputeModel& m, const ComputeRoof::Plot& p, Chart* out) {
    Chart& c = *out;
    c.x.log = c.y.log = true;
    c.x.title = "Arithmetic intensity (FLOP/byte)";
    c.y.title = "GFLOP/s";
    double xlo = kAiLeast, xhi = kAiMost, ylo = INFINITY, yhi = 0;
    std::vector<std::pair<std::vector<double>, std::vector<double>>> of(p.points.size());  // (each series' points)
    for (const ComputeRoof::Point& q : p.points) {
        auto se = std::ranges::find(c.series, q.name, &ChartSeries::name);
        if (se == c.series.end()) {
            ChartSeries fresh;
            fresh.kind = ChartSeries::kMarkers;
            fresh.name = q.name;
            se = c.series.insert(c.series.end(), std::move(fresh));
            auto& [x, y] = of[c.series.size() - 1];
            x.assign(m.kernels.size() - 1, NAN), y.assign(m.kernels.size() - 1, NAN);  // (point k - 1 is kernel k)
        }
        if (!q.kernel || q.kernel >= m.kernels.size()) continue;
        auto& [x, y] = of[static_cast<size_t>(se - c.series.begin())];
        x[q.kernel - 1] = q.x, y[q.kernel - 1] = q.y;
        xlo = std::min(xlo, q.x / 2), xhi = std::max(xhi, q.x * 2), ylo = std::min(ylo, q.y / 2), yhi = std::max(yhi, q.y * 2);
    }
    for (size_t i = 0; i < c.series.size(); ++i) c.series[i].x = std::move(of[i].first), c.series[i].y = std::move(of[i].second);
    std::vector<double> slopes;  // (several ceilings share a memory's line: named once)
    for (const ComputeRoof::Ceiling& l : p.ceilings) {
        const bool named = std::ranges::find(slopes, l.gbs) != slopes.end();
        slopes.push_back(l.gbs);
        c.rules.push_back({xlo, xlo * l.gbs, l.peak / l.gbs, l.peak, named ? std::string() : chart_number(l.gbs) + " GB/s", kMdMuted, false, 0.02f});
        c.rules.push_back({l.peak / l.gbs, l.peak, xhi, l.peak, l.name + " " + chart_number(l.peak) + " GFLOP/s", kMdMuted, false});
        ylo = std::min(ylo, xlo * l.gbs), yhi = std::max(yhi, l.peak * 3);
    }
    if (!std::isfinite(ylo) || yhi <= 0) ylo = 1, yhi = 1e6;
    c.x.lo = xlo, c.x.hi = xhi, c.y.lo = ylo, c.y.hi = yhi;
}

}  // namespace

void compute_roof_chart(const ComputeModel& m, u32 type, i32 level, Chart* out) {
    if (!m.roof.plots.empty()) {
        *out = Chart{};
        return plot_chart(m, m.roof.plots[std::min<size_t>(type, m.roof.plots.size() - 1)], out);
    }
    Chart& c = *out;
    c = Chart{};
    c.x.log = c.y.log = true;
    c.x.title = "Arithmetic intensity (FLOP/byte)";
    const ComputeRoof& r = m.roof;
    const std::string t = r.types.empty() ? std::string() : r.types[std::min<size_t>(type, r.types.size() - 1)];
    const bool ops = t.starts_with("I");
    c.y.title = ops ? "GOP/s" : "GFLOP/s";
    double xlo = kAiLeast, xhi = kAiMost, ylo = INFINITY, yhi = 0;
    for (int l = 0; l < 5; ++l) {
        if (level >= 0 && level != l) continue;
        ChartSeries se;
        se.kind = ChartSeries::kMarkers;
        se.name = kRoofLevels[l];
        bool any = false;
        for (size_t k = 1; k < m.kernels.size(); ++k) {
            const ComputeKernel& kn = m.kernels[k];
            const double x = kn.ai[l], y = kn.perf;
            se.x.push_back(x), se.y.push_back(y);  // (point k - 1 is kernel k, numbers or not)
            if (!std::isfinite(x) || !std::isfinite(y) || x <= 0 || y <= 0) continue;
            any = true;
            xlo = std::min(xlo, x / 2), xhi = std::max(xhi, x * 2), ylo = std::min(ylo, y / 2), yhi = std::max(yhi, y * 2);
        }
        if (any) c.series.push_back(std::move(se));
    }
    const double valu = t.empty() ? NAN : r.peak(t, false), matrix = t.empty() ? NAN : r.peak(t, true);
    double top = 0;
    for (const double p : {valu, matrix})
        if (std::isfinite(p)) top = std::max(top, p);
    const double fastest = r.bws.empty() ? 0 : r.bws.back().gbs;
    const std::string unit = ops ? " GOP/s" : " GFLOP/s";
    if (top > 0) {
        for (const ComputeRoof::Bw& b : r.bws) {
            if (std::ranges::find(kRoofLevels, b.level) == std::end(kRoofLevels)) continue;  // (MALL: measured, not plotted, as rocprof-compute does)
            c.rules.push_back({xlo, xlo * b.gbs, top / b.gbs, top, b.level + " " + chart_number(b.gbs) + " GB/s", kMdMuted, false, 0.02f});
            ylo = std::min(ylo, xlo * b.gbs);
        }
        if (std::isfinite(valu)) c.rules.push_back({fastest > 0 ? valu / fastest : xlo, valu, xhi, valu, "VALU " + t + " " + chart_number(valu) + unit, kMdMuted, false});
        if (std::isfinite(matrix)) c.rules.push_back({fastest > 0 ? matrix / fastest : xlo, matrix, xhi, matrix, r.matrix + " " + t + " " + chart_number(matrix) + unit, kMdMuted, true});
        yhi = std::max(yhi, top * 3);
    }
    if (!std::isfinite(ylo) || yhi <= 0) ylo = 1, yhi = 1e6;
    c.x.lo = xlo, c.x.hi = xhi, c.y.lo = ylo, c.y.hi = yhi;
}

std::shared_ptr<const ComputeModel> compute_against(const ComputeModel& m, std::shared_ptr<const ComputeModel> base) {
    auto out = std::make_shared<ComputeModel>(m);
    out->base = nullptr, out->base_only = 0;
    for (ComputeKernel& k : out->kernels) k.base = -1;
    if (!base || base->kernels.empty()) return out;
    // A report numbers its metrics as it has them, so a metric's number is
    // another's elsewhere: the baseline's are found by block, table and name,
    // and given this one's.
    auto b = std::make_shared<ComputeModel>(*base);
    b->base = nullptr;
    auto keys = [](const ComputeModel& of, auto&& fn) {
        for (const ComputeTable& t : of.tables)
            for (const u32 k : t.metrics) fn(t.block + "\n" + t.sub + "\n" + of.metrics[k].name, k);
    };
    std::unordered_map<std::string, u32> there;
    keys(*b, [&](const std::string& key, u32 k) { there.try_emplace(key, k); });
    b->by_id.clear();
    keys(*out, [&](const std::string& key, u32 k) {
        if (const auto it = there.find(key); it != there.end()) b->by_id[out->metrics[k].id] = it->second;
    });
    std::unordered_map<std::string, i32> by_name;
    for (size_t i = 1; i < b->kernels.size(); ++i) by_name.try_emplace(b->kernels[i].name, static_cast<i32>(i));
    out->kernels[0].base = 0;
    u32 matched = 0;
    for (size_t i = 1; i < out->kernels.size(); ++i)
        if (const auto it = by_name.find(out->kernels[i].name); it != by_name.end()) out->kernels[i].base = it->second, ++matched;
    out->base_only = static_cast<u32>(b->kernels.size() - 1) - matched;
    out->base = std::move(b);
    return out;
}

std::shared_ptr<SqlTable> compute_table(const ComputeModel& m) {
    auto out = std::make_shared<SqlTable>(std::vector<std::string>{"Kernel", "Section", "Table", "Metric", "Value", "Unit"}, m.tool_name + " metrics");
    bool number = false, text = false;
    for (size_t k = 1; k < m.kernels.size() && k < m.each.size(); ++k)
        for (const ComputeTable& t : m.tables)
            for (const u32 i : t.metrics) {
                const ComputeMetric& mt = m.metrics[i];
                std::string value;
                if (const auto s = m.each[k]->said.find(mt.uuid); s != m.each[k]->said.end()) {
                    value = s->second, text = true;
                } else if (const auto v = m.each[k]->of.find(mt.uuid); v != m.each[k]->of.end() && !v->second.empty() && std::isfinite(v->second[0].second)) {
                    char b[40];
                    std::snprintf(b, sizeof b, "%.10g", v->second[0].second);
                    value = b, number = true;
                } else {
                    continue;
                }
                out->add({m.kernels[k].name, t.block, t.sub, mt.name, value, mt.unit});
            }
    for (const size_t c : {0, 1, 2, 3, 5}) out->saw(c, 4);
    if (number) out->saw(4, 2);
    if (text) out->saw(4, 4);
    out->done();
    return out;
}

bool compute_is(const SqlTable& objects) {
    for (u64 r = 0; r < objects.rows(); ++r)
        if (objects.cell(r, 0) == "compute_metadata") return true;
    return false;
}

namespace {

// One workload's kernels, metrics, values, roofline and memory chart (row `row` of w).
bool load_row(SqlDb& db, ComputeModel* m, const SqlTable& w, u64 row, std::stop_token stop, std::string* why) {
    m->workload_id = std::atoll(w.cell(row, 0).c_str());
    m->workload = w.cell(row, 1), m->gpu = w.cell(row, 2), m->arch = w.cell(row, 3), m->rocm = w.cell(row, 6);
    m->partition = w.cell(row, 4) + (w.cell(row, 4).empty() || w.cell(row, 5).empty() ? "" : " ") + w.cell(row, 5);
    const std::string wid = std::to_string(m->workload_id);

    // The kernels, the most time first, after "All kernels". (short_name came
    // with a later schema than 2.2.0, rocprof-compute 3.9.0's.)
    bool short_names = false;
    if (auto c = ask(db, "SELECT name FROM pragma_table_info('compute_kernel')", stop, why)) {
        for (u64 r = 0; r < c->rows(); ++r) short_names = short_names || c->cell(r, 0) == "short_name";
    } else {
        return false;
    }
    auto ks = ask(db,
                  std::string("SELECT k.kernel_uuid, ") + (short_names ? "coalesce(nullif(k.short_name, ''), k.kernel_name)" : "k.kernel_name") + ", k.kernel_name, count(d.dispatch_uuid), "
                  "total(d.end_timestamp - d.start_timestamp), min(d.end_timestamp - d.start_timestamp), max(d.end_timestamp - d.start_timestamp) "
                  "FROM compute_kernel k LEFT JOIN compute_dispatch d ON d.kernel_uuid = k.kernel_uuid WHERE k.workload_id = " + wid +
                      " GROUP BY k.kernel_uuid ORDER BY 5 DESC, 2",
                  stop, why);
    if (!ks) return false;
    m->kernels.push_back({-1, "All kernels", "All kernels"});
    for (u64 r = 0; r < ks->rows(); ++r) {
        ComputeKernel k;
        k.uuid = std::atoll(ks->cell(r, 0).c_str());
        k.name = ks->cell(r, 1), k.full = ks->cell(r, 2);
        k.dispatches = std::strtoull(ks->cell(r, 3).c_str(), nullptr, 10);
        k.total = number(ks->cell(r, 4)), k.least = number(ks->cell(r, 5)), k.most = number(ks->cell(r, 6));
        if (!std::isfinite(k.total)) k.total = 0;
        k.mean = k.dispatches ? k.total / static_cast<double>(k.dispatches) : 0;
        m->total += k.total, m->dispatches += k.dispatches;
        m->kernels.push_back(std::move(k));
    }
    ComputeKernel& all = m->kernels[0];
    all.dispatches = m->dispatches, all.total = m->total, all.mean = m->dispatches ? m->total / static_cast<double>(m->dispatches) : 0;
    all.least = all.most = NAN;
    for (size_t i = 1; i < m->kernels.size(); ++i) {
        const ComputeKernel& k = m->kernels[i];
        if (std::isfinite(k.least)) all.least = std::isfinite(all.least) ? std::min(all.least, k.least) : k.least;
        if (std::isfinite(k.most)) all.most = std::isfinite(all.most) ? std::max(all.most, k.most) : k.most;
    }

    // The metrics, in the report's order, in their blocks' tables.
    auto ms = ask(db, "SELECT metric_uuid, metric_id, name, description, table_name, sub_table_name, unit FROM compute_metric_definition WHERE workload_id = " + wid, stop, why);
    if (!ms) return false;
    struct Def {
        ComputeMetric m;
        std::string table, sub;
    };
    std::vector<Def> defs;
    defs.reserve(ms->rows());
    for (u64 r = 0; r < ms->rows(); ++r)
        defs.push_back({{std::atoll(ms->cell(r, 0).c_str()), ms->cell(r, 1), ms->cell(r, 2), ms->cell(r, 3), ms->cell(r, 6)}, ms->cell(r, 4), ms->cell(r, 5)});
    std::ranges::stable_sort(defs, [](const Def& a, const Def& b) { return id_less(a.m.id, b.m.id); });
    for (Def& d : defs) {
        const std::string no = d.m.id.substr(0, d.m.id.find('.'));
        if (m->tables.empty() || m->tables.back().block_no != no || m->tables.back().block != d.table || m->tables.back().sub != d.sub)
            m->tables.push_back({no, d.table, d.sub, {}});
        m->tables.back().metrics.push_back(static_cast<u32>(m->metrics.size()));
        m->by_id[d.m.id] = static_cast<u32>(m->metrics.size());
        m->metrics.push_back(std::move(d.m));
    }
    m->all = compute_values(db, *m, -1, stop, why);
    if (!m->all) return false;

    // The roofline: the benchmark's ceilings, each kernel's point at each level.
    std::string ignore;
    if (auto c = ask(db, "SELECT j.key, j.value FROM compute_workload w, json_each(w.roofline_bench_extdata) j WHERE w.workload_id = " + wid, stop, &ignore)) {
        ComputeRoof& r = m->roof;
        for (u64 i = 0; i < c->rows(); ++i) {
            const std::string key = c->cell(i, 0);
            const double v = number(c->cell(i, 1));
            if (!std::isfinite(v) || v <= 0) continue;
            if (key.ends_with("Bw")) {
                r.bws.push_back({key.substr(0, key.size() - 2), v});
                continue;
            }
            const size_t unit = key.ends_with("Flops") ? 5 : key.ends_with("Ops") ? 3 : 0;
            if (!unit) continue;
            r.peaks[key] = v;
            std::string type = key.substr(0, key.size() - unit);
            for (const char* mx : {"MFMA", "WMMA"})
                if (type.starts_with(mx)) {
                    r.matrix = mx;
                    type = type.substr(4);
                    if (type.starts_with("F") && !type.starts_with("FP")) type = "FP" + type.substr(1);  // (F16 there is FP16)
                    if (type.starts_with("MXF") && !type.starts_with("MXFP")) type = "MXFP" + type.substr(3);
                }
            if (std::ranges::find(r.types, type) == r.types.end()) r.types.push_back(type);
        }
        std::ranges::sort(r.bws, [](const ComputeRoof::Bw& a, const ComputeRoof::Bw& b) { return a.gbs < b.gbs; });
        // (FP32 first, as rocprof-compute plots it unless told otherwise)
        if (auto it = std::ranges::find(r.types, std::string("FP32")); it != r.types.end()) std::rotate(r.types.begin(), it, it + 1);
    }
    if (auto k = ask(db,
                     "SELECT r.kernel_uuid, r.total_flops, r.hbm_cache_data, r.l2_cache_data, r.l1_cache_data, r.lds_cache_data, r.l0_cache_data "
                     "FROM compute_kernel_roofline_data r JOIN compute_kernel k ON k.kernel_uuid = r.kernel_uuid WHERE k.workload_id = " + wid,
                     stop, &ignore)) {
        for (u64 i = 0; i < k->rows(); ++i) {
            const i64 uuid = std::atoll(k->cell(i, 0).c_str());
            for (ComputeKernel& kn : m->kernels)
                if (kn.uuid == uuid) {
                    kn.perf = number(k->cell(i, 1));
                    for (int l = 0; l < 5; ++l) kn.ai[l] = number(k->cell(i, 2 + static_cast<u64>(l)));
                    if (std::isfinite(kn.perf) && kn.perf > 0) m->has_roof = true;
                }
        }
    }
    if (!m->roof.bws.empty() || !m->roof.peaks.empty()) m->has_roof = true;

    // The memory chart's layout (null in older databases, and for a family with none).
    if (auto c = ask(db, "SELECT memory_chart_layout_extdata FROM compute_workload WHERE workload_id = " + wid, stop, &ignore); c && c->rows() && !c->cell(0, 0).empty()) {
        auto mem = std::make_shared<MemLayout>();
        std::string bad;
        if (memchart_parse(c->cell(0, 0), mem.get(), &bad)) m->mem = std::move(mem);
        else m->mem_note = "Block 3 as a table: " + bad;
    }
    return true;
}

}  // namespace

std::unique_ptr<ComputeModel> compute_load(SqlDb& db, std::stop_token stop, std::string* why, i64 shown, i64 base) {
    auto m = std::make_unique<ComputeModel>();
    if (auto t = ask(db, "SELECT compute_version, schema_version FROM compute_metadata LIMIT 1", stop, why); t && t->rows()) {
        m->tool = t->cell(0, 0), m->schema = t->cell(0, 1);
        m->schema_unknown = !m->schema.empty() && std::atoi(m->schema.c_str()) != kSchemaMajor;
    } else if (!t) {
        return nullptr;
    }
    // The workloads (several: `analyze -p A -p B`).
    auto w = ask(db,
                 "SELECT workload_id, name, json_extract(sys_info_extdata, '$.gpu_model'), json_extract(sys_info_extdata, '$.gpu_arch'), "
                 "json_extract(sys_info_extdata, '$.compute_partition'), json_extract(sys_info_extdata, '$.memory_partition'), "
                 "json_extract(sys_info_extdata, '$.rocm_version') FROM compute_workload ORDER BY workload_id",
                 stop, why);
    if (!w) return nullptr;
    if (!w->rows()) return *why = "no workload in it", nullptr;
    const u64 rows = w->rows();
    m->workloads = static_cast<u32>(rows);
    for (u64 r = 0; r < rows; ++r) m->workload_names.push_back(w->cell(r, 1));
    const u64 at = shown < 0 || static_cast<u64>(shown) >= rows ? rows - 1 : static_cast<u64>(shown);
    m->shown_row = m->base_row = static_cast<u32>(at);
    if (!load_row(db, m.get(), *w, at, stop, why)) return nullptr;
    // The baseline, its kernels matched by name with these.
    if (rows > 1 && base >= 0 && static_cast<u64>(base) < rows && static_cast<u64>(base) != at) {
        auto b = std::make_unique<ComputeModel>();
        b->tool = m->tool, b->schema = m->schema, b->schema_unknown = m->schema_unknown, b->workloads = m->workloads;
        if (!load_row(db, b.get(), *w, static_cast<u64>(base), stop, why)) return nullptr;
        std::unordered_map<std::string, i32> by_name;
        for (size_t i = 1; i < b->kernels.size(); ++i) by_name.try_emplace(b->kernels[i].full, static_cast<i32>(i));
        m->kernels[0].base = 0;
        u32 matched = 0;
        for (size_t i = 1; i < m->kernels.size(); ++i)
            if (const auto it = by_name.find(m->kernels[i].full); it != by_name.end()) m->kernels[i].base = it->second, ++matched;
        m->base_only = static_cast<u32>(b->kernels.size() - 1) - std::min<u32>(matched, static_cast<u32>(b->kernels.size() - 1));
        m->base_row = static_cast<u32>(base);
        m->base = std::move(b);
    }
    return m;
}

std::shared_ptr<const ComputeValues> compute_values(SqlDb& db, const ComputeModel& m, i64 kernel, std::stop_token stop, std::string* why) {
    const std::string sql = kernel < 0 ? "SELECT metric_uuid, value_name, value FROM compute_workload_metric_value WHERE workload_id = " + std::to_string(m.workload_id) + " ORDER BY value_uuid"
                                       : "SELECT metric_uuid, value_name, value FROM compute_kernel_metric_value WHERE kernel_uuid = " + std::to_string(kernel) + " ORDER BY value_uuid";
    auto t = ask(db, sql, stop, why);
    if (!t) return nullptr;
    auto out = std::make_shared<ComputeValues>();
    for (u64 r = 0; r < t->rows(); ++r) out->of[std::atoll(t->cell(r, 0).c_str())].emplace_back(t->cell(r, 1), number(t->cell(r, 2)));
    // A value with a peak and no percent of it (rocprof-compute 3.9's
    // databases hold none): worked out, as its report shows it.
    for (auto& [metric, vs] : out->of) {
        double val = NAN, peak = NAN;
        bool pct = false;
        for (const auto& [name, v] : vs) {
            if (name == kPercentOfPeak) pct = true;
            else if ((name == "Avg" || name == "Value") && !std::isfinite(val)) val = v;
            else if (name == "Peak" || (name == "Peak (Empirical)" && !std::isfinite(peak))) peak = v;
        }
        if (!pct && std::isfinite(val) && std::isfinite(peak) && peak > 0) vs.emplace_back(std::string(kPercentOfPeak), val / peak * 100);
    }
    return out;
}

i64 ComputeView::mem_line() const {
    for (size_t i = 0; i < lines.size(); ++i)
        if (lines[i].kind == Line::kMem) return static_cast<i64>(i);
    return -1;
}

i64 ComputeView::roof_line() const {
    for (size_t i = 0; i < lines.size(); ++i)
        if (lines[i].kind == Line::kRoof) return static_cast<i64>(i);
    return -1;
}

namespace {

// The blocks as lines: tables, and the memory chart's and roofline's pictures in their places.
void make_lines(ComputeView& v) {
    v.lines.clear();
    std::string block;
    // The kernel's notes on a block, under its tables (`no` empty: those of no block shown).
    const std::vector<ComputeNote>* notes = v.vals && !v.vals->notes.empty() ? &v.vals->notes : nullptr;
    v.note_lines.assign(notes ? notes->size() : 0, {});
    auto noted = [&](const std::string& no) {
        if (!notes || (v.small_hidden && v.m->base)) return;
        for (u32 i = 0; i < notes->size(); ++i) {
            const ComputeNote& n = (*notes)[i];
            if (n.block_no != no) continue;
            for (const std::string& p : n.text) {
                if (p.starts_with(' ')) v.note_lines[i].push_back(p);
                else
                    for (std::string& l : wrap_words(p, v.note_cols ? v.note_cols : 100)) v.note_lines[i].push_back(std::move(l));
            }
            v.lines.push_back({ComputeView::Line::kNoteTitle, 0, i});
            for (u32 k = 0; k < v.note_lines[i].size(); ++k) v.lines.push_back({ComputeView::Line::kNote, i, k});
        }
    };
    auto any_noted = [&](const std::string& no) { return notes && !(v.small_hidden && v.m->base) && std::ranges::any_of(*notes, [&](const ComputeNote& n) { return n.block_no == no; }); };
    const int roof_at = std::atoi(v.m->roof_no.c_str());
    bool memmed = !v.m->mem;
    auto mem = [&] {  // (block 3: its picture, then its table)
        if (!v.lines.empty()) v.lines.push_back({ComputeView::Line::kGap, 0, 0});
        v.lines.push_back({ComputeView::Line::kMemTitle, 0, 0});
        for (u32 i = 0; i < v.mem_rows; ++i) v.lines.push_back({ComputeView::Line::kMem, 0, i});
        memmed = true;
        block = "3";
    };
    bool roofed = !v.m->has_roof;
    auto roof = [&] {  // (block 4, between 3 and 5 as the report has it)
        if (!v.lines.empty()) v.lines.push_back({ComputeView::Line::kGap, 0, 0});
        v.lines.push_back({ComputeView::Line::kRoofTitle, 0, 0});
        for (u32 i = 0; i < kRoofRows; ++i) v.lines.push_back({ComputeView::Line::kRoof, 0, i});
        roofed = true;
        block = v.m->roof_no;
    };
    for (u32 t = 0; t < v.m->tables.size(); ++t) {
        const ComputeTable& tb = v.m->tables[t];
        const int no = std::atoi(tb.block_no.c_str());
        if (!memmed && no >= 3) mem();
        if (!roofed && no >= roof_at) roof();
        // (blocks 3 and 4 titled by their pictures, their tables under them)
        std::vector<u32> rows;
        if (v.small_hidden && v.m->base) {  // (only what changed)
            const std::string col = main_col(columns_of(*v.m, tb, v.vals.get()));
            for (const u32 k : tb.metrics)
                if (!change_of(v, v.m->metrics[k], col).small) rows.push_back(k);
            if (rows.empty()) continue;
        } else {
            rows = tb.metrics;
        }
        if (rows.empty() && !any_noted(tb.block_no) && !(no == roof_at && v.m->has_roof)) continue;  // (nothing of it for this kernel)
        const std::string b = no == 3 && v.m->mem ? std::string("3") : no == roof_at && v.m->has_roof ? v.m->roof_no : tb.block_no + " " + tb.block;
        if (b != block) {
            if (!v.lines.empty()) v.lines.push_back({ComputeView::Line::kGap, t, 0});
            v.lines.push_back({ComputeView::Line::kBlock, t, 0});
            block = b;
        }
        if (!rows.empty()) {
            if (!tb.sub.empty() && tb.sub != tb.block) v.lines.push_back({ComputeView::Line::kSub, t, 0});
            v.lines.push_back({ComputeView::Line::kHead, t, 0});
            for (const u32 k : rows) v.lines.push_back({ComputeView::Line::kRow, t, k});
        }
        if (t + 1 == v.m->tables.size() || v.m->tables[t + 1].block_no != tb.block_no) noted(tb.block_no);
    }
    if (!memmed) mem();
    if (!roofed) roof();
}

}  // namespace

namespace {

// The lines made again (the metrics left out changed), the cursor where it was if it is still there.
void remake(ComputeView& v) {
    const ComputeView::Line at = v.cur < v.lines.size() ? v.lines[v.cur] : ComputeView::Line{};
    make_lines(v);
    v.cur = first_row_of(v, 0);
    for (u32 i = 0; i < v.lines.size(); ++i)
        if (v.lines[i].kind == at.kind && v.lines[i].table == at.table && v.lines[i].metric == at.metric) {
            v.cur = i;
            break;
        }
    if (v.btop >= v.lines.size()) v.btop = v.lines.empty() ? 0 : static_cast<u32>(v.lines.size() - 1);
}

}  // namespace

i64 compute_base_kernel(const ComputeModel& m, u32 k) {
    if (!m.base || k >= m.kernels.size()) return -2;
    const i32 b = m.kernels[k].base;
    if (b < 0 || static_cast<size_t>(b) >= m.base->kernels.size()) return -2;
    return m.base->kernels[static_cast<size_t>(b)].uuid;
}

void compute_set_values(ComputeView& v, u32 kernel, std::shared_ptr<const ComputeValues> vals, std::shared_ptr<const ComputeValues> base) {
    v.vals = std::move(vals);
    v.base_vals = std::move(base);
    v.vals_kernel = kernel;
    if (v.m && ((v.small_hidden && v.m->base) || !v.note_lines.empty() || (v.vals && !v.vals->notes.empty()))) remake(v);  // (a kernel's own notes are among the lines)
}

void compute_start(ComputeView& v, std::shared_ptr<const ComputeModel> m) {
    v.m = std::move(m);
    v.base_vals = v.m->base ? v.m->base->all : nullptr;
    v.vals = v.m->all;
    v.kernel = v.vals_kernel = 0;
    v.ktop = v.btop = v.cur = 0;
    v.roof_type = 0, v.roof_level = -1;
    v.mem_item = 0;
    make_lines(v);
    v.cur = first_row_of(v, 0);
    v.message.clear();
    if (!v.m->mem_note.empty()) v.message = v.m->mem_note;
}

void compute_mem_rows(ComputeView& v, u32 rows) {
    if (rows == v.mem_rows || !v.m) return;
    const ComputeView::Line at = v.cur < v.lines.size() ? v.lines[v.cur] : ComputeView::Line{};
    const i64 top = static_cast<i64>(v.btop) + (v.btop > static_cast<u32>(std::max<i64>(v.mem_line(), 0)) ? static_cast<i64>(rows) - static_cast<i64>(v.mem_rows) : 0);
    v.mem_rows = rows;
    make_lines(v);
    for (u32 i = 0; i < v.lines.size(); ++i)
        if (v.lines[i].kind == at.kind && v.lines[i].table == at.table && v.lines[i].metric == at.metric) {
            v.cur = i;
            break;
        }
    v.btop = static_cast<u32>(std::clamp<i64>(top, 0, v.lines.empty() ? 0 : static_cast<i64>(v.lines.size()) - 1));
}

std::unordered_map<std::string, MemValue> compute_mem_values(const ComputeView& v) {
    std::unordered_map<std::string, MemValue> out;
    if (!v.m || !v.m->mem) return out;
    auto put = [&](const MemMetric& mm) {
        const auto it = v.m->by_id.find(mm.metric_id);
        if (it == v.m->by_id.end()) return;
        const ComputeMetric& mt = v.m->metrics[it->second];
        const auto* vs = values_of(v.vals.get(), mt.uuid);
        double val = value_in(vs, "Value");
        if (!std::isfinite(val)) val = value_in(vs, "Avg");
        if (!std::isfinite(val) && vs && !vs->empty()) val = vs->front().second;
        if (!std::isfinite(val)) return;
        MemValue mv;
        const bool pct = mt.unit == "Pct" || mt.unit == "%" || mt.unit == "pct" || mt.unit == "Percent";
        if (pct) {
            char b[32];
            std::snprintf(b, sizeof b, "%.1f%%", val);
            mv.text = b;
        } else {
            mv.text = value_text(val) + (mt.unit.empty() ? "" : " " + mt.unit);
        }
        if (mm.bar) mv.frac = std::clamp(val / 100, 0.0, 1.0);
        out[mm.metric_id] = mv;
    };
    for (const MemBlock& b : v.m->mem->blocks)
        for (const MemMetric& mm : b.content) put(mm);
    for (const MemArrow& a : v.m->mem->arrows) put(a.m);
    return out;
}

void compute_layout(ComputeView& v, TextBox& box, Font& font, u32 cols, u32 rows, u32 ink_number) {
    const ComputeModel& m = *v.m;
    v.cols = cols;
    if (const u32 w = std::clamp<u32>(cols > 8 ? cols - 8 : 1, 20, 120); w != v.note_cols) {  // (the notes wrapped to the tab)
        v.note_cols = w;
        if (!v.note_lines.empty()) remake(v);
    }
    auto put = [&](u32 r, u32 c, std::string_view s, u32 ink, u32 style = 0) { return c < cols ? box.put(font, r, c, s, ink, style) : c; };
    auto lit = [&](u32 r, u32 c0, u32 c1) {
        if (r >= rows) return;  // (a pane with fewer rows than the heading and its lines)
        for (u32 x = c0; x < c1 && x < cols; ++x) box.cells[static_cast<size_t>(r) * cols + x] |= kCellSelected;
    };
    // The heading.
    std::string top = "Compute: " + (m.workload.empty() ? std::string("(no name)") : m.workload);
    if (m.base) top += " against " + (m.base->workload.empty() ? std::string("(no name)") : m.base->workload);
    u32 e = put(0, 1, fit_text(top, cols > 2 ? cols - 2 : 1), 0, Font::kBold);
    std::string gpu;
    for (const std::string* s : {&m.gpu, &m.arch, &m.partition})
        if (!s->empty()) gpu += (gpu.empty() ? "" : " \xC2\xB7 ") + *s;
    if (!m.rocm.empty()) gpu += (gpu.empty() ? "" : " \xC2\xB7 ") + (m.runtime + " " + m.rocm);
    if (!m.tool.empty()) gpu += (gpu.empty() ? "" : " \xC2\xB7 ") + (m.tool_name + " " + m.tool);
    if (e + 3 < cols) put(0, e + 3, fit_text(gpu, cols - e - 3), kInkMuted);
    std::string counts = commas(m.kernels.size() - 1) + (m.kernels.size() == 2 ? " kernel" : " kernels") + " \xC2\xB7 " + commas(m.dispatches) + (m.dispatches == 1 ? " dispatch" : " dispatches") + " \xC2\xB7 " + duration(m.total) + " on the GPU";
    if (m.base) {
        counts += " \xC2\xB7 baseline " + duration(m.base->total);
        if (const std::string pc = pct_text(time_pct(m.base->total, m.total)); !pc.empty()) counts += " (" + pc + ")";
        if (m.base_only) counts += " \xC2\xB7 " + commas(m.base_only) + (m.base_only == 1 ? " kernel" : " kernels") + " only in the baseline";
    } else if (m.workloads > 1) {
        counts += " \xC2\xB7 workload " + std::to_string(m.shown_row + 1) + " of " + std::to_string(m.workloads);
    }
    e = put(1, 1, fit_text(counts, cols > 2 ? cols - 2 : 1), kInkMuted);
    if (m.schema_unknown && e + 3 < cols) put(1, e + 3, fit_text("schema " + m.schema + ", newer than this reader: what it knows is shown", cols - e - 3), kInkDiagnostic);

    // The kernel list.
    const u32 room = rows > 8 ? rows - 8 : 1;
    v.list_n = static_cast<u32>(std::min<size_t>(m.kernels.size(), std::max<u32>(3, room / 3)));
    if (v.kernel < v.ktop) v.ktop = v.kernel;
    if (v.kernel >= v.ktop + v.list_n) v.ktop = v.kernel - v.list_n + 1;
    const u32 hr = 3;
    v.list_r0 = hr + 1;
    // (share, the kernel's name in what room is left, then the times; least
    // and most left out when the name would have fewer than 30 cells)
    constexpr u32 kTime = 10, kCount = 10, kNameLeast = 30;
    const u32 c_share = 1, c_name = c_share + kShareBar + 9;
    const bool cmp = m.base != nullptr;  // (compared: the baseline's total and the change in place of least and most)
    const bool extremes = cols > c_name + kNameLeast + 5 * (kTime + 2);
    const u32 times = (extremes || cmp ? 4 : 2) * (kTime + 2) + kCount + 2;
    const u32 name_w = cols > c_name + times + 1 ? cols - c_name - times - 1 : 8;
    const u32 c_n = c_name + name_w + 2, c_total = c_n + kCount + 2, c_mean = c_total + kTime + 2, c_least = c_mean + kTime + 2, c_most = c_least + kTime + 2;
    put(hr, c_share, "share", kInkMuted), put(hr, c_name, "kernel", kInkMuted);
    put(hr, c_n, pad_left("dispatches", kCount), kInkMuted);
    put(hr, c_total, pad_left("total", kTime), kInkMuted), put(hr, c_mean, pad_left("mean", kTime), kInkMuted);
    if (cmp) put(hr, c_least, pad_left("baseline", kTime), kInkMuted), put(hr, c_most, pad_left("change", kTime), kInkMuted);
    else if (extremes) put(hr, c_least, pad_left("least", kTime), kInkMuted), put(hr, c_most, pad_left("most", kTime), kInkMuted);
    for (u32 i = 0; i < v.list_n && v.ktop + i < m.kernels.size(); ++i) {
        const u32 r = v.list_r0 + i, k = v.ktop + i;
        const ComputeKernel& kn = m.kernels[k];
        const double share = m.total > 0 ? kn.total / m.total : 0;
        if (k > 0) {
            put(r, c_share, bar(share, kShareBar), kInkAccent);
            char pc[16];
            std::snprintf(pc, sizeof pc, "%5.1f%%", share * 100);
            put(r, c_share + kShareBar + 1, pc, ink_number);
        }
        put(r, c_name, fit_text(kn.name, name_w), k == 0 ? kInkMuted : 0, k == v.kernel ? Font::kBold : 0);
        put(r, c_n, pad_left(commas(kn.dispatches), kCount), ink_number);
        put(r, c_total, pad_left(duration(kn.total), kTime), ink_number), put(r, c_mean, pad_left(duration(kn.mean), kTime), ink_number);
        if (cmp) {
            const ComputeModel& b = *m.base;
            const bool there = kn.base >= 0 && static_cast<size_t>(kn.base) < b.kernels.size();
            const double before = k == 0 ? b.total : there ? b.kernels[static_cast<size_t>(kn.base)].total : NAN;
            put(r, c_least, pad_left(std::isfinite(before) ? duration(before) : std::string("none"), kTime), std::isfinite(before) ? ink_number : kInkMuted);
            const double pc = std::isfinite(before) ? time_pct(before, kn.total) : NAN;
            put(r, c_most, pad_left(pct_text(pc), kTime), std::isfinite(pc) && std::fabs(pc) < v.small_pct ? kInkMuted : kInkAccent);
        } else if (extremes) {
            put(r, c_least, pad_left(std::isfinite(kn.least) ? duration(kn.least) : "", kTime), ink_number);
            put(r, c_most, pad_left(std::isfinite(kn.most) ? duration(kn.most) : "", kTime), ink_number);
        }
        if (k == v.kernel) lit(r, 0, cols);
    }
    const u32 rule = v.list_r0 + v.list_n;
    {
        std::string s;
        for (u32 x = 0; x < cols; ++x) s += "\xE2\x94\x80";
        put(rule, 0, s, kInkMuted);
    }

    // The blocks.
    v.blocks_r0 = rule + 1;
    v.blocks_n = rows > v.blocks_r0 + 1 ? rows - 1 - v.blocks_r0 : 0;
    if (v.cur < v.btop) v.btop = v.cur;
    if (v.blocks_n && v.cur >= v.btop + v.blocks_n) v.btop = v.cur - v.blocks_n + 1;
    if (v.on_mem() && v.cur + v.mem_rows + 1 > v.btop + v.blocks_n) v.btop = std::min(v.cur, v.cur + v.mem_rows + 1 - std::min(v.blocks_n, v.cur + v.mem_rows + 1));
    if (v.on_roof() && v.cur + kRoofRows + 1 > v.btop + v.blocks_n) v.btop = std::min(v.cur, v.cur + kRoofRows + 1 - std::min(v.blocks_n, v.cur + kRoofRows + 1));  // (the picture whole, if it fits)
    // (Each table's columns, as wide as what they hold.)
    struct Widths {
        u32 name = 6;
        std::vector<std::string> cols;
        std::vector<u32> w;
        std::string main;                 // (compared: the column the change is of)
        u32 wb = 0, wc = 0, wp = 0;       // (compared: baseline, change, change %)
    };
    auto change_cell = [](const std::string& col, const Change& c) {
        if (!std::isfinite(c.before) || !std::isfinite(c.after)) return std::string();
        if (c.after == c.before || (std::isfinite(c.pct) && std::fabs(c.pct) < 0.05)) return std::string("0");  // (none, or a rounding's: nothing to read)
        return (c.after >= c.before ? "+" : "\xE2\x88\x92") + cell_text(col, std::fabs(c.after - c.before));
    };
    std::unordered_map<u32, Widths> widths;
    auto widths_of = [&](u32 t) -> const Widths& {
        auto [it, fresh] = widths.try_emplace(t);
        Widths& wd = it->second;
        if (!fresh) return wd;
        const ComputeTable& tb = m.tables[t];
        wd.cols = columns_of(m, tb, v.vals.get());
        wd.w.assign(wd.cols.size(), 0);
        for (size_t c = 0; c < wd.cols.size(); ++c) wd.w[c] = width_of(wd.cols[c]);
        for (const u32 k : tb.metrics) {
            wd.name = std::max(wd.name, std::min(kNameMost, width_of(m.metrics[k].name)));
            const auto* vs = values_of(v.vals.get(), m.metrics[k].uuid);
            for (size_t c = 0; c < wd.cols.size(); ++c) {
                const u32 n = width_of(cell_text(wd.cols[c], value_in(vs, wd.cols[c])));
                wd.w[c] = std::max(wd.w[c], wd.cols[c] == kPercentOfPeak ? n + kBar + 1 : n);
            }
        }
        if (m.base) {
            wd.main = main_col(wd.cols);
            wd.wb = width_of("Baseline"), wd.wc = width_of("Change"), wd.wp = width_of("Change %");
            for (const u32 k : tb.metrics) {
                const Change c = change_of(v, m.metrics[k], wd.main);
                wd.wb = std::max(wd.wb, width_of(std::isfinite(c.before) ? cell_text(wd.main, c.before) : std::string("none")));
                wd.wc = std::max(wd.wc, width_of(change_cell(wd.main, c)));
                wd.wp = std::max(wd.wp, width_of(pct_text(c.pct)));
            }
        }
        return wd;
    };
    for (u32 i = 0; i < v.blocks_n && v.btop + i < v.lines.size(); ++i) {
        const u32 r = v.blocks_r0 + i, li = v.btop + i;
        const ComputeView::Line& l = v.lines[li];
        const bool note = l.kind == ComputeView::Line::kNoteTitle || l.kind == ComputeView::Line::kNote;
        const ComputeTable& tb = m.tables[note ? 0 : l.table];
        switch (l.kind) {
            case ComputeView::Line::kGap: break;
            case ComputeView::Line::kNoteTitle: {
                if (!v.vals || l.metric >= v.vals->notes.size()) break;
                static constexpr const char* kMark[] = {"\xC2\xB7", "\xE2\x9C\x93", "!", "\xE2\x9C\x97", "\xE2\x86\x92"};  // (said, good, a warning, wrong, advice)
                const ComputeNote& n = v.vals->notes[l.metric];
                const u32 ink = n.kind == ComputeNote::kWrong || n.kind == ComputeNote::kWarning ? kInkDiagnostic : n.kind == ComputeNote::kAdvice ? kInkAccent : kInkMuted;
                put(r, 3, kMark[n.kind], ink);
                put(r, 5, fit_text(n.title, cols > 6 ? cols - 6 : 1), 0, Font::kBold);
                if (li == v.cur && v.blocks) lit(r, 2, cols);
                else if (li == v.cur) put(r, 1, "\xE2\x96\xB8", kInkAccent);
                break;
            }
            case ComputeView::Line::kNote:
                if (l.table < v.note_lines.size() && l.metric < v.note_lines[l.table].size()) put(r, 5, fit_text(v.note_lines[l.table][l.metric], cols > 6 ? cols - 6 : 1), kInkMuted);
                break;
            case ComputeView::Line::kRoofTitle: {
                const u32 e2 = put(r, 1, m.roof_no + ". Roofline", 0, Font::kBold);
                std::string what = compute_roof_types(m) ? compute_roof_type(m, v.roof_type) : std::string("no ceilings");
                if (m.roof.plots.empty()) what += " \xC2\xB7 " + (v.roof_level < 0 ? std::string("every level") : std::string(kRoofLevels[v.roof_level]));
                put(r, e2 + 3, fit_text(what, cols > e2 + 4 ? cols - e2 - 4 : 1), kInkMuted);
                if (li == v.cur && v.blocks) lit(r, 0, cols);
                else if (li == v.cur) put(r, 0, "\xE2\x96\xB8", kInkAccent);
                break;
            }
            case ComputeView::Line::kMemTitle: {
                const u32 e2 = put(r, 1, "3. Memory Chart", 0, Font::kBold);
                put(r, e2 + 3, fit_text(m.mem->description, cols > e2 + 4 ? cols - e2 - 4 : 1), kInkMuted);
                if (li == v.cur && v.blocks) lit(r, 0, cols);
                else if (li == v.cur) put(r, 0, "\xE2\x96\xB8", kInkAccent);
                break;
            }
            case ComputeView::Line::kMem:
                if (l.metric == std::min<u32>(v.mem_rows / 2, 3) && (!v.mem_drawn || !v.mem_error.empty())) {
                    const std::string s = v.mem_error.empty() ? std::string("Drawing the memory chart\xE2\x80\xA6") : v.mem_error;
                    put(r, cols > width_of(s) ? (cols - width_of(s)) / 2 : 0, s, v.mem_error.empty() ? kInkMuted : kInkDiagnostic);
                }
                break;
            case ComputeView::Line::kRoof:
                if (l.metric == kRoofRows / 2 && (!v.roof_drawn || !v.roof_error.empty())) {
                    const std::string s = v.roof_error.empty() ? std::string("Drawing the roofline\xE2\x80\xA6") : v.roof_error;
                    put(r, cols > width_of(s) ? (cols - width_of(s)) / 2 : 0, s, v.roof_error.empty() ? kInkMuted : kInkDiagnostic);
                }
                break;
            case ComputeView::Line::kBlock: put(r, 1, fit_text(tb.block_no + ". " + tb.block, cols > 2 ? cols - 2 : 1), 0, Font::kBold); break;
            case ComputeView::Line::kSub: put(r, 3, fit_text(tb.sub, cols > 4 ? cols - 4 : 1), kInkMuted, Font::kBold); break;
            case ComputeView::Line::kHead: {
                const Widths& wd = widths_of(l.table);
                u32 x = 3;
                put(r, x, "Metric", kInkMuted);
                x += wd.name + 2;
                for (size_t c = 0; c < wd.cols.size(); ++c) {
                    put(r, x, pad_left(wd.cols[c], wd.w[c]), kInkMuted);
                    x += wd.w[c] + 2;
                }
                if (m.base) {
                    put(r, x, pad_left("Baseline", wd.wb), kInkMuted), x += wd.wb + 2;
                    put(r, x, pad_left("Change", wd.wc), kInkMuted), x += wd.wc + 2;
                    put(r, x, pad_left("Change %", wd.wp), kInkMuted), x += wd.wp + 2;
                }
                put(r, x, "Unit", kInkMuted);
                break;
            }
            case ComputeView::Line::kRow: {
                const Widths& wd = widths_of(l.table);
                const ComputeMetric& mt = m.metrics[l.metric];
                const auto* vs = values_of(v.vals.get(), mt.uuid);
                u32 x = 3;
                put(r, x, fit_text(mt.name, wd.name), 0);
                x += wd.name + 2;
                for (size_t c = 0; c < wd.cols.size(); ++c) {
                    const double val = value_in(vs, wd.cols[c]);
                    const std::string s = cell_text(wd.cols[c], val);
                    if (wd.cols[c] == kPercentOfPeak && !s.empty()) {
                        put(r, x, bar(val / 100, kBar), kInkAccent);
                        put(r, x + wd.w[c] - width_of(s), s, ink_number);
                    } else {
                        put(r, x + wd.w[c] - width_of(s), s, ink_number);
                    }
                    x += wd.w[c] + 2;
                }
                const std::string *w = said_of(v.vals.get(), mt.uuid), *was = said_before(v, mt);
                if (w || was) {  // (words go over the columns, the baseline's after them where they are others)
                    x = put(r, 3 + wd.name + 2, fit_text(w ? *w : std::string("none"), cols > wd.name + 6 ? cols - wd.name - 6 : 1), w ? 0 : kInkMuted) + 2;
                    if (m.base && (!w || !was || *w != *was) && x + 12 < cols) x = put(r, x, fit_text("baseline " + (was ? *was : std::string("none")), cols - x - 1), kInkMuted) + 2;
                } else if (m.base) {  // the baseline's, and the change (a small one muted)
                    const Change ch = change_of(v, mt, wd.main);
                    const std::string b = std::isfinite(ch.before) ? cell_text(wd.main, ch.before) : std::string("none");
                    put(r, x + wd.wb - width_of(b), b, std::isfinite(ch.before) ? ink_number : kInkMuted), x += wd.wb + 2;
                    const std::string d = change_cell(wd.main, ch), pc = pct_text(ch.pct);
                    put(r, x + wd.wc - width_of(d), d, ch.small ? kInkMuted : ink_number), x += wd.wc + 2;
                    put(r, x + wd.wp - width_of(pc), pc, ch.small ? kInkMuted : kInkAccent, ch.small ? 0 : Font::kBold), x += wd.wp + 2;
                }
                put(r, x, mt.unit, kInkMuted);
                if (li == v.cur) {
                    if (v.blocks) lit(r, 2, std::min(cols, x + std::max<u32>(4, width_of(mt.unit)) + 1));
                    else put(r, 1, "\xE2\x96\xB8", kInkAccent);
                }
                break;
            }
        }
    }
    if (m.metrics.empty() && v.blocks_n) put(v.blocks_r0, 1, "No metrics in it", kInkMuted);

    // The bottom row: the chosen kernel, the cursor's block and metric.
    std::string where = "kernel " + std::to_string(v.kernel) + " of " + std::to_string(m.kernels.size() - 1) + " " + m.kernels[v.kernel].name;
    if (v.kernel == 0) where = "all kernels";
    if (v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kRow) {
        const ComputeView::Line& l = v.lines[v.cur];
        where += " \xC2\xB7 " + m.tables[l.table].block_no + " " + m.tables[l.table].block + " \xC2\xB7 " + m.metrics[l.metric].id;
    }
    if (v.on_roof()) where += " \xC2\xB7 " + m.roof_no + " Roofline";
    if (v.on_mem() && !m.mem->items.empty()) where += " \xC2\xB7 3 Memory Chart \xC2\xB7 " + m.mem->item_name(m.mem->items[static_cast<size_t>(std::clamp<i32>(v.mem_item, 0, static_cast<i32>(m.mem->items.size()) - 1))]);
    if (m.base && v.small_hidden) where += " \xC2\xB7 only changes of " + value_text(v.small_pct) + "% or more";
    if (m.base && v.kernel > 0 && m.kernels[v.kernel].base < 0) where += " \xC2\xB7 not in the baseline";
    if (v.vals_kernel != v.kernel) where += " \xC2\xB7 reading its values\xE2\x80\xA6";
    e = put(rows - 1, 1, fit_text(where, cols > 2 ? cols - 2 : 1), kInkMuted);
    if (!v.message.empty() && e + 3 + width_of(v.message) < cols) put(rows - 1, cols - 1 - width_of(v.message), v.message, kInkMuted);
}

std::vector<std::string> compute_desc(const ComputeView& v, u32 width) {
    if (!v.desc || !v.m || v.cur >= v.lines.size()) return {};
    const ComputeMetric* found = nullptr;
    if (v.lines[v.cur].kind == ComputeView::Line::kRow) found = &v.m->metrics[v.lines[v.cur].metric];
    else if (v.on_mem() && v.mem_item >= 0 && static_cast<size_t>(v.mem_item) < v.m->mem->items.size()) {
        const auto it = v.m->by_id.find(v.m->mem->item_metric(v.m->mem->items[static_cast<size_t>(v.mem_item)]).metric_id);
        if (it != v.m->by_id.end()) found = &v.m->metrics[it->second];
    }
    if (!found) return {};
    const ComputeMetric& mt = *found;
    std::vector<std::string> out{mt.id + " " + mt.name};
    for (std::string& l : wrap_words(mt.desc.empty() ? std::string("No description in the database") : mt.desc, std::min(width, kDescWidth))) out.push_back(std::move(l));
    return out;
}

ComputeAct compute_key(ComputeView& v, const SDL_KeyboardEvent& k) {
    ComputeAct a;
    if (!v.m || (k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI))) return a;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, ctrl = (k.mod & SDL_KMOD_CTRL) != 0;
    a.kind = ComputeAct::kTook;
    const i64 page = std::max<u32>(1, v.blocks ? v.blocks_n : v.list_n);
    auto move = [&](i64 by) {
        if (v.blocks) step(v, by);
        else choose(v, static_cast<i64>(v.kernel) + by, a);
    };
    if (ctrl) {
        switch (k.key) {
            case SDLK_D: move(page / 2); return a;
            case SDLK_U: move(-page / 2); return a;
            case SDLK_F: move(page); return a;
            case SDLK_B: move(-page); return a;
            default: a.kind = ComputeAct::kNotMine; return a;
        }
    }
    if (k.key == SDLK_ESCAPE) {
        if (!v.desc && !v.g) return a.kind = ComputeAct::kNotMine, a;
        v.desc = v.g = false;
        return a;
    }
    v.message.clear();
    if (v.g) {
        v.g = false;
        if (k.key == SDLK_G && !shift) {
            if (v.blocks) v.cur = first_row_of(v, 0), v.btop = 0;
            else choose(v, 0, a);
        }
        return a;
    }
    if (k.key >= SDLK_0 && k.key <= SDLK_9 && !shift) {
        const std::string no(1, static_cast<char>('0' + (k.key - SDLK_0)));
        if (!jump(v, no)) v.message = "No block " + no;
        return a;
    }
    // On the memory chart: j/k its metrics and arrows, Enter its metric's row in block 3's table.
    if (v.blocks && v.on_mem()) {
        const i32 n = static_cast<i32>(v.m->mem->items.size());
        switch (k.key) {
            case SDLK_J: case SDLK_DOWN: v.mem_item = std::min(n - 1, v.mem_item + 1); return a;
            case SDLK_K:
                if (shift) break;
                v.mem_item = std::max(0, v.mem_item - 1);
                return a;
            case SDLK_UP: v.mem_item = std::max(0, v.mem_item - 1); return a;
            case SDLK_RETURN: case SDLK_KP_ENTER: {
                if (v.mem_item < 0 || v.mem_item >= n) return a;
                const std::string id = v.m->mem->item_metric(v.m->mem->items[static_cast<size_t>(v.mem_item)]).metric_id;
                for (u32 i = 0; i < v.lines.size(); ++i)
                    if (v.lines[i].kind == ComputeView::Line::kRow && v.m->metrics[v.lines[i].metric].id == id) {
                        v.cur = i;
                        return a;
                    }
                v.message = "No row for " + id + " in block 3";
                return a;
            }
            default: break;
        }
    }
    // On the roofline: j/k its kernels, l the level of points shown, t the data type.
    if (v.blocks && v.on_roof()) {
        switch (k.key) {
            case SDLK_J: case SDLK_DOWN: choose(v, static_cast<i64>(v.kernel) + 1, a); return a;
            case SDLK_K:
                if (shift) break;
                choose(v, static_cast<i64>(v.kernel) - 1, a);
                return a;
            case SDLK_UP: choose(v, static_cast<i64>(v.kernel) - 1, a); return a;
            case SDLK_L:
                if (v.m->roof.plots.empty()) v.roof_level = v.roof_level >= 4 ? -1 : v.roof_level + 1;
                return a;
            case SDLK_T:
                if (const u32 n = compute_roof_types(*v.m)) v.roof_type = (v.roof_type + 1) % n;
                return a;
            default: break;
        }
    }
    switch (k.key) {
        case SDLK_TAB: v.blocks = !v.blocks; return a;
        case SDLK_J: case SDLK_DOWN: move(1); return a;
        case SDLK_K:
            if (shift) {
                v.desc = !v.desc && v.blocks;
                return a;
            }
            move(-1);
            return a;
        case SDLK_UP: move(-1); return a;
        case SDLK_PAGEDOWN: move(page); return a;
        case SDLK_PAGEUP: move(-page); return a;
        case SDLK_G:
            if (!shift) {
                v.g = true;
                return a;
            }
            if (v.blocks) {
                for (size_t i = v.lines.size(); i-- > 0;)
                    if (stop_at(v.lines[i])) {
                        v.cur = static_cast<u32>(i);
                        break;
                    }
            } else {
                choose(v, static_cast<i64>(v.m->kernels.size()) - 1, a);
            }
            return a;
        case SDLK_RIGHTBRACKET: next_block(v, 1); v.blocks = true; return a;
        case SDLK_LEFTBRACKET: next_block(v, -1); v.blocks = true; return a;
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (const ComputeNote* n = note_at(v); n && v.blocks && !n->file.empty()) {
                a.kind = ComputeAct::kSource, a.text = n->file, a.line = n->line;
                return a;
            }
            v.blocks = !v.blocks;
            return a;
        case SDLK_Y:
            a.kind = ComputeAct::kCopy;
            if (v.blocks && v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kRow) a.text = row_text(v, v.cur);
            else if (v.blocks && v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kNoteTitle) a.text = note_text(v, v.lines[v.cur].metric);
            else a.text = v.m->kernels[v.kernel].full;
            return a;
        case SDLK_BACKSPACE: a.kind = ComputeAct::kTables; return a;
        case SDLK_B:  // "Compare with a workload…"
            if (shift) break;
            a.kind = ComputeAct::kCompare;
            return a;
        case SDLK_T:  // (compared) only what changed, or everything
            if (shift || !v.m->base) break;
            v.small_hidden = !v.small_hidden;
            remake(v);
            if (v.small_hidden && std::ranges::none_of(v.lines, [](const ComputeView::Line& l) { return l.kind == ComputeView::Line::kRow; }))
                v.message = "Nothing changed by " + value_text(v.small_pct) + "% or more";
            return a;
        default: break;
    }
    if ((k.key >= SDLK_A && k.key <= SDLK_Z) || k.key == SDLK_SPACE) return a;  // (nobody's here)
    a.kind = ComputeAct::kNotMine;
    return a;
}

ComputeAct compute_click(ComputeView& v, u32 row, u32 clicks) {
    ComputeAct a;
    if (!v.m) return a;
    a.kind = ComputeAct::kTook;
    if (row >= v.list_r0 && row < v.list_r0 + v.list_n) {
        v.blocks = false;
        choose(v, static_cast<i64>(v.ktop) + (row - v.list_r0), a);
        if (clicks == 2) v.blocks = true;
    } else if (row >= v.blocks_r0 && row < v.blocks_r0 + v.blocks_n) {
        const u32 li = v.btop + (row - v.blocks_r0);
        if (li < v.lines.size() && (v.lines[li].kind == ComputeView::Line::kRow || v.lines[li].kind == ComputeView::Line::kNoteTitle)) v.cur = li, v.blocks = true;
        if (li < v.lines.size() && v.lines[li].kind == ComputeView::Line::kNote) v.cur = li - v.lines[li].metric - 1, v.blocks = true;  // (its title)
        if (li < v.lines.size() && (v.lines[li].kind == ComputeView::Line::kMemTitle || v.lines[li].kind == ComputeView::Line::kMem)) {
            for (u32 i = li + 1; i-- > 0;)
                if (v.lines[i].kind == ComputeView::Line::kMemTitle) {
                    v.cur = i, v.blocks = true;
                    break;
                }
        }
        if (li < v.lines.size() && (v.lines[li].kind == ComputeView::Line::kRoofTitle || v.lines[li].kind == ComputeView::Line::kRoof)) {
            for (u32 i = li + 1; i-- > 0;)
                if (v.lines[i].kind == ComputeView::Line::kRoofTitle) {
                    v.cur = i, v.blocks = true;
                    break;
                }
        }
        if (clicks == 2) v.desc = !v.desc;
    }
    return a;
}

void compute_wheel(ComputeView& v, u32 row, i64 lines) {
    if (!v.m) return;
    if (row < v.blocks_r0) {
        const i64 most = static_cast<i64>(v.m->kernels.size()) - v.list_n;
        v.ktop = static_cast<u32>(std::clamp<i64>(static_cast<i64>(v.ktop) + lines, 0, std::max<i64>(0, most)));
        return;
    }
    const i64 most = static_cast<i64>(v.lines.size()) - v.blocks_n;
    v.btop = static_cast<u32>(std::clamp<i64>(static_cast<i64>(v.btop) + lines, 0, std::max<i64>(0, most)));
    // (The cursor kept on show.)
    if (v.cur < v.btop) v.cur = first_row_of(v, v.btop);
    if (v.blocks_n && v.cur >= v.btop + v.blocks_n)
        for (u32 i = v.btop + v.blocks_n; i-- > v.btop;)
            if (stop_at(v.lines[i])) {
                v.cur = i;
                break;
            }
}

std::string compute_dump(const ComputeView& v, std::string_view what) {
    if (!v.m) return "no compute view";
    const ComputeModel& m = *v.m;
    if (what == "desc") {
        const std::vector<std::string> d = compute_desc(v, 1000);
        std::string out;
        for (const std::string& l : d) out += (out.empty() ? "" : " / ") + l;
        return out.empty() ? "no description shown" : out;
    }
    if (what == "chart" || what == "chart items") {
        if (!m.mem) return "no memory chart" + (m.mem_note.empty() ? std::string() : ": " + m.mem_note);
        const MemLayout& l = *m.mem;
        const auto vals = compute_mem_values(v);
        auto said = [&](const MemLayout::Item& it) {
            const MemMetric& mm = l.item_metric(it);
            const auto f = vals.find(mm.metric_id);
            return l.item_name(it) + " " + (f == vals.end() ? std::string("\xE2\x80\x94") : f->second.text);
        };
        std::string out = "memory chart " + l.description + " | blocks " + std::to_string(l.blocks.size()) + " arrows " + std::to_string(l.arrows.size()) + " items " + std::to_string(l.items.size());
        if (what == "chart items") {
            for (const MemLayout::Item& it : l.items) out += " | " + said(it);
            return out;
        }
        if (v.mem_item >= 0 && static_cast<size_t>(v.mem_item) < l.items.size()) out += " | chosen " + said(l.items[static_cast<size_t>(v.mem_item)]);
        return out;
    }
    if (what == "blocks") {
        std::string out;
        for (const ComputeView::Line& l : v.lines) {
            if (l.kind == ComputeView::Line::kMemTitle) out += (out.empty() ? "" : " | ") + std::string("3 Memory Chart");
            if (l.kind == ComputeView::Line::kRoofTitle) out += (out.empty() ? "" : " | ") + m.roof_no + " Roofline";
            if (l.kind != ComputeView::Line::kHead) continue;
            const ComputeTable& t = m.tables[l.table];
            size_t shown = 0;  // (its metrics on show: all, unless only changes are)
            for (const ComputeView::Line& r : v.lines) shown += r.kind == ComputeView::Line::kRow && r.table == l.table;
            out += (out.empty() ? "" : " | ") + t.block_no + " " + t.block + (t.sub.empty() || t.sub == t.block ? "" : " / " + t.sub) + " " + std::to_string(shown);
        }
        return out.empty() ? "no blocks" : out;
    }
    if (what == "block") {
        if (v.cur >= v.lines.size() || v.lines[v.cur].kind != ComputeView::Line::kRow) return "no metric";
        const u32 t = v.lines[v.cur].table;
        std::string out = m.tables[t].block_no + " " + m.tables[t].block + " / " + m.tables[t].sub + " |";
        for (const std::string& c : columns_of(m, m.tables[t], v.vals.get())) out += " " + c + ",";
        if (out.back() == ',') out.pop_back();
        for (u32 i = 0; i < v.lines.size(); ++i)
            if (v.lines[i].kind == ComputeView::Line::kRow && v.lines[i].table == t) out += " | " + row_text(v, i);
        return out;
    }
    if (what == "notes") {  // (what is said of the chosen kernel, each under its block)
        std::string out;
        if (v.vals)
            for (u32 i = 0; i < v.vals->notes.size(); ++i) {
                std::string t = note_text(v, i);
                std::ranges::replace(t, '\n', ' ');
                out += (out.empty() ? "" : " | ") + v.vals->notes[i].block_no + " " + std::to_string(static_cast<int>(v.vals->notes[i].kind)) + " " + t;
            }
        return out.empty() ? "no notes" : out;
    }
    if (what == "kernels") {
        std::string out;
        for (const ComputeKernel& k : m.kernels) {
            char pc[16];
            std::snprintf(pc, sizeof pc, "%.1f%%", m.total > 0 ? k.total / m.total * 100 : 0.0);
            out += (out.empty() ? "" : " | ") + k.name + " " + commas(k.dispatches) + " " + duration(k.total) + " " + pc;
            if (m.base) {
                const bool there = k.base >= 0 && static_cast<size_t>(k.base) < m.base->kernels.size();
                const double before = &k == &m.kernels[0] ? m.base->total : there ? m.base->kernels[static_cast<size_t>(k.base)].total : NAN;
                out += std::isfinite(before) ? " was " + duration(before) + " " + pct_text(time_pct(before, k.total)) : std::string(" new");
            }
        }
        return out;
    }
    std::string out = "compute " + m.workload + " | " + m.gpu + " " + m.arch + " " + m.partition + (m.runtime.empty() ? std::string() : " | " + m.runtime + " " + m.rocm) + " | " + m.tool_name + " " + m.tool + (m.schema.empty() ? "" : " schema " + m.schema);
    if (m.schema_unknown) out += " (unknown)";
    out += " | kernels " + std::to_string(m.kernels.size() - 1) + " dispatches " + std::to_string(m.dispatches) + " " + duration(m.total);
    if (m.base) out += " | against " + m.base->workload + " " + duration(m.base->total) + " " + pct_text(time_pct(m.base->total, m.total)) + (m.base_only ? " | only in the baseline " + std::to_string(m.base_only) : "") + (v.small_hidden ? " | changes only" : "");
    else if (m.workloads > 1) out += " | workload " + std::to_string(m.shown_row + 1) + " of " + std::to_string(m.workloads);
    out += " | kernel " + m.kernels[v.kernel].name + (v.vals_kernel != v.kernel ? " (reading)" : "");
    out += std::string(" | ") + (v.blocks ? "blocks" : "list");
    if (v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kRow) out += " | at " + row_text(v, v.cur);
    if (v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kNoteTitle && v.vals) out += " | at note " + v.vals->notes[v.lines[v.cur].metric].title;
    if (v.on_roof()) out += " | at the roofline";
    if (v.on_mem()) out += " | at the memory chart";
    if (!v.message.empty()) out += " | " + v.message;
    return out;
}

}  // namespace blit
