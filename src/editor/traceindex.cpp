#include "traceindex.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

#include "strutil.hpp"

namespace blit {

namespace {

const std::vector<u32> kNoSpans;
const std::vector<std::pair<u64, double>> kNoSamples;
const std::vector<std::pair<u64, u32>> kNoInstants;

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

u32 TraceIndex::begin(u32 track, u64 t0, u32 nm, u32 cat, u32 place, u32 det) {
    TraceSpan s;
    s.t0 = s.t1 = t0, s.track = track, s.name = nm, s.cat = cat, s.place = place, s.detail = det;
    spans_.push_back(s);
    return static_cast<u32>(spans_.size() - 1);
}

void TraceIndex::span_of(std::string_view cat, std::string_view place) {
    if (spans_.empty()) return;
    if (!cat.empty()) spans_.back().cat = name(cat);
    if (!place.empty()) spans_.back().place = name(place);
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

bool TraceIndex::finish(std::stop_token stop) {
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
        if (stop.stop_requested()) return false;
        for (auto& [t, v] : c) t -= lo, end_ = std::max(end_, t);
        std::ranges::stable_sort(c, {}, &std::pair<u64, double>::first);
    }
    for (auto& c : instants_) {
        if (stop.stop_requested()) return false;
        for (auto& [t, n] : c) t -= lo, end_ = std::max(end_, t);
        std::ranges::stable_sort(c, {}, &std::pair<u64, u32>::first);
    }
    // By track, then start, the longer first (an enclosing span before what
    // it encloses). A big trace's reader mostly gives them so already: only
    // what is out of order is sorted.
    if (!std::ranges::is_sorted(spans_, {}, &TraceSpan::track)) {
        std::vector<u32> at(tracks_.size() + 1, 0);
        for (const TraceSpan& s : spans_) ++at[s.track + 1];
        for (size_t t = 1; t < at.size(); ++t) at[t] += at[t - 1];
        std::vector<TraceSpan> by(spans_.size());
        for (const TraceSpan& s : spans_) by[at[s.track]++] = s;
        spans_ = std::move(by);
    }
    track_first_.assign(tracks_.size() + 1, 0);
    for (const TraceSpan& s : spans_) ++track_first_[s.track + 1];
    for (size_t t = 1; t < track_first_.size(); ++t) track_first_[t] += track_first_[t - 1];
    const auto before = [](const TraceSpan& a, const TraceSpan& b) { return a.t0 != b.t0 ? a.t0 < b.t0 : a.t1 > b.t1; };
    for (auto& r : rows_) r.clear();
    std::vector<u64> ends;
    for (u32 t = 0; t < tracks_.size(); ++t) {
        if (stop.stop_requested()) return false;
        const auto first = spans_.begin() + track_first_[t], last = spans_.begin() + track_first_[t + 1];
        if (!std::is_sorted(first, last, before)) std::stable_sort(first, last, before);
        ends.clear();
        tracks_[t].nested = true;
        bool falling = true;  // (each row's end is no later than the one's above it: the first row free is found by halves)
        for (u32 i = track_first_[t]; i < track_first_[t + 1]; ++i) {
            TraceSpan& s = spans_[i];
            const u32 r = static_cast<u32>((falling ? std::ranges::partition_point(ends, [&](u64 e) { return e > s.t0; }) : std::ranges::find_if(ends, [&](u64 e) { return e <= s.t0; })) - ends.begin());
            if (r == ends.size()) ends.push_back(0), rows_[t].emplace_back();
            ends[r] = s.t1;
            if (r && ends[r - 1] < s.t1) tracks_[t].nested = falling = false;
            s.row = r;
            rows_[t][r].spans.push_back(i);
        }
    }
    for (u32 t = 0; t < tracks_.size(); ++t) {
        tracks_[t].rows = static_cast<u32>(rows_[t].size());
        for (Row& r : rows_[t]) {
            r.sum.assign(r.spans.size() + 1, 0);
            for (size_t k = 0; k < r.spans.size(); ++k) r.sum[k + 1] = r.sum[k] + (spans_[r.spans[k]].t1 - spans_[r.spans[k]].t0);
        }
    }
    if (stop.stop_requested()) return false;
    by_corr_.clear();
    for (u32 i = 0; i < spans_.size(); ++i)
        if (spans_[i].corr) by_corr_.emplace(spans_[i].corr, i);
    name_first_.assign(names_.size() + 1, 0);
    for (const TraceSpan& s : spans_) ++name_first_[s.name + 1];
    for (size_t n = 1; n < name_first_.size(); ++n) name_first_[n] += name_first_[n - 1];
    by_name_.resize(spans_.size());
    std::vector<u32> next(name_first_.begin(), name_first_.end() - 1);
    for (u32 i = 0; i < spans_.size(); ++i) by_name_[next[spans_[i].name]++] = i;
    return finished_ = true;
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
    // [i, j): the spans that overlap a column (a row's do not overlap: their
    // ends are in order too). The next column's start where this one's end,
    // so each is looked for from there, a longer step at a time, then by
    // halves: a row of millions costs what is on show of it.
    const u32* const at = row.spans.data();
    const size_t n = row.spans.size();
    size_t j = static_cast<size_t>(std::ranges::partition_point(row.spans, [&](u32 s) { return spans_[s].t1 <= t0; }) - row.spans.begin());
    for (u32 c = 0; c < columns; ++c) {
        const u64 a = t0 + static_cast<u64>(width * c), b = c + 1 == columns ? t1 : t0 + static_cast<u64>(width * (c + 1));
        if (b <= a) continue;
        size_t i = j > 0 && spans_[at[j - 1]].t1 > a ? j - 1 : j;
        while (i < n && spans_[at[i]].t1 <= a) ++i;  // (of no length, at its start)
        size_t step = 1, lo = i, hi = i;
        while (hi < n && spans_[at[hi]].t0 < b) lo = hi + 1, hi += step, step *= 2;
        hi = std::min(hi, n);
        j = static_cast<size_t>(std::partition_point(at + lo, at + std::max(lo, hi), [&](u32 s) { return spans_[s].t0 < b; }) - at);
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

TraceFound TraceIndex::find(std::string_view text) const {
    TraceFound out;
    const std::string want = str_lower(text);
    if (want.empty()) return out;
    std::string small;
    const auto has = [&](const std::string& s) {
        if (s.size() < want.size()) return false;
        small.assign(s);
        for (char& c : small) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        return small.find(want) != std::string::npos;
    };
    std::vector<bool> name_has(names_.size()), detail_has(details_.size());
    bool any = false;
    for (u32 i = 1; i < names_.size(); ++i) {
        if (!has(names_[i])) continue;
        name_has[i] = any = true;
        if (!named(i).empty()) out.names.push_back(i);
    }
    for (u32 i = 1; i < details_.size(); ++i)
        if (has(details_[i])) detail_has[i] = any = true;
    if (!any) return out;
    // (A place is one of the names.)
    for (u32 i = 0; i < spans_.size(); ++i)
        if (const TraceSpan& s = spans_[i]; !name_has[s.name] && (name_has[s.place] || detail_has[s.detail])) out.others.push_back(i);
    return out;
}

u64 TraceIndex::count(const TraceFound& f) const {
    u64 n = f.others.size();
    for (const u32 nm : f.names) n += named(nm).size();
    return n;
}

std::span<const u32> TraceIndex::named(u32 nm) const {
    if (static_cast<size_t>(nm) + 1 >= name_first_.size()) return {};
    return std::span(by_name_).subspan(name_first_[nm], name_first_[nm + 1] - name_first_[nm]);
}

template <class F>
void TraceIndex::each_run(const TraceFound& f, F&& each) const {
    const auto runs = [&](std::span<const u32> left) {
        while (!left.empty()) {
            const u32 end = track_first_[spans_[left[0]].track + 1];
            const auto run = left.first(static_cast<size_t>(std::ranges::partition_point(left, [&](u32 s) { return s < end; }) - left.begin()));
            each(run);
            left = left.subspan(run.size());
        }
    };
    for (const u32 nm : f.names) runs(named(nm));
    runs(f.others);
}

// (Those of a name on one track are in order: the first of each such run past
// the place, and the earliest of those.)
i64 TraceIndex::next_found(const TraceFound& f, i64 t, i64 at) const {
    const auto past = [&](u32 s) { return std::pair{static_cast<i64>(spans_[s].t0), static_cast<i64>(s)} > std::pair{t, at}; };
    i64 best = -1;
    each_run(f, [&](std::span<const u32> run) {
        if (const auto it = std::ranges::partition_point(run, [&](u32 s) { return !past(s); }); it != run.end())
            if (best < 0 || std::pair{spans_[*it].t0, static_cast<i64>(*it)} < std::pair{spans_[static_cast<size_t>(best)].t0, best}) best = *it;
    });
    return best;
}

i64 TraceIndex::prev_found(const TraceFound& f, i64 t, i64 at) const {
    const auto short_of = [&](u32 s) { return std::pair{static_cast<i64>(spans_[s].t0), static_cast<i64>(s)} < std::pair{t, at}; };
    i64 best = -1;
    each_run(f, [&](std::span<const u32> run) {
        if (const auto it = std::ranges::partition_point(run, short_of); it != run.begin())
            if (const u32 s = *std::prev(it); best < 0 || std::pair{spans_[s].t0, static_cast<i64>(s)} > std::pair{spans_[static_cast<size_t>(best)].t0, best}) best = s;
    });
    return best;
}

size_t TraceIndex::memory() const {
    size_t n = spans_.size() * sizeof(TraceSpan) + (by_name_.capacity() + name_first_.capacity()) * 4;
    for (const auto& rs : rows_)
        for (const Row& r : rs) n += r.spans.capacity() * 4 + r.sum.capacity() * 8;
    for (const std::string& s : names_) n += s.capacity() + 32;
    for (const std::string& s : details_) n += s.capacity() + 32;
    return n;
}

}  // namespace blit
