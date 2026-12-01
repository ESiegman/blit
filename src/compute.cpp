#include "compute.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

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

u32 first_row_of(const ComputeView& v, size_t from) {
    for (size_t i = from; i < v.lines.size(); ++i)
        if (v.lines[i].kind == ComputeView::Line::kRow) return static_cast<u32>(i);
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
        while (j >= 0 && j < static_cast<i64>(v.lines.size()) && v.lines[static_cast<size_t>(j)].kind != ComputeView::Line::kRow) j += dir;
        if (j < 0 || j >= static_cast<i64>(v.lines.size())) break;
        i = j, --left;
    }
    v.cur = static_cast<u32>(i);
}

// The cursor to block `no`'s first metric, its title at the top.
bool jump(ComputeView& v, std::string_view no) {
    for (size_t i = 0; i < v.lines.size(); ++i) {
        const ComputeView::Line& l = v.lines[i];
        if (l.kind == ComputeView::Line::kBlock && v.m->tables[l.table].block_no == no) {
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
    while (i >= 0 && v.lines[static_cast<size_t>(i)].kind != ComputeView::Line::kBlock) --i;
    if (dir > 0) {
        for (size_t j = static_cast<size_t>(std::max<i64>(i, 0)) + 1; j < v.lines.size(); ++j)
            if (v.lines[j].kind == ComputeView::Line::kBlock) {
                v.cur = first_row_of(v, j), v.btop = static_cast<u32>(j);
                return;
            }
    } else {
        for (i64 j = i - 1; j >= 0; --j)
            if (v.lines[static_cast<size_t>(j)].kind == ComputeView::Line::kBlock) {
                v.cur = first_row_of(v, static_cast<size_t>(j)), v.btop = static_cast<u32>(j);
                return;
            }
    }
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
    if (!mt.unit.empty()) out += " " + mt.unit;
    return out;
}

}  // namespace

bool compute_is(const SqlTable& objects) {
    for (u64 r = 0; r < objects.rows(); ++r)
        if (objects.cell(r, 0) == "compute_metadata") return true;
    return false;
}

std::unique_ptr<ComputeModel> compute_load(SqlDb& db, std::stop_token stop, std::string* why) {
    auto m = std::make_unique<ComputeModel>();
    if (auto t = ask(db, "SELECT compute_version, schema_version FROM compute_metadata LIMIT 1", stop, why); t && t->rows()) {
        m->tool = t->cell(0, 0), m->schema = t->cell(0, 1);
        m->schema_unknown = !m->schema.empty() && std::atoi(m->schema.c_str()) != kSchemaMajor;
    } else if (!t) {
        return nullptr;
    }
    // The first workload (several: `analyze -p A -p B`, compared in a later stage).
    auto w = ask(db,
                 "SELECT workload_id, name, json_extract(sys_info_extdata, '$.gpu_model'), json_extract(sys_info_extdata, '$.gpu_arch'), "
                 "json_extract(sys_info_extdata, '$.compute_partition'), json_extract(sys_info_extdata, '$.memory_partition'), "
                 "json_extract(sys_info_extdata, '$.rocm_version') FROM compute_workload ORDER BY workload_id",
                 stop, why);
    if (!w) return nullptr;
    if (!w->rows()) return *why = "no workload in it", nullptr;
    m->workloads = static_cast<u32>(w->rows());
    m->workload_id = std::atoll(w->cell(0, 0).c_str());
    m->workload = w->cell(0, 1), m->gpu = w->cell(0, 2), m->arch = w->cell(0, 3), m->rocm = w->cell(0, 6);
    m->partition = w->cell(0, 4) + (w->cell(0, 4).empty() || w->cell(0, 5).empty() ? "" : " ") + w->cell(0, 5);
    const std::string wid = std::to_string(m->workload_id);

    // The kernels, the most time first, after "All kernels".
    auto ks = ask(db,
                  "SELECT k.kernel_uuid, coalesce(nullif(k.short_name, ''), k.kernel_name), k.kernel_name, count(d.dispatch_uuid), "
                  "total(d.end_timestamp - d.start_timestamp), min(d.end_timestamp - d.start_timestamp), max(d.end_timestamp - d.start_timestamp) "
                  "FROM compute_kernel k LEFT JOIN compute_dispatch d ON d.kernel_uuid = k.kernel_uuid WHERE k.workload_id = " + wid +
                      " GROUP BY k.kernel_uuid ORDER BY 5 DESC, 2",
                  stop, why);
    if (!ks) return nullptr;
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
    if (!ms) return nullptr;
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
        m->metrics.push_back(std::move(d.m));
    }
    m->all = compute_values(db, *m, -1, stop, why);
    if (!m->all) return nullptr;
    return m;
}

