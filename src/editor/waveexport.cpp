#include "waveexport.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>
#include <shared_mutex>

#include "csv.hpp"

namespace blit {

namespace {

constexpr u64 kNone = ~0ull;
constexpr size_t kLinesALock = 1024;  // (lines of CSV written before the dump's reader is let in)
constexpr u64 kWalkMost = 64;         // (changes in a column looked at one by one)

// The dump's times written whole, in the unit its own is a power of ten of: "120", and "ps".
struct TimeWords {
    std::string unit, zeros;
    u64 by = 1;
    explicit TimeWords(const Wave& w) {
        if (w.samples) return;
        static constexpr const char* kUnits[] = {"fs", "ps", "ns", "us", "ms", "s"};
        int e = w.unit_exp;
        while (e > 0) zeros += '0', --e;
        while (e % 3 != 0) zeros += '0', --e;
        by = w.unit_mult;
        while (by >= 10 && by % 10 == 0) by /= 10, zeros += '0';
        unit = e >= -15 ? kUnits[(e + 15) / 3] : "1e" + std::to_string(e) + " s";
    }
    std::string head() const { return unit.empty() ? "sample" : "time (" + unit + ")"; }
    std::string of(u64 t) const { return t == 0 ? "0" : std::to_string(t * by) + zeros; }
};

std::string value_at(const Lane& lane, u64 i, const WaveFormat& f) {
    if (i == kNone) return "x";
    std::string s;
    wave_value(lane, i, f, &s);
    return s;
}

// A stretch of a row drawn as one: a value, or a band of more changes than there is room for.
struct Run {
    float a = 0, b = 0;
    u64 i = kNone;  // (the change in force; kNone: none yet)
    bool busy = false;
    std::string text;
};

// Whether change i of a lane says the same as the one before it, in a format (another bit of the bus changed).
bool same_as_before(const Lane& lane, u64 i, const WaveFormat& f) { return i > 0 && f.bit >= 0 && value_at(lane, i, f) == value_at(lane, i - 1, f); }

struct Painter {
    const WaveExport& e;
    const DiagramStyle& st;
    const WaveLooks& looks;
    Drawing& out;
    float x0 = 0, wide = 0, u = 1, row_h = 0;
    size_t cols = 0;

    static DiagramColour colour(const float* c, float a = 1) { return {c[0], c[1], c[2], a}; }
    float x_of(u64 t) const { return x0 + static_cast<float>(static_cast<double>(t - e.from) / static_cast<double>(e.to - e.from)) * wide; }
    float col_x(size_t c) const { return x0 + wide * static_cast<float>(c) / static_cast<float>(cols); }

    void line(float ax, float ay, float bx, float by, DiagramColour c, float w, std::vector<float> dash = {}) {
        RasterPath p;
        p.move_to(ax, ay);
        p.line_to(bx, by);
        out.shape(std::move(p), {}, c, w, std::move(dash));
    }

    // Text no wider than `room`, cut where it is too long ("" where not even three characters fit).
    std::string fitted(const std::string& s, float room, float size) const {
        if (st.font->width(s, size) <= room + 0.5f * u) return s;
        std::string cut;
        size_t chars = 0;
        for (size_t k = 0; k < s.size();) {
            size_t n = k + 1;
            while (n < s.size() && (static_cast<u8>(s[n]) & 0xC0) == 0x80) ++n;
            if (st.font->width(cut + s.substr(k, n - k) + "\xE2\x80\xA6", size) > room) break;
            cut += s.substr(k, n - k), k = n, ++chars;
        }
        return chars < 2 ? std::string() : cut + "\xE2\x80\xA6";
    }

    std::vector<LaneColumn> columns(const Lane& lane) const {
        std::vector<LaneColumn> c(cols);
        lane.columns(e.from, e.to == kNone ? e.to : e.to + 1, c);
        return c;
    }

