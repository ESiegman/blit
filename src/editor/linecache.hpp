#pragma once
// What was worked out for some lines of a text, kept by line: a script's
// marks (blit.marks.add), asked for only for the lines on the screen. Which
// of those lines are still to be asked about, in runs of neighbours; what
// each had moved with the edits, and kept until it is asked about again;
// an answer put where its lines are by the time it comes. No text and no
// Lua here: the item is anything with `col0`, `col1` and `whole()` (columns in
// bytes, and whether it is the line's, not at a column).
#include <algorithm>
#include <span>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Lines [first, last).
struct LineSpan {
    u64 first = 0, last = 0;
    bool operator==(const LineSpan&) const = default;
};

// An edit as TextEdit tells of it (editor.hpp): lines from 0, columns in bytes.
struct LinesEdit {
    u64 row = 0;
    u32 col = 0;
    u64 old_row = 0;
    u32 old_col = 0;
    u64 new_row = 0;
    u32 new_col = 0;
};

template <class T>
class LineCache {
public:
    // What a line has (null: nothing known of it).
    std::vector<T>* at(u64 line) {
        const auto it = find(line);
        return it != rows_.end() && it->line == line && !it->items.empty() ? &it->items : nullptr;
    }
    size_t size() const { return rows_.size(); }
    bool asking() const { return asking_; }

    // The first run of lines among `shown` (in order, apart) that are not
    // known or no longer hold, `most` lines at most. False: every one holds.
    bool want(std::span<const LineSpan> shown, u64 most, LineSpan* out) const {
        for (const LineSpan& s : shown) {
            auto it = find(s.first);
            for (u64 l = s.first; l < s.last; ++l) {
                if (it != rows_.end() && it->line < l) ++it;
                if (it != rows_.end() && it->line == l && it->fresh) continue;
                out->first = l;
                out->last = l + 1;
                while (out->last < s.last && out->last - out->first < most) {
                    while (it != rows_.end() && it->line < out->last) ++it;
                    if (it != rows_.end() && it->line == out->last && it->fresh) break;
                    ++out->last;
                }
                return true;
            }
        }
        return false;
    }

