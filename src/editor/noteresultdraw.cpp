// The pictures of a note's live results (noteresultdraw.hpp): their text, and drawn.
#include "noteresultdraw.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "chart.hpp"
#include "diagram.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kWavesHead = "noteresult waves\n", kPlotHead = "noteresult plot\n";
constexpr size_t kMostChanges = 200'000;

u64 whole(std::string_view s) {
    u64 v = 0;
    (void)std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}
bool real(std::string_view s, double* v) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *v);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}
std::string real_text(double v) {
    char b[40];
    return std::string(b, std::to_chars(b, b + sizeof b, v).ptr);
}
std::string one_line(std::string_view s) {
    std::string out(s);
    std::ranges::replace_if(out, [](char c) { return static_cast<u8>(c) < 0x20; }, ' ');
    return out;
}

// The lines of a text: each its first word and the rest.
template <class F>
bool each_line(std::string_view text, F take) {
    for (const std::string_view l : str_split(text, '\n')) {
        if (l.empty()) continue;
        const size_t sp = std::min(l.find(' '), l.size());
        if (!take(l.substr(0, sp), l.substr(std::min(sp + 1, l.size())))) return false;
    }
    return true;
}

}  // namespace

std::string note_waves_text(const NoteWaves& w) {
    std::string s(kWavesHead);
    s += "from " + std::to_string(w.from) + "\nto " + std::to_string(w.to) + "\n";
    s += w.samples ? std::string("samples\n") : "unit " + std::to_string(w.unit_mult) + " " + std::to_string(w.unit_exp) + "\n";
    for (const NoteWaveRow& r : w.rows) {
        s += std::string("row ") + static_cast<char>(r.kind) + " " + one_line(r.name) + "\n";
        for (const auto& [t, v] : r.changes) s += std::to_string(t) + " " + one_line(v) + "\n";
    }
    return s;
}

bool note_waves_read(std::string_view text, NoteWaves* out) {
    *out = {};
    if (!text.starts_with(kWavesHead)) return false;
    size_t changes = 0;
    const bool well = each_line(text.substr(kWavesHead.size()), [&](std::string_view word, std::string_view rest) {
        if (word == "from") {
            out->from = whole(rest);
        } else if (word == "to") {
            out->to = whole(rest);
        } else if (word == "samples") {
            out->samples = true;
        } else if (word == "unit") {
            const size_t sp = rest.find(' ');
            if (sp == std::string_view::npos) return false;
            out->unit_mult = static_cast<u32>(std::clamp<u64>(whole(rest.substr(0, sp)), 1, 1'000'000));
            out->unit_exp = std::clamp(std::atoi(std::string(rest.substr(sp + 1)).c_str()), -30, 30);
        } else if (word == "row") {
            if (rest.size() < 2 || (rest[0] != 'b' && rest[0] != 'v' && rest[0] != 'n')) return false;
            out->rows.push_back({std::string(rest.substr(2)), static_cast<NoteWaveRow::Kind>(rest[0]), {}});
        } else {
            if (out->rows.empty() || word.empty() || word[0] < '0' || word[0] > '9' || ++changes > kMostChanges) return false;
            out->rows.back().changes.emplace_back(whole(word), std::string(rest));
        }
        return true;
    });
    return well && out->to > out->from && !out->rows.empty();
}

std::string note_plot_text(const Chart& c) {
    std::string s(kPlotHead);
    if (!c.x.title.empty()) s += "x " + one_line(c.x.title) + "\n";
    if (!c.y.title.empty()) s += "y " + one_line(c.y.title) + "\n";
    for (const ChartSeries& of : c.series) {
        s += std::string("series ") + (of.kind == ChartSeries::kMarkers ? "points " : "line ") + one_line(of.name) + "\n";
        for (size_t k = 0; k < of.x.size() && k < of.y.size(); ++k) s += real_text(of.x[k]) + " " + real_text(of.y[k]) + "\n";
    }
    return s;
}

bool note_plot_read(std::string_view text, Chart* out) {
    *out = {};
    if (!text.starts_with(kPlotHead)) return false;
    size_t points = 0;
    std::vector<std::vector<double>> xs, ys;
    const bool well = each_line(text.substr(kPlotHead.size()), [&](std::string_view word, std::string_view rest) {
        if (word == "x") {
            out->x.title = std::string(rest);
        } else if (word == "y") {
            out->y.title = std::string(rest);
        } else if (word == "series") {
            const size_t sp = std::min(rest.find(' '), rest.size());
            ChartSeries s;
            s.kind = rest.substr(0, sp) == "points" ? ChartSeries::kMarkers : ChartSeries::kLine;
            s.name = std::string(rest.substr(std::min(sp + 1, rest.size())));
            out->series.push_back(std::move(s));
            xs.emplace_back(), ys.emplace_back();
        } else {
            double x = 0, y = 0;
            if (xs.empty() || ++points > kMostChanges || !real(word, &x) || !real(rest, &y)) return false;
            xs.back().push_back(x), ys.back().push_back(y);
        }
        return true;
    });
    for (size_t k = 0; k < out->series.size(); ++k) out->series[k].x = ChartValues(std::move(xs[k])), out->series[k].y = ChartValues(std::move(ys[k]));
    return well && !out->series.empty();
}

