// Text in columns (appcolumns.hpp). What each command does to the text is
// worked out apart from the window: aligntext.hpp, numbercol.hpp,
// tableedit.hpp. Here: which lines, places and numbers are meant, the
// questions, and the changes made as one undo step.
#include "appcolumns.hpp"

#include <algorithm>
#include <memory>

#include "aligntext.hpp"
#include "doc.hpp"
#include "numbercol.hpp"
#include "utf8.hpp"
#include "vim.hpp"

namespace blit {

namespace {

// A line of the text without its end, and where it starts.
std::string line_text(const Editor& ed, u64 line, u64* start) {
    *start = ed.buf.line_start(line);
    return ed.buf.text(*start, ed.line_end(line) - *start);
}

bool blank_line(const Editor& ed, u64 line) {
    u64 start = 0;
    return line_text(ed, line, &start).find_first_not_of(" \t\r") == std::string::npos;
}

// The last line a range is on: one that ends at a line's start leaves that line out.
u64 last_line(const Editor& ed, u64 lo, u64 hi) {
    const u64 l = ed.buf.line_of(hi);
    return hi > lo && l > ed.buf.line_of(lo) && hi == ed.buf.line_start(l) ? l - 1 : l;
}

// The lines that are chosen: those of what is selected or of the carets,
// else the lines around the cursor up to a blank one.
std::vector<u64> lines_chosen(const Editor& ed, const std::vector<std::pair<u64, u64>>& ranges) {
    std::vector<u64> out;
    if (ranges.size() == 1 && ranges[0].first == ranges[0].second) {
        u64 a = ed.buf.line_of(ranges[0].first), b = a;
        if (blank_line(ed, a)) return {};
        while (a > 0 && !blank_line(ed, a - 1)) --a;
        while (b + 1 < ed.buf.line_count() && !blank_line(ed, b + 1)) ++b;
        for (u64 l = a; l <= b; ++l) out.push_back(l);
        return out;
    }
    for (const auto& [lo, hi] : ranges)
        for (u64 l = ed.buf.line_of(lo); l <= last_line(ed, lo, hi); ++l)
            if (out.empty() || l > out.back()) out.push_back(l);
    return out;
}

bool c_like(const std::string& lang) {
    const MatrixSyntax* s = matrix_syntax(lang);
    return s && s->sizes == MatrixSyntax::kAfterName;
}

}  // namespace

struct ColumnsFeature::Numbers {
    std::vector<ColumnNumber> all;
    std::vector<u64> line_at;  // where the line each is in starts
};

Doc* ColumnsFeature::writable() {
    Doc* d = docs_.front_doc();
    if (!d || !d->has_own_text()) return nullptr;
    if (d->read_only) return status_.notify("This file is read-only"), nullptr;
    return d;
}

void ColumnsFeature::align(bool every) {
    if (!writable()) return;
    status_.ask(every ? "Align on every" : "Align on", "", [this, every](const std::string& typed) { align_on(typed, every); });
    status_.find_ask_footer("One character, or a pattern as / takes");
}

void ColumnsFeature::align_on(const std::string& typed, bool every) {
    Doc* d = typed.empty() ? nullptr : writable();
    if (!d) return;
    const Editor& ed = d->ed;
    const std::vector<u64> on = lines_chosen(ed, docs_.front_chosen());
    const bool sign = decode_utf8(reinterpret_cast<const u8*>(typed.data()), typed.size()).len == typed.size();
    Vim::Pattern p;
    if (!sign) {
        p = Vim::parse_pattern(typed);
        if (!p.error.empty()) return status_.refuse(p.error);
    }
    std::vector<AlignLine> lines;
    std::vector<u64> starts;
    bool any = false;
    for (const u64 l : on) {
        u64 start = 0;
        AlignLine a{line_text(ed, l, &start), {}};
        if (sign) {
            a.marks = align_marks(a.text, typed);
        } else {
            Vim::each_whole(std::string_view(a.text), p, 0, a.text.size(), false, [&](const RegexMatch& m) {
                if (m.end > a.text.size()) return false;
                a.marks.emplace_back(m.start, m.end);
                return true;
            });
        }
        any = any || !a.marks.empty();
        lines.push_back(std::move(a));
        starts.push_back(start);
    }
    if (!any) return status_.notify("No " + typed + " in the lines to align");
    const std::vector<std::string> made = align_lines(lines, every, typed == "," || typed == ":" || typed == ";", ed.tab_width);
    std::vector<TextChange> changes;
    for (size_t i = 0; i < made.size(); ++i)
        if (made[i] != lines[i].text) changes.push_back({starts[i], starts[i] + lines[i].text.size(), made[i]});
    if (changes.empty()) return status_.notify("Already aligned");
    docs_.front_changes(changes, {starts[0]});
}

void ColumnsFeature::sequence() {
    Doc* d = writable();
    if (!d) return;
    const std::vector<std::pair<u64, u64>> places = docs_.front_chosen();
    if (places.size() == 1 && last_line(d->ed, places[0].first, places[0].second) == d->ed.buf.line_of(places[0].first))
        return status_.notify("Put a caret on each line to fill, or select the lines");
    // (Over a number: that one to start with.)
    std::string first = "1";
    const u64 line = d->ed.buf.line_of(places[0].first);
    u64 start = 0;
    const std::string text = line_text(d->ed, line, &start);
    if (places.size() > 1) {
        const std::vector<ColumnNumber> n = numbers_in(text, static_cast<size_t>(places[0].first - start), static_cast<size_t>(places[0].second - start), false);
        if (n.size() == 1) first = text.substr(n[0].start, n[0].end - n[0].start);
    }
    status_.ask("Fill with a sequence from", first, [this](const std::string& typed) { sequence_put(typed); });
    status_.find_ask_footer("Start step base width, as in 0 1 hex 4");
}

void ColumnsFeature::sequence_put(const std::string& typed) {
    Doc* d = writable();
    if (!d) return;
    const Editor& ed = d->ed;
    std::vector<std::pair<u64, u64>> places = docs_.front_chosen();
    if (places.size() == 1) {
        // Lines selected: before the first word of each that has one.
        const auto [lo, hi] = places[0];
        places.clear();
        for (u64 l = ed.buf.line_of(lo); l <= last_line(ed, lo, hi); ++l) {
            u64 start = 0;
            const size_t word = line_text(ed, l, &start).find_first_not_of(" \t\r");
            if (word != std::string::npos) places.emplace_back(start + word, start + word);
        }
    }
    std::vector<std::string> values;
    std::string why;
    if (!number_sequence(typed, places.size(), &values, &why)) return status_.refuse("Sequence: " + why);
    std::vector<TextChange> changes;
    std::vector<u64> carets;
    i64 shift = 0;
    for (size_t i = 0; i < places.size(); ++i) {
        const auto [lo, hi] = places[i];
        changes.push_back({lo, hi, values[i]});
        shift += static_cast<i64>(values[i].size()) - static_cast<i64>(hi - lo);
        carets.push_back(static_cast<u64>(static_cast<i64>(hi) + shift));
    }
    docs_.front_changes(changes, carets);
}

ColumnsFeature::Numbers ColumnsFeature::numbers_chosen() {
    Numbers out;
    const Doc* d = docs_.front_doc();
    if (!d || !d->has_own_text()) return out;
    const Editor& ed = d->ed;
    const std::string lang = docs_.code_language();
    std::vector<std::pair<u64, u64>> ranges = docs_.front_chosen();
    const bool none = ranges.size() == 1 && ranges[0].first == ranges[0].second;
    if (none) {
        const std::string text = docs_.front_text();
        std::vector<std::pair<u64, u64>> column = markdown_table_column(text, ranges[0].first);
        if (const MatrixSyntax* s = matrix_syntax(lang); column.empty() && s) {
            u64 code_lo = 0, code_hi = 0;  // (a note's cell read by itself)
            docs_.code_around(ranges[0].first, &code_lo, &code_hi);
            column = matrix_column(std::string_view(text).substr(code_lo, code_hi - code_lo), ranges[0].first - code_lo, *s);
            for (auto& [lo, hi] : column) lo += code_lo, hi += code_lo;
        }
        if (!column.empty()) ranges = std::move(column);
    }
    for (const auto& [lo, hi] : ranges) {
        for (u64 l = ed.buf.line_of(lo); l <= last_line(ed, lo, hi); ++l) {
            u64 start = 0;
            const std::string text = line_text(ed, l, &start);
            const size_t from = lo > start ? static_cast<size_t>(lo - start) : 0, to = std::min(static_cast<size_t>(hi - start), text.size());
            for (ColumnNumber& n : numbers_in(text, lo == hi ? 0 : from, lo == hi ? text.size() : to, c_like(lang))) {
                if (lo == hi && (from < n.start || from > n.end)) continue;  // (a caret: the number it is at)
                if (!out.all.empty() && out.line_at.back() + out.all.back().end > start + n.start) continue;  // (had already)
                out.all.push_back(std::move(n));
                out.line_at.push_back(start);
            }
        }
    }
    return out;
}

void ColumnsFeature::arithmetic(bool multiply) {
    if (!writable()) return;
    const Numbers now = numbers_chosen();
    if (now.all.empty()) return status_.notify("No numbers in what is selected");
    status_.ask(multiply ? "Multiply by" : "Add", "", [this, multiply](const std::string& typed) -> std::string {
        if (typed.empty() || !writable()) return {};
        const Numbers n = numbers_chosen();
        std::vector<std::string> made;
        std::string why;
        if (!numbers_changed(n.all, multiply, typed, &made, &why)) return "Nothing changed: " + why;
        std::vector<TextChange> changes;
        for (size_t i = 0; i < made.size(); ++i) changes.push_back({n.line_at[i] + n.all[i].start, n.line_at[i] + n.all[i].end, made[i]});
        if (!changes.empty()) docs_.front_changes(changes, {changes[0].at});
        return {};
    });
    status_.find_ask_footer(std::to_string(now.all.size()) + (now.all.size() == 1 ? " number" : " numbers") + ": 5, -1, 0x10, 1.5, 1 << 4");
}

void ColumnsFeature::sum() {
    const Numbers n = numbers_chosen();
    std::vector<std::string> rows;
    std::string why;
    if (!numbers_sum(n.all, &rows, &why)) return status_.notify("Sum: " + why, 1);
    const std::string of = std::to_string(n.all.size()) + (n.all.size() == 1 ? " number" : " numbers");
    status_.notify("Sum of " + of + ": " + rows[0]);
    status_.find_preview_item("Copy the sum of " + of, rows, 0, nullptr, [this, rows](int i) {
        if (i >= 0 && static_cast<size_t>(i) < rows.size()) input_.clip_set(rows[static_cast<size_t>(i)]);
    }, nullptr);
}

void ColumnsFeature::table(const TableEdit& edit) {
    const Doc* d = writable();
    if (!d) return;
    const std::string text = docs_.front_text();
    const u64 cursor = d->ed.cursor();
    TableResult r = markdown_table_edit(text, cursor, edit);
    if (const MatrixSyntax* s = matrix_syntax(docs_.code_language()); !r.found && s) {
        u64 code_lo = 0, code_hi = 0;
        docs_.code_around(cursor, &code_lo, &code_hi);
        r = matrix_edit(std::string_view(text).substr(code_lo, code_hi - code_lo), cursor - code_lo, *s, edit);
        for (TextChange& c : r.changes) c.at += code_lo, c.to += code_lo;
        r.cursor += code_lo;
    }
    if (!r.found) return status_.notify("No table or matrix at the cursor");
    if (!r.why.empty()) return status_.notify(r.why);
    if (docs_.front_changes(r.changes, {r.cursor}) && !r.note.empty()) status_.notify(r.note, 1);
}

}  // namespace blit