    std::vector<Run> runs(const Lane& lane, const WaveFormat& f) const {
        std::vector<Run> got;
        const u64 at = lane.at(e.from);
        got.push_back({x0, x0, at, false, value_at(lane, at, f)});
        const auto turn = [&](float x, u64 i, bool busy) {
            got.back().b = x;
            if (got.back().b <= got.back().a) got.pop_back();
            got.push_back({x, x, i, busy, busy ? std::string() : value_at(lane, i, f)});
        };
        const std::vector<LaneColumn> all = columns(lane);
        for (size_t c = 0; c < cols; ++c) {
            u64 from = all[c].first, n = all[c].count;
            if (n <= kWalkMost)  // (a bit of a bus: only its own changes)
                while (n && same_as_before(lane, from, f)) ++from, --n;
            if (f.bit >= 0 && n > 1 && n <= kWalkMost)
                while (n > 1 && same_as_before(lane, from + n - 1, f)) --n;
            if (!n) {
                if (got.back().busy) turn(col_x(c), all[c].first + all[c].count - 1, false);
                continue;
            }
            const u64 t = lane.time(from);
            if (n == 1) {
                if (t > e.from) turn(x_of(t), from, false);  // (one at `from` is the value it begins with)
            } else if (!got.back().busy) {
                turn(col_x(c), from + n - 1, true);
            }
        }
        got.back().b = x0 + wide;
        if (got.back().b <= got.back().a) got.pop_back();
        return got;
    }

    void band(float a, float b, float top, float bottom, DiagramColour ink) {
        RasterPath p;
        p.rect(a, top, std::max(b - a, 0.5f * u), bottom - top);
        ink.a = 0.45f;
        out.shape(std::move(p), ink);
    }

    void bit(const Lane& lane, const WaveFormat& f, DiagramColour ink, float top, float bottom) {
        RasterPath p;
        const float mid = (top + bottom) / 2;
        float at = mid;
        bool open = false;
        for (const Run& r : runs(lane, f)) {
            const char v = r.text.empty() ? 'x' : r.text[0];
            const bool high = v == '1' || v == 'H', low = v == '0' || v == 'L';
            if (!r.busy && (high || low)) {
                const float y = high ? top : bottom;
                if (!open) p.move_to(r.a, y), open = true;
                else if (y != at) p.line_to(r.a, y);
                p.line_to(r.b, y);
                at = y;
                continue;
            }
            open = false;
            if (r.busy) band(r.a, r.b, top, bottom, ink);
            else if (v == 'z' || v == 'Z') line(r.a, mid, r.b, mid, colour(looks.z), 1.2f * u, {3 * u, 3 * u});
            else band(r.a, r.b, top, bottom, colour(looks.x));
        }
        if (!p.empty()) out.shape(std::move(p), {}, ink, 1.3f * u);
    }

    void bus(const Lane& lane, const WaveFormat& f, DiagramColour ink, float top, float bottom) {
        const float mid = (top + bottom) / 2, size = st.size * 0.86f;
        for (const Run& r : runs(lane, f)) {
            if (r.busy) {
                band(r.a, r.b, top, bottom, ink);
                continue;
            }
            const bool z = !r.text.empty() && r.text.find_first_not_of("zZ") == std::string::npos;
            const bool x = lane.kind() == LaneKind::kBits && r.text.find_first_not_of("xX") == std::string::npos;
            if (z) {
                line(r.a, mid, r.b, mid, colour(looks.z), 1.2f * u, {3 * u, 3 * u});
                continue;
            }
            const float slant = std::min(3 * u, (r.b - r.a) / 2);
            const float left = r.a > x0 ? slant : 0, right = r.b < x0 + wide ? slant : 0;
            const RasterPoint p[] = {{r.a + left, top}, {r.b - right, top}, {r.b, mid}, {r.b - right, bottom}, {r.a + left, bottom}, {r.a, mid}};
            RasterPath box;
            box.polygon(p, std::size(p));
            const DiagramColour c = x ? colour(looks.x) : ink;
            DiagramColour fill = c;
            fill.a = x ? 0.35f : 0.08f;
            out.shape(std::move(box), fill, c, 1.1f * u);
            const std::string said = fitted(r.text, r.b - r.a - 2 * slant - 2 * u, size);
            if (!said.empty()) out.text(said, (r.a + r.b) / 2, mid + (st.font->ascent(size) - st.font->descent(size)) / 2, size, colour(looks.text), *st.font, 1);
        }
    }

    void events(const Lane& lane, DiagramColour ink, float top, float bottom) {
        const std::vector<LaneColumn> all = columns(lane);
        for (size_t c = 0; c < cols; ++c)
            if (all[c].count == 1) {
                const float x = x_of(lane.time(all[c].first));
                line(x, top, x, bottom, ink, 1.3f * u);
            } else if (all[c].count) {
                band(col_x(c), col_x(c + 1), top, bottom, ink);
            }
    }