std::shared_ptr<const ComputeValues> compute_values(SqlDb& db, const ComputeModel& m, i64 kernel, std::stop_token stop, std::string* why) {
    const std::string sql = kernel < 0 ? "SELECT metric_uuid, value_name, value FROM compute_workload_metric_value WHERE workload_id = " + std::to_string(m.workload_id) + " ORDER BY value_uuid"
                                       : "SELECT metric_uuid, value_name, value FROM compute_kernel_metric_value WHERE kernel_uuid = " + std::to_string(kernel) + " ORDER BY value_uuid";
    auto t = ask(db, sql, stop, why);
    if (!t) return nullptr;
    auto out = std::make_shared<ComputeValues>();
    for (u64 r = 0; r < t->rows(); ++r) out->of[std::atoll(t->cell(r, 0).c_str())].emplace_back(t->cell(r, 1), number(t->cell(r, 2)));
    return out;
}

void compute_start(ComputeView& v, std::shared_ptr<const ComputeModel> m) {
    v.m = std::move(m);
    v.vals = v.m->all;
    v.kernel = v.vals_kernel = 0;
    v.ktop = v.btop = v.cur = 0;
    v.lines.clear();
    std::string block;
    for (u32 t = 0; t < v.m->tables.size(); ++t) {
        const ComputeTable& tb = v.m->tables[t];
        const std::string b = tb.block_no + " " + tb.block;
        if (b != block) {
            if (!v.lines.empty()) v.lines.push_back({ComputeView::Line::kGap, t, 0});
            v.lines.push_back({ComputeView::Line::kBlock, t, 0});
            block = b;
        }
        if (!tb.sub.empty() && tb.sub != tb.block) v.lines.push_back({ComputeView::Line::kSub, t, 0});
        v.lines.push_back({ComputeView::Line::kHead, t, 0});
        for (const u32 k : tb.metrics) v.lines.push_back({ComputeView::Line::kRow, t, k});
    }
    v.cur = first_row_of(v, 0);
}