bool note_result_source(std::string_view src) { return src.starts_with("noteresult "); }

namespace {

// Text cut to fit in `room`, with "…".
std::string cut(const std::string& s, float room, float size, const DiagramFont& font) {
    if (font.width(s, size) <= room) return s;
    std::string t = s;
    while (!t.empty() && font.width(t + "\xE2\x80\xA6", size) > room) {
        while (t.size() > 1 && (static_cast<u8>(t.back()) & 0xC0) == 0x80) t.pop_back();
        t.pop_back();
    }
    return t.empty() ? t : t + "\xE2\x80\xA6";
}

// The lowest and the highest of a curve's numbers; false: it is no curve, or has none.
bool range_of(const NoteWaveRow& r, double* lo, double* hi) {
    bool any = false;
    if (r.kind != NoteWaveRow::kNumbers) return false;
    for (const auto& c : r.changes)
        if (double v = 0; real(c.second, &v) && std::isfinite(v)) *lo = any ? std::min(*lo, v) : v, *hi = any ? std::max(*hi, v) : v, any = true;
    return any;
}

bool waves_layout(const NoteWaves& w, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    const DiagramFont& font = *style.font;
    const DiagramPalette& pal = style.palette;
    const float size = style.size, small = size * 0.88f, u = style.unit(), row = size * 2.1f, gap = size * 0.45f;
    const float wide = std::clamp(size * 64, size * 24, std::max(size * 24, style.room)), up = (font.ascent(size) - font.descent(size)) / 2;
    float names = 0;
    for (const NoteWaveRow& r : w.rows) {
        names = std::max(names, font.width(r.name, size));
        if (double lo = 0, hi = 0; range_of(r, &lo, &hi)) names = std::max({names, font.width(chart_number(lo), small), font.width(chart_number(hi), small)});
    }
    names = std::min(names, wide * 0.3f);
    const float left = names + 10 * u, right = wide - 4 * u;
    const double span = static_cast<double>(w.to - w.from);
    const auto x_of = [&](u64 t) { return left + static_cast<float>(static_cast<double>(std::clamp(t, w.from, w.to) - w.from) / span) * (right - left); };

    // The ruler: in the largest unit of time that leaves at least 1 of it.
    static constexpr const char* kUnits[] = {"fs", "ps", "ns", "\xC2\xB5s", "ms", "s"};
    double each = 1;  // (of the ruler's unit, in one of the dump's)
    const char* unit = "";
    if (!w.samples) {
        const double seconds = static_cast<double>(w.unit_mult) * std::pow(10.0, w.unit_exp), end = static_cast<double>(w.to) * seconds;
        size_t k = 5;
        while (k > 0 && end < std::pow(10.0, static_cast<double>(k) * 3 - 15)) --k;
        each = seconds / std::pow(10.0, static_cast<double>(k) * 3 - 15), unit = kUnits[k];
    }
    std::vector<std::string> labels;
    const std::vector<double> ticks = chart_ticks(static_cast<double>(w.from) * each, static_cast<double>(w.to) * each, false, std::max(2, static_cast<int>((right - left) / (size * 8))), &labels);
    const float head = font.line(small) + 5 * u;
    float height = 0;
    for (const NoteWaveRow& r : w.rows) height += (r.kind == NoteWaveRow::kNumbers ? row * 2 : row);
    float last = -1e9f;
    for (size_t k = 0; k < ticks.size() && k < labels.size(); ++k) {
        const float x = left + static_cast<float>((ticks[k] / each - static_cast<double>(w.from)) / span) * (right - left);
        if (x < left - 1 || x > right + 1) continue;
        RasterPath p;
        p.move_to(x, head - 2 * u), p.line_to(x, head + height);
        out->shape(std::move(p), {}, pal.tone(kMdMuted, 0.3f), u);
        const std::string said = labels[k] + (*unit ? std::string(" ") + unit : std::string());
        const float half = font.width(said, small) / 2, at = std::clamp(x, left + half, right - half);
        if (at - half < last + 4 * u) continue;
        out->text(said, at, font.ascent(small), small, pal.of(kMdMuted), font, 1);
        last = at + half;
    }

    float y = head;
    for (const NoteWaveRow& r : w.rows) {
        if (style.stop.stop_requested()) return *err = "stopped", false;
        const float tall = r.kind == NoteWaveRow::kNumbers ? row * 2 : row, top = y + gap, bottom = y + tall - gap / 2, mid = (top + bottom) / 2;
        out->text(cut(r.name, names, size, font), left - 8 * u, mid + up, size, pal.of(kMdText), font, 2);
        if (geo) geo->boxes.push_back({"node", r.name, left, top, right - left, bottom - top});
        double lo = 0, hi = 0;
        if (range_of(r, &lo, &hi)) {  // (a curve's highest and lowest, over and under its name)
            if (hi > lo) out->text(chart_number(lo), left - 8 * u, bottom, small, pal.of(kMdMuted), font, 2);
            out->text(chart_number(hi), left - 8 * u, top + font.ascent(small) * 0.6f, small, pal.of(kMdMuted), font, 2);
        }
        if (hi <= lo) lo -= 1, hi += 1;
        RasterPath line;
        bool drawing = false;
        for (size_t k = 0; k < r.changes.size(); ++k) {
            const std::string& v = r.changes[k].second;
            const float x0 = x_of(r.changes[k].first), x1 = k + 1 < r.changes.size() ? x_of(r.changes[k + 1].first) : right;
            const auto box = [&](u8 ink, bool filled, bool ends) {  // (a value's: its ends drawn in where it changes)
                const float in = ends ? std::min(3 * u, (x1 - x0) / 2) : 0;
                const RasterPoint p[] = {{x0, mid}, {x0 + in, top}, {x1 - in, top}, {x1, mid}, {x1 - in, bottom}, {x0 + in, bottom}};
                const RasterPoint q[] = {{x0, top}, {x1, top}, {x1, bottom}, {x0, bottom}};
                RasterPath b;
                ends ? b.polygon(p, 6) : b.polygon(q, 4);
                out->shape(std::move(b), pal.of(ink, filled ? 0.35f : 0.08f), pal.of(ink, 0.9f), 1.2f * u);
            };
            const bool x = v == "x" || v == "X", z = v == "z" || v == "Z";
            double n = 0;
            if (v == kNoteWaveBusy) {
                box(kMdAnsiGreen, true, false);
                drawing = false;
            } else if (r.kind == NoteWaveRow::kNumbers && real(v, &n) && std::isfinite(n)) {
                const float at = bottom - static_cast<float>((n - lo) / (hi - lo)) * (bottom - top);
                drawing ? line.line_to(x0, at) : line.move_to(x0, at);
                line.line_to(x1, at), drawing = true;
            } else if (r.kind == NoteWaveRow::kBit && (v == "0" || v == "1" || v == "L" || v == "H")) {
                const float at = v == "0" || v == "L" ? bottom : top;
                drawing ? line.line_to(x0, at) : line.move_to(x0, at);
                line.line_to(x1, at), drawing = true;
            } else if (z) {
                RasterPath p;
                p.move_to(x0, mid), p.line_to(x1, mid);
                out->shape(std::move(p), {}, pal.of(kMdAnsiYellow), 1.4f * u);
                drawing = false;
            } else {
                box(x ? kMdError : r.kind == NoteWaveRow::kBit ? kMdMuted : kMdAnsiGreen, x, r.kind == NoteWaveRow::kValues);
                const float room = x1 - x0 - 8 * u;
                if (const std::string said = room > size * 0.5f ? cut(v, room, small, font) : std::string(); !said.empty())
                    out->text(said, (x0 + x1) / 2, mid + (font.ascent(small) - font.descent(small)) / 2, small, pal.of(kMdText), font, 1);
                drawing = false;
            }
        }
        if (!line.empty()) out->shape(std::move(line), {}, pal.of(r.kind == NoteWaveRow::kNumbers ? kMdAccent : kMdAnsiGreen), 1.4f * u);
        y += tall;
    }
    out->w = wide, out->h = y + 2 * u;
    return true;
}

}  // namespace

bool note_result_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo) {
    if (!style.font) return *err = "no font", false;
    if (NoteWaves w; note_waves_read(src, &w)) return waves_layout(w, style, out, err, geo);
    Chart c;
    if (!note_plot_read(src, &c)) return *err = "it cannot be read", false;
    ChartFrame frame;
    const float wide = std::clamp(style.size * 52, style.size * 20, std::max(style.size * 20, style.room));
    return chart_layout(c, style, wide, std::min(wide * 0.5f, style.size * 24), out, &frame, err);
}

}  // namespace blit