    // A plot: each value held until the next; its lowest and highest said at its left.
    void plot(const Lane& lane, const WaveFormat& f, DiagramColour ink, float top, float bottom) {
        struct Col {
            float x;
            double first, last, lo, hi;
        };
        std::vector<std::optional<Col>> got;
        double lo = std::numeric_limits<double>::infinity(), hi = -lo, now = 0;
        bool have = false;
        if (const u64 i = lane.at(e.from); i != kNone) have = wave_number(lane, i, f, &now);
        if (have) lo = hi = now, got.push_back(Col{x0, now, now, now, now});
        const std::vector<LaneColumn> all = columns(lane);
        for (size_t c = 0; c < cols; ++c) {
            if (!all[c].count) continue;
            // (Past a few thousand in a column, evenly spaced ones of them.)
            const u64 by = std::max<u64>(1, all[c].count / 4096);
            std::optional<Col> col;
            for (u64 k = 0; k < all[c].count; k += by) {
                double v = 0;
                if (!(have = wave_number(lane, all[c].first + k, f, &v))) continue;
                if (!col) col = Col{all[c].count == 1 ? std::max(x0, x_of(lane.time(all[c].first))) : col_x(c), v, v, v, v};
                col->last = v, col->lo = std::min(col->lo, v), col->hi = std::max(col->hi, v);
                lo = std::min(lo, v), hi = std::max(hi, v);
            }
            if (col) got.push_back(col);
            else got.push_back(std::nullopt);  // (no number: the curve stops here)
        }
        if (lo > hi) return;
        const auto y = [&](double v) { return hi > lo ? bottom - static_cast<float>((v - lo) / (hi - lo)) * (bottom - top) : (top + bottom) / 2; };
        RasterPath p;
        bool open = false;
        float at = 0;
        for (const std::optional<Col>& c : got) {
            if (!c) {
                open = false;
                continue;
            }
            if (open) p.line_to(c->x, at);
            else p.move_to(c->x, y(c->first));
            open = true;
            p.line_to(c->x, y(c->first));
            if (c->lo != c->hi) p.line_to(c->x, y(c->lo)), p.line_to(c->x, y(c->hi)), p.line_to(c->x, y(c->last));
            at = y(c->last);
        }
        if (open) p.line_to(x0 + wide, at);
        out.shape(std::move(p), {}, ink, 1.2f * u);
        const auto said = [](double v) {
            char b[32];
            std::snprintf(b, sizeof b, "%.5g", v);
            return std::string(b);
        };
        const float size = st.size * 0.72f;
        const DiagramColour quiet = st.palette.of(kMdMuted);
        out.text(said(hi), x0 - 5 * u, top + st.font->ascent(size), size, quiet, *st.font, 2);
        if (hi > lo) out.text(said(lo), x0 - 5 * u, bottom, size, quiet, *st.font, 2);
    }
};

// A row's name at the head of its column, and how its values are written.
std::string column_name(const WaveExportRow& r, const Lane& lane) {
    if (lane.kind() != LaneKind::kBits || lane.width() < 2 || r.fmt.bit >= 0) return r.path;
    return r.path + " (" + (r.fmt.radix == WaveRadix::kFixed ? r.fmt.q_text(lane.width()) : r.fmt.radix == WaveRadix::kEnum ? std::string("names") : std::string(wave_radix_name(r.fmt.radix))) + ")";
}

// Lines of text about a dump, its reader let in now and then. False once there are too many, or it is stopped.
struct Lines {
    u64 most = 0, n = 0;
    std::stop_token stop;
    std::shared_lock<std::shared_mutex>& lock;
    std::string* why;
    bool room(const char* of) { return ++n <= most || (*why = "more than " + std::to_string(most) + " " + of + ": choose a shorter stretch (v)", false); }
    bool written() {
        if (n % kLinesALock != 0) return true;
        lock.unlock();
        if (stop.stop_requested()) return *why = "stopped", false;
        return lock.lock(), true;
    }
};

// A line each time a row changes: its fields between `sep`, written by `field`.
bool changes_text(const WaveExport& e, char sep, std::string (*field)(std::string_view), u64 most, std::stop_token stop, std::string* out, std::string* why) {
    const Wave& w = *e.wave;
    struct Col {
        const Lane* lane;
        const WaveFormat* f;
        u64 next, end;  // (its next change, of those up to `to`)
        std::string cell;
        bool event;
    };
    std::vector<Col> cols;
    std::shared_lock lock(w.mu);
    const TimeWords times(w);
    *out = times.head();
    for (const WaveExportRow& r : e.rows) {
        if (r.lane >= w.lanes.size()) continue;
        const Lane& lane = w.lanes[r.lane];
        const bool event = lane.kind() == LaneKind::kEvent;
        *out += sep + field(column_name(r, lane));
        const u64 past = lane.count_through(e.from), end = lane.count_through(e.to);
        std::string first;
        if (!event) first = field(value_at(lane, past ? past - 1 : kNone, r.fmt));
        else if (past && lane.time(past - 1) == e.from) first = "1";
        cols.push_back({&lane, &r.fmt, past, end, std::move(first), event});
    }
    *out += "\n";
    const auto line = [&](u64 t) {
        *out += times.of(t);
        for (const Col& c : cols) *out += sep + c.cell;
        *out += "\n";
    };
    line(e.from);
    Lines lines{most, 1, stop, lock, why};
    for (;;) {
        u64 t = kNone;
        for (const Col& c : cols)
            if (c.next < c.end) t = std::min(t, c.lane->time(c.next));
        if (t == kNone) return true;
        bool any = false;
        for (Col& c : cols) {
            if (c.event) any |= !c.cell.empty(), c.cell.clear();
            for (; c.next < c.end && c.lane->time(c.next) == t; ++c.next) {
                std::string now = c.event ? "1" : field(value_at(*c.lane, c.next, *c.f));
                any |= now != c.cell;
                c.cell = std::move(now);
            }
        }
        if (!any) continue;  // (another bit of a bus whose bits are on show)
        if (!lines.room("changes")) return false;
        line(t);
        if (!lines.written()) return false;
    }
}

}  // namespace

size_t WaveExport::signals() const {
    return static_cast<size_t>(std::ranges::count_if(rows, [](const WaveExportRow& r) { return r.lane != ~0u; }));
}

bool WaveRises::next(u64* t) {
    for (; i_ < lane_.size(); ++i_)
        if (i_ > 0 && lane_.bit(i_, bit_) == Bit::k1 && lane_.bit(i_ - 1, bit_) != Bit::k1) return *t = lane_.time(i_++), true;
    return false;
}

bool wave_export_csv(const WaveExport& e, u64 most, std::stop_token stop, std::string* out, std::string* why) { return changes_text(e, ',', csv_field, most, stop, out, why); }

bool wave_export_table(const WaveExport& e, u64 most, std::stop_token stop, std::string* out, std::string* clock, std::string* why) {
    clock->clear();
    const Wave& w = *e.wave;
    std::shared_lock lock(w.mu);
    const WaveExportRow* by = nullptr;
    std::vector<const WaveExportRow*> cols;
    for (const WaveExportRow& r : e.rows) {
        if (r.lane >= w.lanes.size()) continue;
        const Lane& lane = w.lanes[r.lane];
        u64 a = 0, b = 0;
        if (WaveRises rises(lane, r.fmt, e.from); !by && lane.kind() == LaneKind::kBits && (lane.width() == 1 || r.fmt.bit >= 0) && rises.next(&a) && rises.next(&b) && b <= e.to) by = &r;
        else cols.push_back(&r);
    }
    if (!by || cols.empty()) {
        lock.unlock();
        return changes_text(e, '\t', tsv_field, most, stop, out, why);
    }
    *clock = by->path;
    const TimeWords times(w);
    *out = times.head();
    for (const WaveExportRow* r : cols) *out += "\t" + tsv_field(column_name(*r, w.lanes[r->lane]));
    *out += "\n";
    WaveRises rises(w.lanes[by->lane], by->fmt, e.from);
    Lines lines{most, 0, stop, lock, why};
    u64 t = 0, step = 0;
    for (bool more = rises.next(&t); more && t <= e.to;) {
        u64 after = 0;
        more = rises.next(&after);
        if (more) step = after - t;
        else after = t + step;  // (the last of the dump: as long as the one before it)
        if (!lines.room("rises of its clock")) return false;
        *out += times.of(t);
        for (const WaveExportRow* r : cols) {
            const Lane& lane = w.lanes[r->lane];
            *out += '\t';
            if (lane.kind() != LaneKind::kEvent) *out += tsv_field(value_at(lane, lane.at(t + step / 2), r->fmt));
            else if (lane.count_before(after) > lane.count_before(t)) *out += '1';
        }
        *out += "\n";
        if (!lines.written()) return false;
        t = after;
    }
    return true;
}

bool wave_export_draw(const WaveExport& e, const DiagramStyle& st, Drawing* out) {
    const float u = st.unit(), pad = 10 * u, row_h = 24 * u, ruler = 30 * u, indent = 12 * u;
    const DiagramColour text = st.palette.of(kMdText), quiet = st.palette.of(kMdMuted);
    float names = 60 * u;
    for (const WaveExportRow& r : e.rows) names = std::max(names, st.font->width(r.name, st.size, r.lane == ~0u) + indent * static_cast<float>(r.depth));
    names = std::min(names, 420 * u);
    Painter p{e, st, *e.looks, *out};
    p.u = u, p.row_h = row_h;
    p.x0 = pad + names + 14 * u, p.wide = 1000 * u;
    p.cols = static_cast<size_t>(p.wide / (0.75f * u));
    float high = ruler;
    for (const WaveExportRow& r : e.rows) high += row_h * static_cast<float>(r.lane == ~0u ? 1 : std::max<u8>(1, r.fmt.analog));
    out->w = p.x0 + p.wide + pad, out->h = high + pad;
    {
        // The ruler: a time every 1, 2 or 5 of a power of ten, a line down from each.
        std::shared_lock lock(e.wave->mu);
        const double span = static_cast<double>(e.to - e.from);
        double step = 1;
        for (const double least = span / 9; step < least;) {
            const double tens = std::pow(10.0, std::floor(std::log10(step) + 1e-9)), k = std::round(step / tens);
            step = k < 2 ? 2 * tens : k < 5 ? 5 * tens : 10 * tens;
        }
        const float size = st.size * 0.8f;
        for (double t = std::ceil(static_cast<double>(e.from) / step) * step; t <= static_cast<double>(e.to); t += step) {
            const float x = p.x_of(static_cast<u64>(t));
            p.line(x, ruler - 6 * u, x, high, st.palette.of(kMdMuted, 0.3f), 0.6f * u);
            const std::string said = e.wave->time_text(static_cast<u64>(t));
            const float half = st.font->width(said, size) / 2;
            out->text(said, std::clamp(x, p.x0 + half, p.x0 + p.wide - half), 14 * u, size, quiet, *st.font, 1);
        }
    }
    float y = ruler;
    for (const WaveExportRow& r : e.rows) {
        if (st.stop.stop_requested()) return false;
        const float left = pad + indent * static_cast<float>(r.depth);
        const float base = y + row_h / 2 + (st.font->ascent(st.size) - st.font->descent(st.size)) / 2;
        const DiagramColour given = r.colour && r.colour <= kWaveColours ? Painter::colour(e.looks->colours[r.colour]) : DiagramColour{};
        const bool heading = r.lane == ~0u;
        out->text(p.fitted(r.name, pad + names - left, st.size), left, base, st.size, !given.none() ? given : heading ? quiet : text, *st.font, 0, heading);
        const float tall = row_h * static_cast<float>(heading ? 1 : std::max<u8>(1, r.fmt.analog));
        if (!heading) {
            std::shared_lock lock(e.wave->mu);  // (a row at a time: the dump may still be being read)
            if (r.lane < e.wave->lanes.size()) {
                const Lane& lane = e.wave->lanes[r.lane];
                const DiagramColour ink = !given.none() ? given : Painter::colour(e.looks->line);
                const float top = y + 4 * u, bottom = y + tall - 4 * u;
                if (lane.kind() == LaneKind::kEvent) p.events(lane, given.none() ? Painter::colour(e.looks->event) : given, top, bottom);
                else if (r.fmt.analog && wave_plottable(lane)) p.plot(lane, r.fmt, ink, top, bottom);
                else if (lane.kind() == LaneKind::kBits && (lane.width() == 1 || r.fmt.bit >= 0)) p.bit(lane, r.fmt, ink, top, bottom);
                else p.bus(lane, r.fmt, ink, top, bottom);
            }
        }
        y += tall;
    }
    for (const auto& [t, name] : e.marks) {
        const float x = p.x_of(t);
        const DiagramColour c = st.palette.of(name.empty() ? kMdAccent : kMdHeading1);
        p.line(x, ruler - 8 * u, x, high, c, 1.2f * u);
        if (!name.empty()) out->text(name, x, ruler - 9 * u + 6 * u, st.size * 0.8f, c, *st.font, 1, true);
    }
    return true;
}

}  // namespace blit