void compute_layout(ComputeView& v, TextBox& box, Font& font, u32 cols, u32 rows, u32 ink_number) {
    const ComputeModel& m = *v.m;
    v.cols = cols;
    auto put = [&](u32 r, u32 c, std::string_view s, u32 ink, u32 style = 0) { return c < cols ? box.put(font, r, c, s, ink, style) : c; };
    auto lit = [&](u32 r, u32 c0, u32 c1) {
        for (u32 x = c0; x < c1 && x < cols; ++x) box.cells[static_cast<size_t>(r) * cols + x] |= kCellSelected;
    };
    // The heading.
    std::string top = "Compute: " + (m.workload.empty() ? std::string("(no name)") : m.workload);
    u32 e = put(0, 1, fit_text(top, cols > 2 ? cols - 2 : 1), 0, Font::kBold);
    std::string gpu;
    for (const std::string* s : {&m.gpu, &m.arch, &m.partition})
        if (!s->empty()) gpu += (gpu.empty() ? "" : " \xC2\xB7 ") + *s;
    if (!m.rocm.empty()) gpu += (gpu.empty() ? "" : " \xC2\xB7 ") + ("ROCm " + m.rocm);
    if (!m.tool.empty()) gpu += (gpu.empty() ? "" : " \xC2\xB7 ") + ("rocprof-compute " + m.tool);
    if (e + 3 < cols) put(0, e + 3, fit_text(gpu, cols - e - 3), kInkMuted);
    std::string counts = commas(m.kernels.size() - 1) + (m.kernels.size() == 2 ? " kernel" : " kernels") + " \xC2\xB7 " + commas(m.dispatches) + (m.dispatches == 1 ? " dispatch" : " dispatches") + " \xC2\xB7 " + duration(m.total) + " on the GPU";
    if (m.workloads > 1) counts += " \xC2\xB7 workload 1 of " + std::to_string(m.workloads);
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
    const bool extremes = cols > c_name + kNameLeast + 5 * (kTime + 2);
    const u32 times = (extremes ? 4 : 2) * (kTime + 2) + kCount + 2;
    const u32 name_w = cols > c_name + times + 1 ? cols - c_name - times - 1 : 8;
    const u32 c_n = c_name + name_w + 2, c_total = c_n + kCount + 2, c_mean = c_total + kTime + 2, c_least = c_mean + kTime + 2, c_most = c_least + kTime + 2;
    put(hr, c_share, "share", kInkMuted), put(hr, c_name, "kernel", kInkMuted);
    put(hr, c_n, pad_left("dispatches", kCount), kInkMuted);
    put(hr, c_total, pad_left("total", kTime), kInkMuted), put(hr, c_mean, pad_left("mean", kTime), kInkMuted);
    if (extremes) put(hr, c_least, pad_left("least", kTime), kInkMuted), put(hr, c_most, pad_left("most", kTime), kInkMuted);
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
        if (extremes) {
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
    // (Each table's columns, as wide as what they hold.)
    struct Widths {
        u32 name = 6;
        std::vector<std::string> cols;
        std::vector<u32> w;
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
        return wd;
    };
    for (u32 i = 0; i < v.blocks_n && v.btop + i < v.lines.size(); ++i) {
        const u32 r = v.blocks_r0 + i, li = v.btop + i;
        const ComputeView::Line& l = v.lines[li];
        const ComputeTable& tb = m.tables[l.table];
        switch (l.kind) {
            case ComputeView::Line::kGap: break;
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
    if (v.vals_kernel != v.kernel) where += " \xC2\xB7 reading its values\xE2\x80\xA6";
    e = put(rows - 1, 1, fit_text(where, cols > 2 ? cols - 2 : 1), kInkMuted);
    if (!v.message.empty() && e + 3 + width_of(v.message) < cols) put(rows - 1, cols - 1 - width_of(v.message), v.message, kInkMuted);
}

std::vector<std::string> compute_desc(const ComputeView& v, u32 width) {
    if (!v.desc || !v.m || v.cur >= v.lines.size() || v.lines[v.cur].kind != ComputeView::Line::kRow) return {};
    const ComputeMetric& mt = v.m->metrics[v.lines[v.cur].metric];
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
                    if (v.lines[i].kind == ComputeView::Line::kRow) {
                        v.cur = static_cast<u32>(i);
                        break;
                    }
            } else {
                choose(v, static_cast<i64>(v.m->kernels.size()) - 1, a);
            }
            return a;
        case SDLK_RIGHTBRACKET: next_block(v, 1); v.blocks = true; return a;
        case SDLK_LEFTBRACKET: next_block(v, -1); v.blocks = true; return a;
        case SDLK_RETURN: case SDLK_KP_ENTER: v.blocks = !v.blocks; return a;
        case SDLK_Y:
            a.kind = ComputeAct::kCopy;
            if (v.blocks && v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kRow) a.text = row_text(v, v.cur);
            else a.text = v.m->kernels[v.kernel].full;
            return a;
        case SDLK_BACKSPACE: a.kind = ComputeAct::kTables; return a;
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
        if (li < v.lines.size() && v.lines[li].kind == ComputeView::Line::kRow) v.cur = li, v.blocks = true;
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
            if (v.lines[i].kind == ComputeView::Line::kRow) {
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
    if (what == "blocks") {
        std::string out;
        for (const ComputeTable& t : m.tables) out += (out.empty() ? "" : " | ") + t.block_no + " " + t.block + (t.sub.empty() || t.sub == t.block ? "" : " / " + t.sub) + " " + std::to_string(t.metrics.size());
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
    if (what == "kernels") {
        std::string out;
        for (const ComputeKernel& k : m.kernels) {
            char pc[16];
            std::snprintf(pc, sizeof pc, "%.1f%%", m.total > 0 ? k.total / m.total * 100 : 0.0);
            out += (out.empty() ? "" : " | ") + k.name + " " + commas(k.dispatches) + " " + duration(k.total) + " " + pc;
        }
        return out;
    }
    std::string out = "compute " + m.workload + " | " + m.gpu + " " + m.arch + " " + m.partition + " | ROCm " + m.rocm + " | rocprof-compute " + m.tool + " schema " + m.schema;
    if (m.schema_unknown) out += " (unknown)";
    out += " | kernels " + std::to_string(m.kernels.size() - 1) + " dispatches " + std::to_string(m.dispatches) + " " + duration(m.total);
    out += " | kernel " + m.kernels[v.kernel].name + (v.vals_kernel != v.kernel ? " (reading)" : "");
    out += std::string(" | ") + (v.blocks ? "blocks" : "list");
    if (v.cur < v.lines.size() && v.lines[v.cur].kind == ComputeView::Line::kRow) out += " | at " + row_text(v, v.cur);
    if (!v.message.empty()) out += " | " + v.message;
    return out;
}

}  // namespace blit
