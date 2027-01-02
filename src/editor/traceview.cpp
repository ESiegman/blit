#include "fnv.hpp"
#include "hops.hpp"
#include "traceview.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>

#include "amount.hpp"
#include "framename.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr const char* kDot = "\xC2\xB7";

// Text's characters in turn, each with the cells it takes (0: it goes with
// the one before it); `fn` returns false to stop.
void each_char(std::string_view s, auto&& fn) {
    Joiner j;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        if (!fn(s.substr(i, d.len), j.width(d.cp))) return;
        i += d.len;
    }
}

u32 cells_of(std::string_view s) {
    u32 n = 0;
    each_char(s, [&](std::string_view, u32 w) { return n += w, true; });
    return n;
}

std::string count_of(u64 n, const char* one, const char* many) {  // ("33,333,325 spans")
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return s + " " + (n == 1 ? one : many);
}

}  // namespace

std::string trace_time(double ns, std::string_view unit) {
    if (unit.empty()) return time_text(ns);
    std::string n = std::to_string(std::llround(ns));
    if (n == "1") return n + " " + std::string(unit.substr(0, unit.size() - 1));
    for (size_t i = n.size(); i > (n[0] == '-' ? 4u : 3u); i -= 3) n.insert(i - 3, ",");
    return n + " " + std::string(unit);
}

std::string trace_moment(double at, std::string_view unit) { return unit.empty() ? moment_text(std::llround(at)) : trace_time(at, unit); }

std::string trace_short_name(std::string_view n) {
    if (n.ends_with(" [clone .kd]")) n.remove_suffix(12);  // (a kernel's descriptor's symbol, as Perfetto traces name kernels)
    // "void vadd<float>(float*, int)": "vadd<float>"; "hipLaunchKernel": itself.
    size_t open = std::string_view::npos;
    int angle = 0;
    size_t op = 0;  // (where the name's own "operator<<" starts)
    for (size_t i = 0; i < n.size(); ++i) {
        if (const size_t marks = angle ? 0 : operator_marks(n, i)) {
            op = i - 8;
            i += marks - 1;
        } else if (n[i] == '<') ++angle;
        else if (n[i] == '>' && angle) --angle;
        else if (n[i] == '(' && !angle) {
            open = i;
            break;
        }
    }
    std::string_view s = n.substr(0, open);
    if (open != std::string_view::npos) {  // (a return type before the name: the last word, past its templates)
        angle = 0;
        for (size_t i = op ? op : s.size(); i-- > 0;) {
            if (s[i] == '>') ++angle;
            else if (s[i] == '<' && angle) --angle;
            else if (s[i] == ' ' && !angle) {
                s = s.substr(i + 1);
                break;
            }
        }
    }
    while (!s.empty() && (s.front() == '*' || s.front() == '&')) s.remove_prefix(1);
    return std::string(s.empty() ? n : s);
}

u32 TraceGrid::put(u32 row, u32 col, std::string_view text, u8 ink, u32 most) {
    if (row >= rows) return col;
    const u32 from = col, end = most < cols - std::min(col, cols) ? col + most : cols;
    each_char(text, [&](std::string_view ch, u32 w) {
        if (!w) {  // (a mark: over the character before it)
            if (col > from) at(row, col - (at(row, col - 1).ch.empty() ? 2 : 1)).ch += ch;
            return true;
        }
        if (col + w > end) return false;
        if (w == 2) mark(row, col + 1, " ", ink);
        mark(row, col, ch.size() == 1 && static_cast<unsigned char>(ch[0]) < 0x20 ? " " : ch, ink);
        if (w == 2) at(row, col + 1).ch.clear();
        col += w;
        return true;
    });
    return col;
}

void TraceGrid::mark(u32 row, u32 col, std::string_view ch, u8 ink) {
    TraceGridCell& c = at(row, col);
    if (c.ch.empty() && col) at(row, col - 1).ch = " ";
    if (col + 1 < cols && at(row, col + 1).ch.empty()) at(row, col + 1).ch = " ";
    c.ch = ch, c.ink = ink;
}

