#include "traceindex.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace blit {

namespace {

const std::vector<u32> kNoSpans;
const std::vector<std::pair<u64, double>> kNoSamples;
const std::vector<std::pair<u64, u32>> kNoInstants;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

u32 TraceIndex::track(const std::string& name, i32 parent, TraceKind kind, u32 order) {
    tracks_.push_back({name, parent, kind, 0, order});
    rows_.emplace_back();
    counters_.emplace_back();
    instants_.emplace_back();
    return static_cast<u32>(tracks_.size() - 1);
}

u32 TraceIndex::name(std::string_view text) {
    if (text.empty()) return 0;
    const auto [it, fresh] = name_ids_.try_emplace(std::string(text), static_cast<u32>(names_.size()));
    if (fresh) names_.emplace_back(text);
    return it->second;
}

u32 TraceIndex::detail(std::string text) {
    if (text.empty()) return 0;
    if (const auto it = detail_ids_.find(text); it != detail_ids_.end()) return it->second;
    details_.push_back(std::move(text));
    const u32 id = static_cast<u32>(details_.size() - 1);
    detail_ids_.emplace(details_.back(), id);
    return id;
}

void TraceIndex::span_with(u32 track, u64 t0, u64 t1, std::string_view nm, u64 corr, u32 det) {
    if (track >= tracks_.size()) return;
    TraceSpan s;
    s.t0 = t0, s.t1 = std::max(t0, t1), s.track = track, s.name = name(nm), s.corr = corr, s.detail = det < details_.size() ? det : 0;
    spans_.push_back(s);
}

void TraceIndex::span(u32 track, u64 t0, u64 t1, std::string_view nm, u64 corr, std::string det, std::string_view place) {
    if (track >= tracks_.size()) return;
    TraceSpan s;
    s.t0 = t0, s.t1 = std::max(t0, t1), s.track = track, s.name = name(nm), s.corr = corr, s.detail = detail(std::move(det)), s.place = name(place);
    spans_.push_back(s);
}

void TraceIndex::span_of_names(u32 track, u64 t0, u64 t1, u32 nm, u64 corr, u32 det, u32 place) {
    if (track >= tracks_.size()) return;
    TraceSpan s;
    s.t0 = t0, s.t1 = std::max(t0, t1), s.track = track, s.name = nm < names_.size() ? nm : 0, s.corr = corr, s.detail = det < details_.size() ? det : 0, s.place = place < names_.size() ? place : 0;
    spans_.push_back(s);
}

void TraceIndex::join(const std::vector<u64>& to, u64 first) {
    for (TraceSpan& s : spans_)
        if (s.corr >= first && s.corr - first < to.size()) s.corr = to[s.corr - first];
}

void TraceIndex::instant(u32 track, u64 t, std::string_view nm) {
    if (track < tracks_.size()) instants_[track].push_back({t, name(nm)});
}

void TraceIndex::counter(u32 track, u64 t, double value) {
    if (track < tracks_.size()) counters_[track].push_back({t, value});
}

void TraceIndex::finish() {
    u64 lo = std::numeric_limits<u64>::max();
    for (const TraceSpan& s : spans_) lo = std::min(lo, s.t0);
    for (const auto& c : counters_)
        for (const auto& [t, v] : c) lo = std::min(lo, t);
    for (const auto& c : instants_)
        for (const auto& [t, n] : c) lo = std::min(lo, t);
    if (lo == std::numeric_limits<u64>::max()) lo = 0;
    start_ = lo;
    end_ = 0;
    for (TraceSpan& s : spans_) s.t0 -= lo, s.t1 -= lo, end_ = std::max(end_, s.t1);
    for (auto& c : counters_) {
        for (auto& [t, v] : c) t -= lo, end_ = std::max(end_, t);
        std::ranges::stable_sort(c, {}, &std::pair<u64, double>::first);
    }
    for (auto& c : instants_) {
        for (auto& [t, n] : c) t -= lo, end_ = std::max(end_, t);
        std::ranges::stable_sort(c, {}, &std::pair<u64, u32>::first);
    }
    // By track, then start, the longer first (an enclosing span before what it encloses).
    std::ranges::stable_sort(spans_, [](const TraceSpan& a, const TraceSpan& b) {
        if (a.track != b.track) return a.track < b.track;
        if (a.t0 != b.t0) return a.t0 < b.t0;
        return a.t1 > b.t1;
    });
    for (auto& r : rows_) r.clear();
    std::vector<u64> ends;
    u32 cur = std::numeric_limits<u32>::max();
    for (u32 i = 0; i < spans_.size(); ++i) {
        TraceSpan& s = spans_[i];
        if (s.track != cur) cur = s.track, ends.clear();
        u32 r = 0;
        while (r < ends.size() && ends[r] > s.t0) ++r;
        if (r == ends.size()) ends.push_back(0), rows_[cur].emplace_back();
        ends[r] = s.t1;
        s.row = r;
        rows_[cur][r].spans.push_back(i);
    }
    for (u32 t = 0; t < tracks_.size(); ++t) {
        tracks_[t].rows = static_cast<u32>(rows_[t].size());
        for (Row& r : rows_[t]) {
            r.sum.assign(r.spans.size() + 1, 0);
            for (size_t k = 0; k < r.spans.size(); ++k) r.sum[k + 1] = r.sum[k] + (spans_[r.spans[k]].t1 - spans_[r.spans[k]].t0);
        }
    }
    by_corr_.clear();
    for (u32 i = 0; i < spans_.size(); ++i)
        if (spans_[i].corr) by_corr_.emplace(spans_[i].corr, i);
    finished_ = true;
}

const std::vector<u32>& TraceIndex::row(u32 track, u32 r) const {
    if (track >= rows_.size() || r >= rows_[track].size()) return kNoSpans;
    return rows_[track][r].spans;
}

void TraceIndex::window(u32 track, u32 r, u64 t0, u64 t1, u32 columns, std::vector<TraceCell>* out) const {
    out->assign(columns, TraceCell{});
    if (track >= rows_.size() || r >= rows_[track].size() || t1 <= t0 || !columns) return;
    const Row& row = rows_[track][r];
    const double width = static_cast<double>(t1 - t0) / columns;
    for (u32 c = 0; c < columns; ++c) {
        const u64 a = t0 + static_cast<u64>(width * c), b = c + 1 == columns ? t1 : t0 + static_cast<u64>(width * (c + 1));
        if (b <= a) continue;
        // [i, j): the spans that overlap [a, b) (a row's do not overlap: their ends are in order too).
        const auto i = static_cast<size_t>(std::ranges::partition_point(row.spans, [&](u32 s) { return spans_[s].t1 <= a; }) - row.spans.begin());
        const auto j = static_cast<size_t>(std::ranges::partition_point(row.spans, [&](u32 s) { return spans_[s].t0 < b; }) - row.spans.begin());
        if (j <= i) continue;
        const TraceSpan& first = spans_[row.spans[i]];
        const TraceSpan& last = spans_[row.spans[j - 1]];
        u64 busy = row.sum[j] - row.sum[i];
        busy -= first.t0 < a ? a - first.t0 : 0;
        busy -= last.t1 > b ? last.t1 - b : 0;
        TraceCell& cell = (*out)[c];
        const double span_w = static_cast<double>(b - a);
        cell.busy = static_cast<float>(std::min(1.0, static_cast<double>(busy) / span_w));
        // The span that fills it: the only one, or one of the two at its ends that covers half of it.
        auto cover = [&](const TraceSpan& s) { return std::min(s.t1, b) - std::max(s.t0, a); };
        i64 pick = -1;
        if (j - i == 1) pick = row.spans[i];
        else if (j - i <= 8) {
            u64 best = 0;
            for (size_t k = i; k < j; ++k)
                if (const u64 cv = cover(spans_[row.spans[k]]); cv > best) best = cv, pick = row.spans[k];
            if (static_cast<double>(best) * 2 < span_w) pick = -1;
        } else if (static_cast<double>(cover(first)) * 2 >= span_w) pick = row.spans[i];
        else if (static_cast<double>(cover(last)) * 2 >= span_w) pick = row.spans[j - 1];
        if (pick < 0) continue;
        cell.span = pick;
        const TraceSpan& s = spans_[static_cast<size_t>(pick)];
        auto eighths = [&](u64 covered) { return static_cast<u8>(std::clamp(static_cast<int>(std::ceil(static_cast<double>(covered) / span_w * 8.0)), 1, 8)); };
        if (s.t0 > a) cell.lead = eighths(b - s.t0);
        if (s.t1 < b) cell.tail = eighths(s.t1 - a);
    }
}

const std::vector<std::pair<u64, double>>& TraceIndex::samples(u32 track) const { return track < counters_.size() ? counters_[track] : kNoSamples; }

const std::vector<std::pair<u64, u32>>& TraceIndex::instants(u32 track) const { return track < instants_.size() ? instants_[track] : kNoInstants; }

void TraceIndex::counter_window(u32 track, u64 t0, u64 t1, u32 columns, std::vector<double>* mean, double* lo, double* hi) const {
    mean->assign(columns, std::nan(""));
    *lo = INFINITY, *hi = -INFINITY;
    const auto& c = samples(track);
    if (c.empty() || t1 <= t0 || !columns) return;
    const double width = static_cast<double>(t1 - t0) / columns;
    for (u32 k = 0; k < columns; ++k) {
        const u64 a = t0 + static_cast<u64>(width * k), b = t0 + static_cast<u64>(width * (k + 1));
        auto i = std::ranges::partition_point(c, [&](const auto& p) { return p.first < a; });
        auto j = std::ranges::partition_point(c, [&](const auto& p) { return p.first < std::max(b, a + 1); });
        double sum = 0;
        size_t n = 0;
        for (auto it = i; it != j; ++it) sum += it->second, ++n;
        if (n) (*mean)[k] = sum / static_cast<double>(n);
        else if (i != c.begin()) (*mean)[k] = std::prev(i)->second;  // (the value it was left at)
        else continue;
        *lo = std::min(*lo, (*mean)[k]), *hi = std::max(*hi, (*mean)[k]);
    }
}

i64 TraceIndex::next_span(u32 track, u32 r, u64 t) const {
    const auto& v = row(track, r);
    const auto it = std::ranges::partition_point(v, [&](u32 s) { return spans_[s].t0 <= t; });
    return it == v.end() ? -1 : static_cast<i64>(*it);
}

i64 TraceIndex::prev_span(u32 track, u32 r, u64 t) const {
    const auto& v = row(track, r);
    const auto it = std::ranges::partition_point(v, [&](u32 s) { return spans_[s].t0 < t; });
    return it == v.begin() ? -1 : static_cast<i64>(*std::prev(it));
}

std::vector<u32> TraceIndex::flow(u32 span) const {
    std::vector<u32> out;
    if (span >= spans_.size() || !spans_[span].corr) return out;
    const auto [a, b] = by_corr_.equal_range(spans_[span].corr);
    for (auto it = a; it != b; ++it)
        if (it->second != span) out.push_back(it->second);
    std::ranges::sort(out, [&](u32 x, u32 y) { return std::pair(spans_[x].t0, x) < std::pair(spans_[y].t0, y); });
    return out;
}

std::vector<u32> TraceIndex::find(std::string_view text) const {
    std::vector<u32> out;
    const std::string want = lower(text);
    if (want.empty()) return out;
    std::vector<bool> hit(names_.size());
    for (size_t i = 1; i < names_.size(); ++i) hit[i] = lower(names_[i]).find(want) != std::string::npos;
    for (u32 i = 0; i < spans_.size(); ++i)
        if (hit[spans_[i].name]) out.push_back(i);
    std::ranges::stable_sort(out, [&](u32 x, u32 y) { return spans_[x].t0 < spans_[y].t0; });
    return out;
}

size_t TraceIndex::memory() const {
    size_t n = spans_.capacity() * sizeof(TraceSpan);
    for (const auto& rs : rows_)
        for (const Row& r : rs) n += r.spans.capacity() * 4 + r.sum.capacity() * 8;
    for (const std::string& s : names_) n += s.capacity() + 32;
    for (const std::string& s : details_) n += s.capacity() + 32;
    return n;
}

}  // namespace blit
