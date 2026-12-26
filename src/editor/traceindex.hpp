#pragma once
// A trace as the Trace tab shows it (docs/research/blit/native-gpu.md 2.2):
// tracks in a tree (a process, its threads; a GPU, its queues; copies;
// markers; counters), each track's spans laid into rows (a span that
// overlaps one before it on its row goes to the next: nesting is depth),
// instants, and counter samples; spans joined by correlation id (an API
// call and the dispatch or copy it made). Asked one window at a time: for
// each row and each of `columns` columns, the span that fills the column,
// or how busy it is where many share it, at O(log n) a column whatever the
// zoom (each row's spans sorted, with their running sum of time).
//
// Nothing here knows of windows or of the app (the standard library and
// common.hpp only), so that blit's agent can carry it too.
#include <algorithm>
#include <deque>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

enum class TraceKind : u8 { kGroup, kThread, kQueue, kCopy, kMarker, kCounter };

struct TraceTrack {
    std::string name;
    i32 parent = -1;  // a track's (a group's), or -1 at the top
    TraceKind kind = TraceKind::kThread;
    u32 rows = 0;     // its spans' rows (once finished)
    u32 order = 0;    // where it sorts among its parent's children
    bool nested = true;  // each of its spans is inside one on the row above it, as calls are (once finished)
};

struct TraceSpan {
    u64 t0 = 0, t1 = 0;  // ns from the trace's start
    u32 track = 0;
    u32 row = 0;         // (once finished)
    u32 name = 0;        // TraceIndex::name()'s
    u32 cat = 0;         // its category, as a name, 0 none
    u64 corr = 0;        // correlation (or flow) id, 0 none
    u32 detail = 0;      // a line of its fields (TraceIndex::detail()), 0 none
    u32 place = 0;       // its source, "file:line" as a name, 0 none
};

struct TraceCell {
    i64 span = -1;      // the span that fills it (-1: none, or several)
    float busy = 0;     // the fraction of the column taken by spans (0 to 1)
    u8 lead = 8, tail = 8;  // the eighths of the column the span covers at its start and its end (8: all)
};

// Spans found (TraceIndex::find): every one of these names, and of the
// others those whose fields or source have it, by number.
struct TraceFound {
    std::vector<u32> names;
    std::vector<u32> others;
};

class TraceIndex {
public:
    TraceIndex() = default;
    TraceIndex(const TraceIndex&) = delete;  // (detail_ids_ points into its own details_)
    TraceIndex& operator=(const TraceIndex&) = delete;
    TraceIndex(TraceIndex&&) = default;
    TraceIndex& operator=(TraceIndex&&) = default;
    // --- Building (then finish()).
    u32 track(const std::string& name, i32 parent, TraceKind kind, u32 order = 0);
    u32 name(std::string_view text);  // its id (0 is "")
    u32 detail(std::string text);     // its id (0 is none)
    void span(u32 track, u64 t0, u64 t1, std::string_view name, u64 corr = 0, std::string detail = {}, std::string_view place = {});
    void span_with(u32 track, u64 t0, u64 t1, std::string_view name, u64 corr, u32 detail);  // (its detail's id, from detail())
    void span_of(std::string_view cat, std::string_view place);  // the span just added: its category, its source ("": as it is)
    // For a reader of many millions: room for them, then each span begun with
    // its names' ids (name()'s) in the order they start, and ended by the
    // number begin() gave; what is only known then set by it too. (A track's spans all added together, in that
    // order, are not sorted again.)
    void reserve(size_t spans) { spans_.reserve(spans); }
    u32 begin(u32 track, u64 t0, u32 name, u32 cat = 0, u32 place = 0, u32 detail = 0);
    void end(u32 span, u64 t1) { spans_[span].t1 = std::max(spans_[span].t0, t1); }
    void set_detail(u32 span, u32 detail) { spans_[span].detail = detail; }
    void set_corr(u32 span, u64 corr) { spans_[span].corr = corr; }
    void set_track_name(u32 track, std::string name) { tracks_[track].name = std::move(name); }
    u32 span_detail(u32 span) const { return spans_[span].detail; }
    void set_name(u32 span, u32 name, u32 cat, u32 place) { spans_[span].name = name, spans_[span].cat = cat, spans_[span].place = place; }
    void span_of_names(u32 track, u64 t0, u64 t1, u32 name, u64 corr, u32 detail, u32 place);  // (each an id, from name() and detail())
    // A correlation id found only once every span was read: each one's
    // from `first` on becomes `to` its place there (0: none).
    void join(const std::vector<u64>& to, u64 first = 0);
    void instant(u32 track, u64 t, std::string_view name);
    void counter(u32 track, u64 t, double value);
    // Times made to start from the earliest, spans sorted and laid into rows.
    // (False: asked to stop, and not to be read from.)
    bool finish(std::stop_token stop = {});