    // Those lines are being asked about: one run at a time.
    void ask(LineSpan run) {
        dropped();
        std::vector<Row> made;
        auto it = find(run.first);
        const auto from = it;
        for (u64 l = run.first; l < run.last; ++l) {
            Row r;
            if (it != rows_.end() && it->line == l) r = std::move(*it++);
            r.line = r.asked = l;
            r.touched = false;
            made.push_back(std::move(r));
        }
        const auto at = rows_.erase(from, it);
        rows_.insert(at, std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
        asking_ = true;
    }

    // The answer: what each line has, by its number as it was asked. A line
    // changed since keeps what it had and is asked about again. Whether
    // there was or is anything on those lines (false: nothing to draw again).
    bool answer(std::vector<std::pair<u64, T>> items) {
        bool any = false;
        std::ranges::stable_sort(items, [](const auto& a, const auto& b) { return a.first < b.first; });
        for (Row& r : rows_) {
            if (r.asked == kNone) continue;
            const u64 asked = std::exchange(r.asked, kNone);
            if (r.touched) continue;
            any = any || !r.items.empty();
            r.items.clear();
            r.fresh = true;
            for (auto it = std::ranges::lower_bound(items, asked, {}, [](const auto& x) { return x.first; }); it != items.end() && it->first == asked; ++it)
                r.items.push_back(std::move(it->second)), any = true;
        }
        asking_ = false;
        return any;
    }

    // Each line that has something, in order: each(line, items).
    template <class F>
    void each(F&& of) const {
        for (const Row& r : rows_)
            if (!r.items.empty()) of(r.line, r.items);
    }

    // It failed: the lines keep what they had, and are not asked about again
    // until they change (asked at once, it would only fail again).
    void failed() {
        for (Row& r : rows_)
            if (std::exchange(r.asked, kNone) != kNone) r.fresh = !r.touched;
        asking_ = false;
    }

    // It was called off: they are asked about as if they never had been.
    void dropped() {
        for (Row& r : rows_) r.asked = kNone;
        asking_ = false;
    }

    // Whether any line being asked about is on show still.
    bool asked_shown(std::span<const LineSpan> shown) const {
        for (const LineSpan& s : shown)
            for (auto it = find(s.first); it != rows_.end() && it->line < s.last; ++it)
                if (it->asked != kNone) return true;
        return false;
    }

    // Every line is to be asked about again (what it has stays until then).
    void stale() {
        for (Row& r : rows_) r.fresh = false, r.touched = true;
    }

    // The text changed: the lines after move, those changed no longer hold,
    // and what they have goes with the text beside it.
    void edited(const LinesEdit& e) {
        std::vector<Row> out;
        out.reserve(rows_.size() + 1);
        const bool one = e.row == e.old_row;              // (within a line)
        const bool front = e.col == 0 && e.old_col == 0;  // (whole lines put in or taken out before one)
        Row head, tail;                                   // the line the edit starts on, the one its end is on
        bool have_head = false, have_tail = false;
        const auto move = [&](T& x) { x.col0 = x.col0 - e.old_col + e.new_col, x.col1 = x.col1 >= e.old_col ? x.col1 - e.old_col + e.new_col : x.col0; };
        for (Row& r : rows_) {
            if (r.line < e.row) {
                out.push_back(std::move(r));
            } else if (r.line > e.old_row) {
                r.line = r.line - e.old_row + e.new_row;
                out.push_back(std::move(r));
            } else if (one && front) {  // (pushed down, or added to at its start: whole)
                have_tail = true;
                tail = std::move(r);
                for (T& x : tail.items)
                    if (!x.whole()) move(x);
                if (e.new_col > 0) tail.fresh = false, tail.touched = true;
            } else if (one) {
                have_head = true;
                head.asked = r.asked;
                for (T& x : r.items) {
                    if (x.whole() || x.col0 < e.col) {
                        if (!x.whole() && x.col1 > e.col && e.new_row == e.row) x.col1 = x.col1 >= e.old_col ? x.col1 - e.old_col + e.new_col : std::max(e.col, x.col0);
                        head.items.push_back(std::move(x));
                    } else if (x.col0 >= e.old_col) {
                        move(x);
                        if (e.new_row == e.row) head.items.push_back(std::move(x));
                        else tail.items.push_back(std::move(x)), have_tail = true;
                    }
                }
            } else if (r.line == e.row && e.col > 0) {
                have_head = true;
                head.asked = r.asked;
                for (T& x : r.items)
                    if (x.whole() || x.col0 < e.col) head.items.push_back(std::move(x));
            } else if (r.line == e.old_row) {
                have_tail = true;
                if (front) {  // (the lines before it went: it is as it was)
                    tail = std::move(r);
                    for (T& x : tail.items)
                        if (!x.whole()) move(x);
                    if (e.new_col > 0) tail.fresh = false, tail.touched = true;
                } else {
                    for (T& x : r.items)
                        if (!x.whole() && x.col0 >= e.old_col) move(x), tail.items.push_back(std::move(x));
                }
            }
        }
        const auto put = [&](Row r) {
            const auto it = std::ranges::lower_bound(out, r.line, {}, &Row::line);
            if (it != out.end() && it->line == r.line) {
                for (T& x : r.items) it->items.push_back(std::move(x));
                it->fresh = false, it->touched = true;
                return;
            }
            out.insert(it, std::move(r));
        };
        if (have_head) {
            head.line = e.row;
            head.touched = true;
            put(std::move(head));
        }
        if (have_tail) {
            tail.line = e.new_row;
            if (!front) tail.touched = true;
            put(std::move(tail));
        }
        rows_ = std::move(out);
    }

    // The lines farthest from those on show let go of, past `most`.
    void trim(LineSpan near, size_t most) {
        if (rows_.size() <= most || asking_) return;
        const u64 mid = (near.first + near.last) / 2, half = std::max<u64>(most / 2, near.last - near.first);
        std::erase_if(rows_, [&](const Row& r) { return r.line + half < mid || r.line > mid + half; });
    }

    void clear() {
        rows_.clear();
        asking_ = false;
    }

private:
    static constexpr u64 kNone = ~0ull;
    struct Row {
        u64 line = 0;
        u64 asked = kNone;     // being asked about, and its number when that began
        bool fresh = false;    // what it has holds
        bool touched = false;  // changed since it was asked about
        std::vector<T> items;
    };
    auto find(u64 line) const { return std::ranges::lower_bound(rows_, line, {}, &Row::line); }
    auto find(u64 line) { return std::ranges::lower_bound(rows_, line, {}, &Row::line); }

    std::vector<Row> rows_;  // by line
    bool asking_ = false;
};

}  // namespace blit