std::string TraceGrid::text(u32 row) const {
    std::string s;
    for (u32 c = 0; c < cols; ++c) s += cells[static_cast<size_t>(row) * cols + c].ch;
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

void TraceView::init() {
    build_lines();
    fit();
    cursor = 0;
    line = 0;
    for (u32 i = 0; i < lines.size(); ++i)
        if (!lines[i].group) {
            line = i;
            break;
        }
}

void TraceView::build_lines() {
    const auto& tracks = ix->tracks();
    std::vector<std::vector<u32>> kids(tracks.size());
    std::vector<u32> roots;
    for (u32 t = 0; t < tracks.size(); ++t) (tracks[t].parent < 0 ? roots : kids[static_cast<size_t>(tracks[t].parent)]).push_back(t);
    auto by_order = [&](u32 a, u32 b) { return tracks[a].order != tracks[b].order ? tracks[a].order < tracks[b].order : a < b; };
    std::ranges::stable_sort(roots, by_order);
    for (auto& k : kids) std::ranges::stable_sort(k, by_order);
    const u32 chosen = line < lines.size() ? lines[line].track : ~0u, chosen_row = line < lines.size() ? lines[line].row : 0;
    lines.clear();
    std::function<void(u32, u32)> walk = [&](u32 t, u32 depth) {
        if (hidden.contains(t)) return;
        const TraceTrack& tr = tracks[t];
        if (tr.kind == TraceKind::kGroup) {
            lines.push_back({t, 0, depth, true});
            if (!folded.contains(t))
                for (const u32 k : kids[t]) walk(k, depth + 1);
            return;
        }
        const u32 n = tr.kind == TraceKind::kCounter ? 1 : std::max<u32>(1, tr.rows);
        for (u32 r = 0; r < n; ++r) lines.push_back({t, r, depth, false});
        for (const u32 k : kids[t]) walk(k, depth + 1);
    };
    for (const u32 r : roots) walk(r, 0);
    line = 0;
    for (u32 i = 0; i < lines.size(); ++i)
        if (lines[i].track == chosen && lines[i].row == chosen_row) line = i;
}

double TraceView::length() const { return std::max<double>(about.unit.empty() ? 1000 : 50, static_cast<double>(ix->length())); }

void TraceView::fit() {
    const double len = length();
    t0 = -len * 0.01, t1 = len * 1.01;
}

bool TraceView::whole() const {
    const double len = length();
    return t0 == -len * 0.01 && t1 == len * 1.01;
}

void TraceView::show_window(double a, double b) {
    t0 = a, t1 = b;
    clamp_window();
}

void TraceView::clamp_window() {
    const double len = length();
    double w = std::clamp(t1 - t0, least(), len * 1.2);
    if (t0 < -len * 0.1) t0 = -len * 0.1;
    if (t0 + w > len * 1.1) t0 = len * 1.1 - w;
    t1 = t0 + w;
}

void TraceView::keep_in_view() {
    const double w = t1 - t0;
    if (cursor < t0 || cursor >= t1) t0 = cursor - w / 3, t1 = t0 + w, clamp_window();
    if (line < top) top = line;
    if (lane_rows && line >= top + lane_rows) top = line - lane_rows + 1;
}

void TraceView::pan(double views) {
    const double by = (t1 - t0) * views;
    t0 += by, t1 += by;
    clamp_window();
    cursor = std::clamp(cursor + by, t0, t1 - (t1 - t0) / std::max<u32>(1, lanes));
}

void TraceView::zoom(double by) {
    const double w = t1 - t0, at = std::clamp(cursor, t0, t1);
    t0 = at - (at - t0) * by;
    t1 = t0 + w * by;
    clamp_window();
}

void TraceView::nudge(int cols) {
    cursor += (t1 - t0) / std::max<u32>(1, lanes) * cols;
    cursor = std::clamp(cursor, 0.0, static_cast<double>(ix->length()));
    keep_in_view();
}

void TraceView::go_time(double ns) {
    cursor = std::clamp(ns, 0.0, static_cast<double>(ix->length()));
    keep_in_view();
}

void TraceView::move_line(int by) {
    if (lines.empty()) return;
    line = static_cast<u32>(std::clamp<i64>(static_cast<i64>(line) + by, 0, static_cast<i64>(lines.size()) - 1));
    keep_in_view();
}

i64 TraceView::focus() const {
    if (line >= lines.size() || lines[line].group) return -1;
    const TraceLine& l = lines[line];
    const auto& spans = ix->spans();
    const double half = (t1 - t0) / std::max<u32>(1, lanes) / 2;
    const u64 at = cursor <= 0 ? 0 : static_cast<u64>(cursor);
    const i64 before = ix->prev_span(l.track, l.row, at + 1);  // (the last that starts at the cursor or before)
    if (before >= 0 && static_cast<double>(spans[static_cast<size_t>(before)].t1) > cursor) return before;
    const i64 after = ix->next_span(l.track, l.row, at);
    double best = half;
    i64 pick = -1;
    if (before >= 0 && cursor - static_cast<double>(spans[static_cast<size_t>(before)].t1) <= best) best = cursor - static_cast<double>(spans[static_cast<size_t>(before)].t1), pick = before;
    if (after >= 0 && static_cast<double>(spans[static_cast<size_t>(after)].t0) - cursor < best) pick = after;
    return pick;
}

void TraceView::select(u32 span) {
    const TraceSpan& s = ix->spans()[span];
    // (its track shown: its groups unfolded, it and they not hidden)
    for (i32 t = static_cast<i32>(s.track); t >= 0; t = ix->tracks()[static_cast<size_t>(t)].parent) {
        hidden.erase(static_cast<u32>(t));
        if (static_cast<u32>(t) != s.track) folded.erase(static_cast<u32>(t));
    }
    build_lines();
    for (u32 i = 0; i < lines.size(); ++i)
        if (!lines[i].group && lines[i].track == s.track && lines[i].row == s.row) line = i;
    cursor = static_cast<double>(s.t0);
    // A span narrower than the window: all of it in view if it can be.
    const double w = t1 - t0;
    if (static_cast<double>(s.t0) < t0 || static_cast<double>(s.t1) > t1) {
        if (static_cast<double>(s.t1 - s.t0) < w * 0.8) t0 = (static_cast<double>(s.t0) + static_cast<double>(s.t1)) / 2 - w / 2, t1 = t0 + w, clamp_window();
    }
    keep_in_view();
}

bool TraceView::step_span(bool forward) {
    if (line >= lines.size() || lines[line].group) return false;
    const TraceLine& l = lines[line];
    const u64 at = cursor <= 0 ? 0 : static_cast<u64>(cursor);
    const i64 s = forward ? ix->next_span(l.track, l.row, at) : ix->prev_span(l.track, l.row, at);
    if (s < 0) return false;
    select(static_cast<u32>(s));
    return true;
}

bool TraceView::step_same(bool forward) {
    const i64 f = focus();
    TraceFound same;  // (every span of its name)
    if (find.empty()) {
        if (f < 0) return false;
        same.names = {ix->spans()[static_cast<size_t>(f)].name};
    }
    const TraceFound& of = find.empty() ? same : found;
    // The next after the cursor (or, at a span of the list, after it); round at the ends.
    const i64 last = std::numeric_limits<i64>::max();
    i64 pick = forward ? ix->next_found(of, static_cast<i64>(std::floor(cursor)), cursor > std::floor(cursor) ? last : f)
                       : ix->prev_found(of, static_cast<i64>(std::ceil(cursor)), cursor < std::ceil(cursor) ? 0 : f >= 0 ? f : last);
    if (pick < 0) pick = forward ? ix->next_found(of, -1, -1) : ix->prev_found(of, last, last);
    if (pick < 0) return false;
    select(static_cast<u32>(pick));
    return true;
}

bool TraceView::follow() {
    const i64 f = focus();
    if (f < 0) return false;
    const std::vector<u32> other = ix->flow(static_cast<u32>(f));
    if (other.empty()) return false;
    // (The next of them in time, then round to the first: every rank's part of a collective is come by.)
    const auto when = [&](u32 s) { return std::pair(ix->spans()[s].t0, s); };
    const auto next = std::ranges::upper_bound(other, when(static_cast<u32>(f)), {}, when);
    select(next == other.end() ? other[0] : *next);
    return true;
}

bool TraceView::range(double* a, double* b) const {
    if (range0 < 0) return false;
    *a = std::min(range0, cursor), *b = std::max(range0, cursor);
    return true;
}

bool TraceView::zoom_to_span() {
    if (double a = 0, b = 0; range(&a, &b)) {
        const double w = std::max(least(), b - a);
        t0 = a - w * 0.05, t1 = b + w * 0.05;
        clamp_window();
        range0 = -1;
        return true;
    }
    const i64 f = focus();
    if (f < 0) return false;
    const TraceSpan& s = ix->spans()[static_cast<size_t>(f)];
    const double w = std::max(least(), static_cast<double>(s.t1 - s.t0));
    t0 = static_cast<double>(s.t0) - w * 0.1, t1 = static_cast<double>(s.t1 - s.t0 > 50 ? s.t1 : s.t0 + 50) + w * 0.1;
    clamp_window();
    cursor = static_cast<double>(s.t0);
    return true;
}

void TraceView::fold() {
    if (line >= lines.size()) return;
    u32 t = lines[line].track;
    if (!lines[line].group) {  // (on a track: its group)
        const i32 p = ix->tracks()[t].parent;
        if (p < 0) return;
        t = static_cast<u32>(p);
    }
    if (!folded.erase(t)) folded.insert(t);
    build_lines();
    for (u32 i = 0; i < lines.size(); ++i)
        if (lines[i].group && lines[i].track == t) line = i;
    keep_in_view();
}

void TraceView::hide() {
    if (line >= lines.size()) return;
    hidden.insert(lines[line].track);
    const u32 was = line;
    build_lines();
    line = lines.empty() ? 0 : std::min<u32>(was, static_cast<u32>(lines.size()) - 1);
    keep_in_view();
}

void TraceView::show_all() {
    hidden.clear();
    folded.clear();
    build_lines();
    keep_in_view();
}

void TraceView::set_find(const std::string& text) {
    find = text;
    found = text.empty() ? TraceFound{} : ix->find(text);
    hits = ix->count(found);
    if (!hits) return;
    i64 pick = ix->next_found(found, static_cast<i64>(std::ceil(cursor)), -1);  // (at the cursor or after it, else the first)
    if (pick < 0) pick = ix->next_found(found, -1, -1);
    select(static_cast<u32>(pick));
}

double TraceView::col_time(u32 col) const { return t0 + (t1 - t0) * col / std::max<u32>(1, lanes); }

void TraceView::at_cell(u32 row, u32 col) {
    if (col < lane_col) {
        if (row >= lane_row && row - lane_row + top < lines.size() && row - lane_row < lane_rows) line = row - lane_row + top;
        return;
    }
    const u32 c = col - lane_col;
    if (row == mini_row) {  // the whole trace: the window moved there
        const double len = length();
        const double at = len * (c + 0.5) / std::max<u32>(1, lanes), w = t1 - t0;
        t0 = at - w / 2, t1 = t0 + w;
        clamp_window();
        cursor = at;
        return;
    }
    if (row >= lane_row && row - lane_row < lane_rows && row - lane_row + top < lines.size()) line = row - lane_row + top;
    cursor = col_time(c) + (t1 - t0) / std::max<u32>(1, lanes) / 2;
}

std::vector<std::string> TraceView::span_details(u32 span) const {
    std::vector<std::string> out;
    const TraceSpan& s = ix->spans()[span];
    std::string where = ix->tracks()[s.track].name;
    for (i32 p = ix->tracks()[s.track].parent; p >= 0; p = ix->tracks()[static_cast<size_t>(p)].parent) where = ix->tracks()[static_cast<size_t>(p)].name + " \xE2\x80\xBA " + where;
    out.push_back(ix->name_of(s.name));
    out.push_back(where + " " + kDot + " " + trace_time(static_cast<double>(s.t1 - s.t0), about.unit) + " from " + trace_moment(static_cast<double>(s.t0), about.unit) + " to " + trace_moment(static_cast<double>(s.t1), about.unit));
    if (s.detail) out.push_back(ix->detail_of(s.detail));
    if (s.place) out.push_back("source: " + ix->name_of(s.place));
    if (s.corr) {
        std::string f = "correlation id " + std::to_string(s.corr & ((1ull << 62) - 1));
        const std::vector<u32> joined = ix->flow(span);
        constexpr size_t kSaid = 12;  // (a collective's calls are as many as its ranks)
        for (size_t i = 0; i < std::min(joined.size(), kSaid); ++i) {
            const TraceSpan& o = ix->spans()[joined[i]];
            const TraceTrack& on = ix->tracks()[o.track];
            // (Another process's: its name too, as every rank's threads are named alike.)
            const std::string of = on.parent >= 0 && on.parent != ix->tracks()[s.track].parent && ix->tracks()[s.track].name == on.name ? ix->tracks()[static_cast<size_t>(on.parent)].name + " \xE2\x80\xBA " : std::string();
            f += " " + std::string(kDot) + " " + trace_short_name(ix->name_of(o.name)) + " on " + of + on.name + " at " + trace_moment(static_cast<double>(o.t0), about.unit);
        }
        if (joined.size() > kSaid) f += " " + std::string(kDot) + " and " + std::to_string(joined.size() - kSaid) + " more";
        out.push_back(f);
    }
    return out;
}

std::string TraceView::status() const {
    std::string s;
    if (line < lines.size() && ix->tracks()[lines[line].track].kind == TraceKind::kCounter) {
        const auto& c = ix->samples(lines[line].track);
        const auto it = std::ranges::partition_point(c, [&](const auto& p) { return static_cast<double>(p.first) <= cursor; });
        char v[64] = "no value yet";
        if (it != c.begin()) std::snprintf(v, sizeof v, "%g", std::prev(it)->second);
        s = ix->tracks()[lines[line].track].name + ": " + v + " at " + trace_moment(cursor, about.unit);
    } else if (const i64 f = focus(); f >= 0) {
        const TraceSpan& sp = ix->spans()[static_cast<size_t>(f)];
        s = trace_short_name(ix->name_of(sp.name)) + " " + kDot + " " + trace_time(static_cast<double>(sp.t1 - sp.t0), about.unit) + " " + kDot + " at " + trace_moment(static_cast<double>(sp.t0), about.unit);
        if (sp.detail) s += " " + std::string(kDot) + " " + ix->detail_of(sp.detail);
        if (const size_t n = ix->flow(static_cast<u32>(f)).size()) s += " " + std::string(kDot) + " f: " + count_of(n, "linked span", "linked spans");
    } else {
        s = "at " + trace_moment(cursor, about.unit);
    }
    if (last_mark >= 0) s += " " + std::string(kDot) + " " + trace_time(cursor - marks[last_mark], about.unit) + " from " + static_cast<char>('a' + last_mark);
    return s;
}

void TraceView::render(TraceGrid& g, u32 cols, u32 rows) {
    g.cols = cols, g.rows = rows;
    g.cells.assign(static_cast<size_t>(cols) * rows, TraceGridCell{});
    shapes.clear();
    if (!ix || cols < 20 || rows < 8) return;
    const auto& tracks = ix->tracks();
    const auto& spans = ix->spans();
    label = std::clamp<u32>(cols / 5, 12, 26);
    lane_col = label + 1;
    lanes = cols > lane_col + 1 ? cols - lane_col - 1 : 1;
    const double len = length();
    const double cw = (t1 - t0) / lanes;
    auto col_of = [&](double t) { return static_cast<i64>(std::floor((t - t0) / cw)); };

    // The heading.
    std::string head = about.program.empty() ? path.substr(path.find_last_of('/') + 1) : about.program.substr(about.program.find_last_of('/') + 1);
    if (!about.host.empty()) head += " on " + hop_label(about.host);
    if (!about.gpu.empty()) head += " " + std::string(kDot) + " " + about.gpu;
    u32 c = g.put(0, 1, head, 3);
    std::string counts = about.kind + " " + kDot + " " + trace_time(len, about.unit);
    if (about.spans) counts += " " + std::string(kDot) + " " + count_of(about.spans, "span", "spans");
    if (about.api) counts += " " + std::string(kDot) + " " + count_of(about.api, "API call", "API calls");
    if (about.dispatches) counts += " " + std::string(kDot) + " " + count_of(about.dispatches, "dispatch", "dispatches");
    if (about.copies) counts += " " + std::string(kDot) + " " + count_of(about.copies, "copy", "copies");
    if (about.samples) counts += " " + std::string(kDot) + " " + count_of(about.samples, "CPU sample", "CPU samples");
    if (about.markers) counts += " " + std::string(kDot) + " " + count_of(about.markers, "marker", "markers");
    if (about.ranks) counts += " " + std::string(kDot) + " " + count_of(about.ranks, "rank", "ranks");
    if (about.messages) counts += " " + std::string(kDot) + " " + count_of(about.messages, "message", "messages");
    if (about.skipped) counts += " " + std::string(kDot) + " " + count_of(about.skipped, "event", "events") + " not shown";
    if (!about.said.empty()) counts += " " + std::string(kDot) + " " + about.said;
    if (!about.broken.empty()) counts += " " + std::string(kDot) + " incomplete";
    g.put(0, c + 2, counts, 1);
    std::string win = trace_moment(std::max(0.0, t0), about.unit) + " \xE2\x80\x93 " + trace_moment(std::min(len, t1), about.unit) + " (" + trace_time(t1 - t0, about.unit) + " shown)";
    if (double a = 0, b = 0; range(&a, &b)) win += "   range " + trace_moment(a, about.unit) + " \xE2\x80\x93 " + trace_moment(b, about.unit) + " (" + trace_time(b - a, about.unit) + ") \xC2\xB7 Enter: a profile of it, z: zoom to it";
    if (!find.empty()) win += "   /" + find + ": " + (hits ? count_of(hits, "span", "spans") : std::string("none"));
    g.put(1, 1, win, 1);

    // The minimap: how busy the whole trace is, the window lit.
    mini_row = 2;
    g.put(mini_row, 1, "whole trace", 1, label - 1);
    {
        // (It changes only with its width: worked out once.)
        if (whole_of_ != ix.get() || whole_.size() != lanes) {
            whole_of_ = ix.get();
            whole_rows_.assign(lanes, 0), whole_.assign(lanes, 0);
            std::vector<TraceCell> cells;
            for (u32 t = 0; t < tracks.size(); ++t)
                for (u32 r = 0; r < tracks[t].rows; ++r) {
                    ix->window(t, r, 0, static_cast<u64>(len), lanes, &cells);
                    for (u32 k = 0; k < lanes; ++k) whole_[k] = std::max(whole_[k], cells[k].busy), whole_rows_[k] += cells[k].busy > 0 || cells[k].span >= 0;
                }
        }
        const u32 most_rows = std::max<u32>(1, *std::ranges::max_element(whole_rows_));
        shapes.push_back({Shape::kWindow, mini_row, static_cast<float>(std::max(0.0, t0) / len * lanes), static_cast<float>(std::min(len, t1) / len * lanes), 0, 0, {}});
        for (u32 k = 0; k < lanes; ++k) {
            TraceGridCell& cell = g.at(mini_row, lane_col + k);
            if (whole_rows_[k]) shapes.push_back({Shape::kBusy, mini_row, static_cast<float>(k), static_cast<float>(k + 1), static_cast<float>(whole_rows_[k]) / static_cast<float>(most_rows), 0, {}});
            if (whole_[k] > 0) cell.ch = level_block(static_cast<int>(std::ceil(whole_[k] * 8))), cell.ink = 1;
            const double a = len * k / lanes, b = len * (k + 1) / lanes;
            if (b > t0 && a < t1) cell.tone = 8;
        }
    }

    // The ruler: times at steps of 1, 2 or 5, at least 12 columns apart; the cursor and the markers on it.
    const u32 ruler = 3;
    {
        const double want = cw * 12;
        double step = std::pow(10.0, std::floor(std::log10(std::max(want, 1.0))));
        for (const double m : {1.0, 2.0, 5.0, 10.0})
            if (step * m >= want) {
                step *= m;
                break;
            }
        for (double t = std::ceil(t0 / step) * step; t < t1; t += step) {
            const i64 k = col_of(t);
            if (k < 0 || k >= static_cast<i64>(lanes)) continue;
            std::string time = trace_moment(t, about.unit);
            if (!about.unit.empty()) time.resize(time.find(' '));  // (the unit is in the lines above)
            g.put(ruler, lane_col + static_cast<u32>(k), "\xE2\x96\x8F" + time, 1, lanes - static_cast<u32>(k));
        }
        // (lit, not written over the times: the range, the markers, the cursor)
        if (double a = 0, b = 0; range(&a, &b))
            for (i64 k = std::max<i64>(0, col_of(a)); k <= col_of(b) && k < static_cast<i64>(lanes); ++k) g.at(ruler, lane_col + static_cast<u32>(k)).tone = 8;
        // Each marker under it, where there are any: its letter and how far it is
        // from the cursor, where there is room for it (as a wave tab's ruler has them).
        u32 free_col = 0;
        std::vector<u32> by_time;
        for (u32 m = 0; m < 26; ++m)
            if (const i64 k = col_of(marks[m]); marked & (1u << m) && k >= 0 && k < static_cast<i64>(lanes)) {
                g.at(ruler, lane_col + static_cast<u32>(k)).tone = 8;
                by_time.push_back(m);
            }
        std::ranges::stable_sort(by_time, {}, [&](u32 m) { return marks[m]; });
        for (size_t i = 0; i < by_time.size(); ++i) {
            const u32 m = by_time[i], own = lane_col + static_cast<u32>(col_of(marks[m]));
            const double away = marks[m] - cursor;
            std::string said(1, static_cast<char>('a' + m));
            if (away != 0) said += (away > 0 ? " +" : " -") + trace_time(std::abs(away), about.unit);
            // (The next one's letter before this one's distance; at the right edge, as far left as all of it needs.)
            if (i + 1 < by_time.size() && own + cells_of(said) >= lane_col + static_cast<u32>(col_of(marks[by_time[i + 1]]))) said.resize(1);
            const u32 wide = cells_of(said), col = std::min(own, cols > wide ? cols - wide : 0);
            if (col < free_col) continue;
            free_col = g.put(ruler + 1, col, said, 4) + 1;
        }
        if (const i64 k = col_of(cursor); k >= 0 && k < static_cast<i64>(lanes)) g.at(ruler, lane_col + static_cast<u32>(k)).tone = 7;
    }

    // The tracks.
    std::vector<std::string> det;
    const i64 f = focus();
    if (details && f >= 0) det = span_details(static_cast<u32>(f));
    const u32 bottom = 2 + static_cast<u32>(det.size());  // (the rows under the tracks: a blank, the details, the status line)
    lane_row = ruler + (marked ? 2 : 1);  // (the markers' row, once there is one)
    lane_rows = rows > lane_row + bottom ? rows - lane_row - bottom : 1;
    if (line >= lines.size()) line = lines.empty() ? 0 : static_cast<u32>(lines.size()) - 1;
    if (line < top) top = line;
    if (line >= top + lane_rows) top = line - lane_rows + 1;
    top = std::min<u32>(top, lines.size() > lane_rows ? static_cast<u32>(lines.size()) - lane_rows : 0);
    std::vector<TraceCell> cells;
    std::vector<double> mean;
    const u64 w0 = t0 <= 0 ? 0 : static_cast<u64>(t0), w1 = t1 <= 0 ? 0 : static_cast<u64>(t1);
    const u32 lead_cols = t0 < 0 ? static_cast<u32>(std::min<double>(lanes, std::ceil(-t0 / cw))) : 0;  // (before the trace starts)
    // A row's cells: [w0, w1) spread over the lanes past lead_cols.
    auto window_of = [&](u32 t, u32 r) {
        cells.assign(lanes, TraceCell{});
        if (w1 <= w0 || lead_cols >= lanes) return;
        std::vector<TraceCell> part;
        const u32 n = lanes - lead_cols;
        ix->window(t, r, w0, std::max<u64>(w1, w0 + 1), n, &part);
        std::ranges::copy(part, cells.begin() + lead_cols);
    };
    // A track's instants, on its first row (a process's or the whole trace's, on their group's heading).
    auto instants_of = [&](u32 t, u32 row) {
        const auto& all = ix->instants(t);
        for (auto at = std::ranges::lower_bound(all, w0, {}, &std::pair<u64, u32>::first); at != all.end();) {
            const i64 k = col_of(static_cast<double>(at->first));
            if (k >= static_cast<i64>(lanes)) break;
            if (k >= 0) {
                g.mark(row, lane_col + static_cast<u32>(k), "\xE2\x97\x86", 2);
                const float c0 = static_cast<float>((static_cast<double>(at->first) - t0) / cw);
                shapes.push_back({Shape::kInstant, row, c0, c0, 0, 0, {}});
            }
            // (One is drawn for each quarter of a column, however many are there.)
            const u64 past = std::max(at->first + 1, static_cast<u64>(std::max(0.0, static_cast<double>(at->first) + cw / 4)));
            at = std::ranges::lower_bound(at, all.end(), past, {}, &std::pair<u64, u32>::first);
        }
    };
    // What each group holds, and its bar for the window on show, worked out
    // once: a trace may have thousands of tracks.
    if (held_of_ != ix.get()) {
        held_of_ = ix.get();
        held_.clear(), group_busy_.clear();
        for (u32 t = 0; t < tracks.size(); ++t)
            for (i32 p = tracks[t].parent; p >= 0; p = tracks[static_cast<size_t>(p)].parent) held_[static_cast<u32>(p)].push_back(t);
    }
    if (const GroupWindow now{t0, t1, lanes}; now != group_window_) group_window_ = now, group_busy_.clear();
    for (u32 i = 0; i < lane_rows && top + i < lines.size(); ++i) {
        const TraceLine& l = lines[top + i];
        const u32 row = lane_row + i;
        const TraceTrack& tr = tracks[l.track];
        const bool chosen = top + i == line;
        // Its label.
        std::string name;
        if (l.group) name = std::string(folded.contains(l.track) ? "\xE2\x96\xB8 " : "\xE2\x96\xBE ") + tr.name;
        else if (l.row == 0) name = tr.name;
        g.put(row, 1 + std::min<u32>(l.depth, 4), name, l.group ? 3 : tr.kind == TraceKind::kCounter ? 1 : 0, label - 1 - std::min<u32>(l.depth, 4));
        if (chosen)
            for (u32 k = 0; k < label; ++k) g.at(row, k).tone = 8;
        if (l.group) {  // how busy what it holds is, a column at a time
            const auto [kept, fresh] = group_busy_.try_emplace(l.track);
            std::vector<float>& busy = kept->second;
            if (fresh) {
                busy.assign(lanes, 0);
                for (const u32 t : held_[l.track])
                    for (u32 r = 0; r < (tracks[t].nested ? std::min<u32>(1, tracks[t].rows) : tracks[t].rows); ++r) {  // (calls inside calls: the outermost are all there is to see)
                        window_of(t, r);
                        for (u32 k = 0; k < lanes; ++k) busy[k] = std::max(busy[k], cells[k].busy);
                    }
            }
            for (u32 k = 0; k < lanes; ++k)
                if (busy[k] > 0) {
                    g.at(row, lane_col + k).ch = level_block(static_cast<int>(std::ceil(busy[k] * 8))), g.at(row, lane_col + k).ink = 1;
                    shapes.push_back({Shape::kBusy, row, static_cast<float>(k), static_cast<float>(k + 1), busy[k], 0, {}});
                }
            instants_of(l.track, row);
        } else if (tr.kind == TraceKind::kCounter) {  // a strip: each column's mean, from the window's least to its most
            double lo = 0, hi = 0;
            ix->counter_window(l.track, w0, std::max<u64>(w1, w0 + 1), lanes > lead_cols ? lanes - lead_cols : 1, &mean, &lo, &hi);
            for (u32 k = 0; k < mean.size() && lead_cols + k < lanes; ++k) {
                if (std::isnan(mean[k])) continue;
                const int level = hi > lo ? static_cast<int>(std::lround((mean[k] - lo) / (hi - lo) * 7)) : 3;
                TraceGridCell& cell = g.at(row, lane_col + lead_cols + k);
                cell.ch = level_block(level + 1), cell.ink = 2;
                const float at = static_cast<float>(lead_cols + k);
                shapes.push_back({Shape::kLevel, row, at, at + 1, hi > lo ? static_cast<float>((mean[k] - lo) / (hi - lo)) : 0.5f, 0, {}});
            }
        } else {
            window_of(l.track, l.row);
            i64 prev_span = -1;
            u8 prev_tone = 0;
            for (u32 k = 0; k < lanes; ++k) {
                const TraceCell& tc = cells[k];
                TraceGridCell& cell = g.at(row, lane_col + k);
                if (tc.span >= 0) {
                    const TraceSpan& s = spans[static_cast<size_t>(tc.span)];
                    const bool part_lead = tc.lead < 4, part_tail = tc.tail < 4 && !part_lead;
                    if (part_lead && tc.tail == 8) {  // (it starts in the last part of the cell)
                        cell.ch = tc.lead <= 1 ? "\xE2\x96\x95" : "\xE2\x96\x90", cell.ink = 1;
                        continue;
                    }
                    if (part_tail) {  // (it ends in the first part)
                        cell.ch = left_block(static_cast<int>(tc.tail)), cell.ink = 1;
                        continue;
                    }
                    u8 tone = static_cast<u8>(1 + fnv1a(ix->name_of(s.name), kFnvShortStart) % 6);
                    if (tc.span != prev_span && tone == prev_tone) tone = static_cast<u8>(1 + tone % 6);  // (two side by side of one colour told apart)
                    if (tc.span == f) tone = 7;
                    cell.tone = tone;
                    prev_span = tc.span, prev_tone = tone;
                } else if (tc.busy > 0) {
                    cell.ch = level_block(static_cast<int>(std::ceil(tc.busy * 8))), cell.ink = 1;
                    shapes.push_back({Shape::kBusy, row, static_cast<float>(k), static_cast<float>(k + 1), static_cast<float>(tc.busy), 0, {}});
                    prev_span = -1, prev_tone = 0;
                } else {
                    prev_span = -1, prev_tone = 0;
                }
            }
            // As shapes: each run of cells of one span, from where it starts to where it ends (within the run).
            for (u32 k = 0; k < lanes;) {
                const i64 sp = cells[k].span;
                u32 e = k + 1;
                while (e < lanes && cells[e].span == sp) ++e;
                if (sp >= 0) {
                    const TraceSpan& s = spans[static_cast<size_t>(sp)];
                    const float a = static_cast<float>(std::max<double>(k, (static_cast<double>(s.t0) - t0) / cw));
                    const float b = static_cast<float>(std::min<double>(e, (static_cast<double>(s.t1) - t0) / cw));
                    u8 tone = static_cast<u8>(1 + fnv1a(ix->name_of(s.name), kFnvShortStart) % 6);
                    if (!shapes.empty() && shapes.back().kind == Shape::kSpan && shapes.back().row == row && shapes.back().tone == tone && shapes.back().c1 >= a - 0.5f) tone = static_cast<u8>(1 + tone % 6);
                    if (sp == f) tone = 7;
                    shapes.push_back({Shape::kSpan, row, a, std::max(b, a + 0.12f), 0, tone, trace_short_name(ix->name_of(s.name))});
                }
                k = e;
            }
            // Names where they fit: a run of four cells or more of one span.
            for (u32 k = 0; k < lanes;) {
                const i64 s = cells[k].span;
                u32 e = k + 1;
                while (e < lanes && cells[e].span == s) ++e;
                if (s >= 0 && e - k >= 4) {
                    u32 a = k, b = e;
                    while (a < b && g.at(row, lane_col + a).tone == 0) ++a;
                    while (b > a && g.at(row, lane_col + b - 1).tone == 0) --b;
                    if (b > a + 2) {
                        const std::string nm = trace_short_name(ix->name_of(spans[static_cast<size_t>(s)].name));
                        const u32 at = a + 1, room = b - a - 2;
                        for (u32 q = 0; q < room && q < lanes; ++q) {  // (each cell of the name keeps the span's tone)
                            const u8 tone = g.at(row, lane_col + at + q).tone;
                            g.put(row, lane_col + at + q, "", 0);
                            g.at(row, lane_col + at + q).tone = tone;
                        }
                        const u32 end = g.put(row, lane_col + at, nm, 0, room);
                        if (cells_of(nm) > room) g.mark(row, end < lane_col + at + room ? end : end - 1, "\xE2\x80\xA6", 0);
                    }
                }
                k = e;
            }
            if (l.row == 0) instants_of(l.track, row);
        }
        // The cursor's column on the line chosen.
        if (chosen)
            if (const i64 k = col_of(cursor); k >= 0 && k < static_cast<i64>(lanes)) {
                TraceGridCell& cell = g.at(row, lane_col + static_cast<u32>(k));
                if (cell.tone != 7) cell.tone = 7;
                if (cell.ch == " ") cell.ch = "\xE2\x94\x82";
            }
    }

    // Under the tracks: the span's fields (K), then the status line.
    u32 r = rows - bottom + 1;
    for (const std::string& d : det) g.put(r++, 1, d, 0, cols - 2);
    g.put(rows - 1, 1, status(), 0, cols - 2);
}

}  // namespace blit
