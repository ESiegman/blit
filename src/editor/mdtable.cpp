// The Markdown table at the cursor, edited by rows and columns
// (tableedit.hpp).
#include <algorithm>

#include "aligntext.hpp"
#include "tableedit.hpp"

namespace blit {

namespace {

bool blank(char c) { return c == ' ' || c == '\t'; }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

struct MdRow {
    size_t from = 0, to = 0;  // the line in the text, without its end
    std::string prefix;       // before its first cell's bar: indentation, "> ", "/// "
    bool closed = false;      // a bar after the last cell
    std::vector<std::string> cells;                // as written, blanks and all
    std::vector<std::pair<size_t, size_t>> at;     // where each is in the text
};

struct MdTable {
    std::vector<MdRow> rows;  // the header, the line of dashes, the body
    size_t columns = 0;
    std::string nl = "\n";
    bool aligned = false;
    bool spaced = true;  // "| a |", not "|a|"
    bool spaced_dashes = true;  // and "| --- |", not "|---|"
    std::vector<u32> widths;    // each column's, where they are lined up
};

bool read_row(std::string_view text, size_t from, size_t to, MdRow* r) {
    const std::string_view line = text.substr(from, to - from);
    // What is before the first bar: only what quotes or comments a line.
    size_t start = line.find_first_not_of(" \t>/*!#%;");
    bool open = start != std::string_view::npos && line[start] == '|';
    if (!open) {
        start = line.find_first_not_of(" \t>");
        if (start == std::string_view::npos) return false;
    }
    r->from = from;
    r->to = to;
    r->prefix = std::string(line.substr(0, start));
    r->cells.clear();
    r->at.clear();
    size_t cell = open ? start + 1 : start;
    bool bar = open;
    r->closed = false;
    for (size_t i = cell; i < line.size(); ++i) {
        if (line[i] == '\\') {
            ++i;
        } else if (line[i] == '|') {
            r->cells.emplace_back(line.substr(cell, i - cell));
            r->at.emplace_back(from + cell, from + i);
            cell = i + 1;
            bar = true;
        }
    }
    if (trimmed(line.substr(std::min(cell, line.size()))).empty() && !r->cells.empty()) {
        r->closed = true;
    } else {
        r->cells.emplace_back(line.substr(std::min(cell, line.size())));
        r->at.emplace_back(from + std::min(cell, line.size()), to);
    }
    return bar;
}

bool dashes(const MdRow& r) {
    return !r.cells.empty() && std::ranges::all_of(r.cells, [](const std::string& c) {
        std::string_view t = trimmed(c);
        if (t.starts_with(':')) t.remove_prefix(1);
        if (t.ends_with(':')) t.remove_suffix(1);
        return !t.empty() && t.find_first_not_of('-') == std::string_view::npos;
    });
}

bool read_table(std::string_view text, u64 cursor, MdTable* t) {
    const size_t at = std::min(static_cast<size_t>(cursor), text.size());
    auto line_start = [&](size_t i) {
        const size_t nl = i ? text.rfind('\n', i - 1) : std::string_view::npos;
        return nl == std::string_view::npos ? size_t{0} : nl + 1;
    };
    auto line_end = [&](size_t i) { return std::min(text.find('\n', i), text.size()); };
    auto row = [&](size_t start, MdRow* r) {
        size_t e = line_end(start);
        if (e > start && text[e - 1] == '\r') --e;
        return read_row(text, start, e, r);
    };
    MdRow r;
    const size_t here = line_start(at);
    if (!row(here, &r)) return false;
    std::vector<MdRow> up = {r};
    for (size_t s = here; s > 0;) {
        s = line_start(s - 1);
        if (!row(s, &r)) break;
        up.push_back(r);
    }
    std::ranges::reverse(up);
    const size_t own = up.size() - 1;
    for (size_t e = line_end(here); e < text.size();) {
        if (!row(e + 1, &r)) break;
        up.push_back(r);
        e = line_end(e + 1);
    }
    // The line of dashes at or above the cursor's, or the one just below it.
    size_t d = std::min(own + 1, up.size() - 1);
    while (d > 0 && !dashes(up[d])) --d;
    if (d == 0 || up[d].cells.size() != up[d - 1].cells.size()) return false;
    t->rows.assign(std::make_move_iterator(up.begin() + static_cast<std::ptrdiff_t>(d - 1)), std::make_move_iterator(up.end()));
    t->columns = t->rows[0].cells.size();
    const size_t e = line_end(t->rows[0].from);
    if (e > 0 && text[e - 1] == '\r') t->nl = "\r\n";
    // Lined up: each row's bars in the header's columns.
    t->aligned = true;
    std::vector<u32> bars;
    for (const MdRow& w : t->rows) {
        std::vector<u32> mine;
        for (const auto& [a, b] : w.at) mine.push_back(text_columns(text.substr(w.from, b - w.from), 4));
        if (!w.closed && !mine.empty()) mine.pop_back();
        if (&w == &t->rows[0]) bars = mine;
        else if (mine != bars) t->aligned = false;
    }
    auto has_blanks = [](const MdRow& w) { return std::ranges::any_of(w.cells, [](const std::string& c) { return c.empty() || blank(c.front()) || blank(c.back()); }); };
    t->spaced = has_blanks(t->rows[0]);
    t->spaced_dashes = has_blanks(t->rows[1]);
    for (const std::string& c : t->rows[0].cells) t->widths.push_back(std::max(text_columns(c, 4), t->spaced ? 3u : 1u) - (t->spaced ? 2 : 0));
    return true;
}

// The cursor's row and column, and how far it is in the cell's text.
void place(const MdTable& t, u64 cursor, size_t* row, size_t* col, size_t* in) {
    *row = 0;
    while (*row + 1 < t.rows.size() && t.rows[*row + 1].from <= cursor) ++*row;
    const MdRow& r = t.rows[*row];
    *col = 0;
    while (*col + 1 < r.at.size() && r.at[*col + 1].first <= cursor) ++*col;
    const std::string_view cell = r.cells[*col];
    const size_t lead = static_cast<size_t>(trimmed(cell).data() - cell.data()), from = r.at[*col].first + (trimmed(cell).empty() ? 0 : lead);
    *in = cursor > from ? std::min(static_cast<size_t>(cursor) - from, trimmed(cell).size()) : 0;
    *col = std::min(*col, t.columns - 1);
}

template <class T>
void reorder(std::vector<T>& v, const TableEdit& e, size_t at, T fresh) {
    const auto it = v.begin() + static_cast<std::ptrdiff_t>(at);
    if (e.op == TableOp::kMove) std::iter_swap(it, e.after ? it + 1 : it - 1);
    else if (e.op == TableOp::kDelete) v.erase(it);
    else v.insert(e.after ? it + 1 : it, std::move(fresh));
}

// Each row as it is now written, and where cell `col` of row `row` is in its line.
std::vector<std::string> written(const MdTable& t, size_t row, size_t col, size_t* cell_at) {
    const std::string pad = t.spaced ? " " : "";
    std::vector<u32> widths = t.widths;  // (no narrower than they were)
    std::vector<std::string_view> marks;
    for (const std::string& c : t.rows[1].cells) marks.push_back(trimmed(c));
    if (t.aligned)
        for (size_t r = 0; r < t.rows.size(); ++r)
            for (size_t c = 0; c < t.rows[r].cells.size() && c < t.columns; ++c)
                if (r != 1) widths[c] = std::max(widths[c], text_columns(trimmed(t.rows[r].cells[c]), 4));
    // (Room for the dashes: one at least between the colons.)
    for (size_t c = 0; c < t.columns; ++c) {
        const u32 least = 1 + (marks[c].starts_with(':') ? 1 : 0) + (marks[c].ends_with(':') && marks[c].size() > 1 ? 1 : 0);
        widths[c] = std::max(widths[c], t.spaced_dashes || !t.spaced ? least : least > 2 ? least - 2 : 1);
    }
    std::vector<std::string> out;
    for (size_t r = 0; r < t.rows.size(); ++r) {
        const MdRow& w = t.rows[r];
        std::string line = w.prefix + "|";
        for (size_t c = 0; c < w.cells.size(); ++c) {
            const std::string_view cell = trimmed(w.cells[c]);
            const size_t start = line.size();
            size_t lead = pad.size();
            if (!t.aligned || c >= t.columns) {
                // (As written; a cell at the edge of a row with no bars there has no blanks of its own.)
                const bool blanks = r == 1 ? t.spaced_dashes : t.spaced;
                std::string raw = w.cells[c];
                if (cell.empty()) raw = pad + pad;
                else if (blanks && !blank(raw.front())) raw = " " + raw;
                if (!cell.empty() && blanks && !blank(raw.back())) raw += " ";
                lead = cell.empty() ? pad.size() : raw.find_first_not_of(" \t");
                line += raw;
            } else if (r == 1) {
                const bool left = marks[c].starts_with(':'), right = marks[c].ends_with(':') && marks[c].size() > 1;
                const std::string round = t.spaced_dashes ? pad : "";
                const size_t n = widths[c] + (t.spaced_dashes ? 0 : 2 * pad.size()) - (left ? 1 : 0) - (right ? 1 : 0);
                line += round + (left ? ":" : "") + std::string(n, '-') + (right ? ":" : "") + round;
            } else {
                const size_t room = widths[c] - text_columns(cell, 4);
                const bool right = marks[c].ends_with(':') && marks[c].size() > 1, center = right && marks[c].starts_with(':');
                const size_t before = center ? room / 2 : right ? room : 0;
                lead += cell.empty() ? 0 : before;
                line += pad + std::string(before, ' ') + std::string(cell) + std::string(room - before, ' ') + pad;
            }
            if (r == row && c == col) *cell_at = start + lead;
            line += "|";
        }
        out.push_back(std::move(line));
    }
    return out;
}

// The lines of the table that are written otherwise now than in `old`, one
// of those perhaps `gone`, one of the new ones perhaps `fresh`; the cursor
// `in` bytes into what cell `col` of row `row` says.
void changes_of(const MdTable& t, const std::vector<MdRow>& old, std::string_view text, size_t gone, size_t fresh, size_t row, size_t col, size_t in, TableResult* out) {
    size_t cell_at = 0;
    const std::vector<std::string> lines = written(t, row, col, &cell_at);
    // (o: the old row, n: the new.)
    i64 shift = 0;
    for (size_t o = 0, n = 0; o < old.size() || n < lines.size();) {
        if (o == gone) {
            const u64 from = old[o - 1].to;
            out->changes.push_back({from, old[o].to, ""});
            shift -= static_cast<i64>(old[o].to - from);
            ++o;
            continue;
        }
        if (n == fresh) {
            out->changes.push_back({old[o - 1].to, old[o - 1].to, t.nl + lines[n]});
            if (n == row) out->cursor = static_cast<u64>(static_cast<i64>(old[o - 1].to) + shift) + t.nl.size() + cell_at + in;
            shift += static_cast<i64>(t.nl.size() + lines[n].size());
            ++n;
            continue;
        }
        if (n == row) out->cursor = static_cast<u64>(static_cast<i64>(old[o].from) + shift) + cell_at + in;
        if (lines[n] != text.substr(old[o].from, old[o].to - old[o].from)) {
            out->changes.push_back({old[o].from, old[o].to, lines[n]});
            shift += static_cast<i64>(lines[n].size()) - static_cast<i64>(old[o].to - old[o].from);
        }
        ++o, ++n;
    }
}

}  // namespace

TableResult markdown_table_edit(std::string_view text, u64 cursor, const TableEdit& e) {
    TableResult out;
    MdTable t;
    if (!read_table(text, cursor, &t)) return out;
    out.found = true;
    size_t row = 0, col = 0, in = 0;
    place(t, cursor, &row, &col, &in);
    const std::vector<MdRow> old = t.rows;
    size_t gone = ~size_t{0}, fresh = ~size_t{0};  // the row taken out (of the old), put in (of the new)
    if (e.column) {
        if (e.op == TableOp::kMove && (e.after ? col + 1 >= t.columns : col == 0)) return out.why = e.after ? "It is the last column" : "It is the first column", out;
        if (e.op == TableOp::kDelete && t.columns == 1) return out.why = "It is the table's only column", out;
        for (size_t r = 0; r < t.rows.size(); ++r) {
            std::vector<std::string>& cells = t.rows[r].cells;
            if (cells.size() < t.columns) cells.resize(t.columns);  // (a short row: its other cells are empty)
            const std::string bar = t.spaced_dashes ? " --- " : "---";
            reorder(cells, e, col, r == 1 ? bar : std::string());
        }
        reorder(t.widths, e, col, t.spaced_dashes || !t.spaced ? 3u : 1u);
        t.columns += e.op == TableOp::kInsert ? 1 : 0;
        t.columns -= e.op == TableOp::kDelete ? 1 : 0;
        if (e.op == TableOp::kMove) col += e.after ? 1 : size_t(-1);
        if (e.op == TableOp::kInsert) col += e.after ? 1 : 0, in = 0;
        if (e.op == TableOp::kDelete) col = std::min(col, t.columns - 1), in = 0;
    } else {
        if (row < 2) {
            if (e.op != TableOp::kInsert || !e.after) return out.why = "The header stays the table's first row", out;
            row = 1;  // (under the header: the body's first row)
        }
        if (e.op == TableOp::kMove && (e.after ? row + 1 >= t.rows.size() : row == 2)) return out.why = e.after ? "It is the last row" : "The header stays the table's first row", out;
        if (e.op == TableOp::kDelete) {
            gone = row;
            t.rows.erase(t.rows.begin() + static_cast<std::ptrdiff_t>(row));
            row = std::min(row, t.rows.size() - 1);
            if (row == 1) row = 0;
            in = 0;
        } else if (e.op == TableOp::kInsert) {
            fresh = row + (e.after ? 1 : 0);
            MdRow r;
            r.prefix = t.rows[row].prefix;
            r.cells.resize(t.columns);
            t.rows.insert(t.rows.begin() + static_cast<std::ptrdiff_t>(fresh), std::move(r));
            row = fresh;
            in = 0;
        } else {
            const size_t other = e.after ? row + 1 : row - 1;
            std::swap(t.rows[row].cells, t.rows[other].cells);
            row = other;
        }
    }
    changes_of(t, old, text, gone, fresh, row, col, in, &out);
    return out;
}

TableResult markdown_table_go(std::string_view text, u64 cursor, TableGo go) {
    TableResult out;
    MdTable t;
    if (!read_table(text, cursor, &t)) return out;
    const size_t at = std::min(static_cast<size_t>(cursor), text.size());
    if (at < t.rows[0].from || at > t.rows.back().to) return out;  // (under it, or over it)
    out.found = true;
    size_t row = 0, col = 0, in = 0;
    place(t, cursor, &row, &col, &in);
    const std::vector<MdRow> old = t.rows;
    size_t fresh = ~size_t{0};
    if (go == TableGo::kNext) {
        if (row == 1) row = 2, col = 0;
        else if (++col >= t.columns) col = 0, row += row == 0 ? 2 : 1;
    } else if (go == TableGo::kBefore) {
        if (row == 1) row = 0, col = t.columns - 1;
        else if (col > 0) --col;
        else if (row > 0) row -= row == 2 ? 2 : 1, col = t.columns - 1;
    } else {
        const auto empty = [](const MdRow& r) { return std::ranges::all_of(r.cells, [](const std::string& c) { return trimmed(c).empty(); }); };
        if (row > 2 && row + 1 == t.rows.size() && empty(t.rows[row])) {  // (done with the table: on under it)
            const size_t from = old[row - 1].to, to = old[row].to;
            const size_t next = to < text.size() ? text.find_first_not_of(" \t\r", to + 1) : std::string_view::npos;
            const bool room = next != std::string_view::npos && text[next] == '\n';  // (an empty line there)
            out.changes.push_back({from, to, room ? "" : t.nl + t.rows[row].prefix});
            out.cursor = room ? from + t.nl.size() : from + t.nl.size() + t.rows[row].prefix.size();
            return out;
        }
        row = row < 2 ? 2 : row + 1;
    }
    for (MdRow& r : t.rows)
        if (r.cells.size() < t.columns) r.cells.resize(t.columns);  // (a short row: its other cells are empty)
    if (row >= t.rows.size()) {
        MdRow r;
        r.prefix = t.rows.back().prefix;
        r.cells.resize(t.columns);
        fresh = row = t.rows.size();
        t.rows.push_back(std::move(r));
    }
    t.aligned = true, t.spaced = t.spaced_dashes = true;
    t.widths.assign(t.columns, 3);
    changes_of(t, old, text, ~size_t{0}, fresh, row, col, col < t.rows[row].cells.size() ? trimmed(t.rows[row].cells[col]).size() : 0, &out);
    return out;
}

std::vector<std::pair<u64, u64>> markdown_table_column(std::string_view text, u64 cursor) {
    MdTable t;
    std::vector<std::pair<u64, u64>> out;
    if (!read_table(text, cursor, &t)) return out;
    size_t row = 0, col = 0, in = 0;
    place(t, cursor, &row, &col, &in);
    for (size_t r = 2; r < t.rows.size(); ++r)
        if (col < t.rows[r].at.size()) out.emplace_back(t.rows[r].at[col].first, t.rows[r].at[col].second);
    return out;
}

}  // namespace blit