    // --- Asking.
    const std::vector<TraceTrack>& tracks() const { return tracks_; }
    const std::vector<TraceSpan>& spans() const { return spans_; }
    const std::string& name_of(u32 id) const { return names_[id]; }
    const std::string& detail_of(u32 id) const { return details_[id]; }
    u64 start() const { return start_; }  // the earliest time as it was given (what was taken from each)
    u64 length() const { return end_; }   // the last end, from the start
    // The spans of one row of a track, by start.
    const std::vector<u32>& row(u32 track, u32 row) const;
    // `columns` cells of [t0, t1) of one row.
    void window(u32 track, u32 row, u64 t0, u64 t1, u32 columns, std::vector<TraceCell>* out) const;
    // A counter track's samples (time, value), by time; min, max and mean of each column of [t0, t1).
    const std::vector<std::pair<u64, double>>& samples(u32 track) const;
    void counter_window(u32 track, u64 t0, u64 t1, u32 columns, std::vector<double>* mean, double* lo, double* hi) const;
    // The spans of a row at or after t (the first), or before it (the last); -1 none.
    i64 next_span(u32 track, u32 row, u64 t) const;
    i64 prev_span(u32 track, u32 row, u64 t) const;
    // The other spans of a span's correlation id, in time order.
    std::vector<u32> flow(u32 span) const;
    // The spans with `text` in their name, their fields or their source
    // (case ignored).
    TraceFound find(std::string_view text) const;
    u64 count(const TraceFound& f) const;
    // The spans of a name, by track, then by start.
    std::span<const u32> named(u32 name) const;
    // Of the spans found, by start (then by number): the first after time t
    // and span `at`, or the last before them; -1 none. Asked by binary
    // search, however many there are.
    i64 next_found(const TraceFound& f, i64 t, i64 at) const;
    i64 prev_found(const TraceFound& f, i64 t, i64 at) const;
    // Instants of a track (time, name id).
    const std::vector<std::pair<u64, u32>>& instants(u32 track) const;
    size_t memory() const;

private:
    // `each` given the numbers found on each track, by start, of every name and of the others.
    template <class F>
    void each_run(const TraceFound& f, F&& each) const;
    struct Row {
        std::vector<u32> spans;  // by start
        std::vector<u64> sum;    // sum[i]: the time of spans [0, i)
    };
    std::vector<TraceTrack> tracks_;
    std::vector<std::vector<Row>> rows_;  // a track's rows
    std::vector<TraceSpan> spans_;     // (by track, then start, an outer one before what is in it)
    std::vector<u32> track_first_;     // a track's first of them (and one past the last track's last)
    std::vector<u32> by_name_, name_first_;  // the spans by name, in their order; a name's first of those
    std::vector<std::string> names_{""};
    std::unordered_map<std::string, u32> name_ids_;
    std::deque<std::string> details_{""};  // (a deque: each stays where it is, for detail_ids_)
    std::unordered_map<std::string_view, u32> detail_ids_;  // (the same text is kept once: a trace's spans often say the same)
    std::vector<std::vector<std::pair<u64, double>>> counters_;
    std::vector<std::vector<std::pair<u64, u32>>> instants_;
    std::unordered_multimap<u64, u32> by_corr_;
    u64 start_ = 0, end_ = 0;
    bool finished_ = false;
};

}  // namespace blit
