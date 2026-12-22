// The matrix literal at the cursor, edited by rows and columns
// (tableedit.hpp). The text is read once for its brackets, strings and
// comments (Reader), the matrix found among them (find), the change worked
// out with as little of the text touched as can be, and the result read
// again: one that did not come out as meant is not made.
#include <algorithm>
#include <map>
#include <optional>

#include "tableedit.hpp"

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};
constexpr size_t kMost = 16u << 20;  // (a text larger than this is not read for a matrix)

bool blank(char c) { return c == ' ' || c == '\t'; }
bool space(char c) { return blank(c) || c == '\n' || c == '\r'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool in_word(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

struct Bracket {
    size_t open = 0, close = 0;  // where they are
    size_t parent = kNone;
    std::vector<size_t> commas;  // between what is directly in it
    bool statements = false;     // a ; directly in it: a block, not a list
    bool lists = false;          // one of the brackets the language writes a list with
};

// The text's brackets, and the text with its comments blanked out and its
// strings' insides made x's (so that a bracket in one is none).
struct Reader {
    std::string_view raw;
    const MatrixSyntax& syn;
    std::string mask;
    std::vector<Bracket> all;  // by where they open

    Reader(std::string_view text, const MatrixSyntax& s) : raw(text), syn(s), mask(text) { read(); }

    void hide(size_t from, size_t to, char with) {
        for (size_t i = from; i < std::min(to, mask.size()); ++i)
            if (mask[i] != '\n' && mask[i] != '\r') mask[i] = with;
    }
    size_t line_end(size_t i) const { return std::min(raw.find('\n', i), raw.size()); }

    // Past the string that starts at i; one that is not closed ends with its line.
    size_t string_end(size_t i) const {
        const char q = raw[i];
        if (syn.triple_quotes && raw.substr(i, 3) == std::string(3, q)) {
            const size_t e = raw.find(std::string(3, q), i + 3);
            return e == std::string_view::npos ? raw.size() : e + 3;
        }
        for (size_t k = i + 1; k < raw.size(); ++k) {
            if (raw[k] == '\n') return k;
            if (raw[k] == '\\' && !syn.blanks_separate) ++k;
            else if (raw[k] == q) {
                if (syn.blanks_separate && k + 1 < raw.size() && raw[k + 1] == q) ++k;  // (MATLAB doubles a quote)
                else return k + 1;
            }
        }
        return raw.size();
    }
    // A ' that starts a string, not a transpose (MATLAB) or a digit separator (C++).
    bool quote(size_t i) const {
        if (raw[i] == '"') return true;
        if (raw[i] != '\'') return false;
        const char before = i ? raw[i - 1] : ' ';
        if (syn.blanks_separate) return !(in_word(before) || before == ')' || before == ']' || before == '}' || before == '\'' || before == '.');
        if (syn.sizes == MatrixSyntax::kInType && !(i + 2 < raw.size() && (raw[i + 2] == '\'' || raw[i + 1] == '\\'))) return false;  // (Rust's 'a)
        return !(digit(before) && i + 1 < raw.size() && in_word(raw[i + 1]));
    }

    void read() {
        std::vector<size_t> open;
        for (size_t i = 0; i < raw.size();) {
            const char c = raw[i];
            const bool line_first = i == 0 || raw[i - 1] == '\n';
            if (syn.blanks_separate && line_first && raw.substr(i, line_end(i) - i).find_first_not_of(" \t\r%{") == std::string_view::npos && raw.substr(i, line_end(i) - i).contains("%{")) {
                size_t e = raw.find("%}", i);
                e = e == std::string_view::npos ? raw.size() : e + 2;
                hide(i, e, ' ');
                i = e;
                continue;
            }
            if (!syn.line_comment.empty() && raw.substr(i).starts_with(syn.line_comment)) {
                const size_t e = line_end(i);
                hide(i, e, ' ');
                i = e;
                continue;
            }
            if (syn.c_comments && raw.substr(i).starts_with("/*")) {
                size_t e = raw.find("*/", i + 2);
                e = e == std::string_view::npos ? raw.size() : e + 2;
                hide(i, e, ' ');
                i = e;
                continue;
            }
            if (syn.blanks_separate && raw.substr(i).starts_with("...")) {  // (the row goes on in the next line)
                const size_t e = line_end(i);
                for (size_t k = i; k <= e && k < mask.size(); ++k) mask[k] = ' ';
                i = e + 1;
                continue;
            }
            if (syn.raw_strings && c == '"' && i && raw[i - 1] == 'R') {
                const size_t p = raw.find('(', i);
                size_t e = p == std::string_view::npos || p - i > 17 ? kNone : raw.find(")" + std::string(raw.substr(i + 1, p - i - 1)) + "\"", p);
                e = e == kNone ? string_end(i) : raw.find('"', e) + 1;
                hide(i, e, 'x');
                i = e;
                continue;
            }
            if (quote(i)) {
                const size_t e = string_end(i);
                hide(i, e, 'x');
                i = e;
                continue;
            }
            if (c == '\\' && !syn.blanks_separate && line_end(i) - i <= 2 && std::ranges::all_of(raw.substr(i + 1, line_end(i) - i - 1), space)) mask[i] = ' ';  // (a line that goes on)
            if (c == '(' || c == '[' || c == '{') {
                all.push_back({i, kNone, open.empty() ? kNone : open.back(), {}, false, syn.open.contains(c)});
                open.push_back(all.size() - 1);
            } else if (c == ')' || c == ']' || c == '}') {
                const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
                // (One left open inside is no bracket of ours.)
                size_t k = open.size();
                while (k > 0 && raw[all[open[k - 1]].open] != want) --k;
                if (k > 0) {
                    all[open[k - 1]].close = i;
                    open.resize(k - 1);
                }
            } else if (!open.empty() && c == ',') {
                all[open.back()].commas.push_back(i);
            } else if (!open.empty() && c == ';') {
                all[open.back()].statements = true;
            }
            ++i;
        }
    }

    size_t at_open(size_t pos) const {
        const auto it = std::ranges::lower_bound(all, pos, {}, &Bracket::open);
        return it != all.end() && it->open == pos ? static_cast<size_t>(it - all.begin()) : kNone;
    }
    size_t past_space(size_t i, size_t to) const {
        while (i < to && space(mask[i])) ++i;
        return i;
    }
    size_t before_space(size_t from, size_t i) const {
        while (i > from && space(mask[i - 1])) --i;
        return i;
    }
    // What is between a list's commas, blanks and comments off: [from, to)
    // of each. (A comma after the last one ends the list; false: one is empty.)
    bool elements(const Bracket& b, std::vector<std::pair<size_t, size_t>>* out) const {
        out->clear();
        size_t from = b.open + 1;
        for (size_t k = 0; k <= b.commas.size(); ++k) {
            const size_t to = k < b.commas.size() ? b.commas[k] : b.close;
            const size_t a = past_space(from, to), e = before_space(a, to);
            if (a == e) return k == b.commas.size() && k > 0;
            out->emplace_back(a, e);
            from = to + 1;
        }
        return true;
    }
    // The list that all of [from, to) is, if it is one.
    size_t list_at(size_t from, size_t to) const {
        const size_t n = at_open(from);
        return n != kNone && all[n].lists && all[n].close != kNone && all[n].close + 1 == to && !all[n].statements ? n : kNone;
    }
    // The lists a list is made of (none unless all it has are lists).
    std::vector<size_t> lists_in(size_t n) const {
        std::vector<std::pair<size_t, size_t>> e;
        std::vector<size_t> out;
        if (all[n].close == kNone || all[n].statements || !elements(all[n], &e)) return {};
        for (const auto& [a, b] : e) {
            out.push_back(list_at(a, b));
            if (out.back() == kNone) return {};
        }
        return out;
    }
};

struct Field {
    size_t from = 0, a = 0, b = 0, to = 0;  // its place [from, to) between separators, and what is written there [a, b)
};
struct MatrixRow {
    size_t from = 0, to = 0;     // the row, its own brackets with it
    std::vector<Field> fields;
    size_t sep = kNone;          // the , or ; after it
    size_t note_end = 0;         // past what follows it on its line that is a comment's (else past the separator, or the row)
    size_t after() const { return sep == kNone ? to : sep + 1; }
};
struct Matrix {
    size_t in = kNone;           // the bracket it is in
    std::vector<MatrixRow> rows;
    bool one_row = false;        // a list of plain values: it has columns only
    bool own_lines = false;      // each row on a line of its own
};

// A row's fields between commas in [from, to).
void comma_fields(const Reader& r, const std::vector<size_t>& commas, size_t from, size_t to, MatrixRow* row) {
    for (size_t k = 0; k <= commas.size(); ++k) {
        const size_t end = k < commas.size() ? commas[k] : to;
        const size_t a = r.past_space(from, end), b = r.before_space(a, end);
        if (a == b && k == commas.size()) return;
        row->fields.push_back({from, a, b, end});
        from = end + 1;
    }
}

// Whether the blanks before mask[q] end a cell, p the last sign before them:
// "[1 -2]" is two cells, "[1 - 2]" and "[a' * b]" one.
bool blank_separates(const Reader& r, size_t p, size_t q, size_t to) {
    static constexpr std::string_view kOperators = "+-*/\\^=<>&|~:@";
    const char before = r.mask[p], c = r.mask[q], next = q + 1 < to ? r.mask[q + 1] : ' ';
    if (kOperators.contains(before)) return false;
    if (c == '+' || c == '-') return !space(next) && next != '=';
    if (c == '~') return next != '=';
    if (c == '.') return digit(next);
    if (c == '@') return true;
    return !kOperators.contains(c);
}

// The rows of a matrix written with ; or line ends between them.
void blank_rows(const Reader& r, size_t in, Matrix* m) {
    const Bracket& b = r.all[in];
    MatrixRow row;
    size_t field = kNone, last = 0;  // where the cell being read starts, and past its last sign
    bool comma = true;               // nothing since a comma, or the row's start
    auto end_field = [&](size_t next_from) {
        if (field != kNone) row.fields.back().a = field, row.fields.back().b = last, row.fields.back().to = next_from;
        field = kNone;
    };
    auto end_row = [&](size_t sep) {
        end_field(last);
        if (!row.fields.empty()) {
            row.from = row.fields.front().a;
            row.fields.front().from = row.from;
            row.to = row.fields.back().b;
            row.fields.back().to = row.to;
            row.sep = sep;
            m->rows.push_back(std::move(row));
        } else if (sep != kNone && !m->rows.empty() && m->rows.back().sep == kNone) {
            m->rows.back().sep = sep;
        }
        row = {};
        comma = true;
    };
    for (size_t i = b.open + 1; i < b.close;) {
        const char c = r.mask[i];
        if (c == '\n' || c == ';') {
            end_row(c == ';' ? i : kNone);
            ++i;
        } else if (c == ',') {
            end_field(i);
            comma = true;
            ++i;
        } else if (space(c)) {
            ++i;
        } else {
            const bool gap = i > 0 && field != kNone && last < i;
            if (gap && blank_separates(r, last - 1, i, b.close)) {
                end_field(last);
                comma = true;
            }
            if (comma) {
                const size_t from = row.fields.empty() ? i : row.fields.back().to + 1;
                row.fields.push_back({from, i, i, i});
                field = i;
                comma = false;
            }
            const size_t n = r.at_open(i);
            i = n != kNone && r.all[n].close != kNone ? r.all[n].close + 1 : i + 1;
            last = i;
        }
    }
    end_row(kNone);
}

size_t line_of(std::string_view s, size_t from, size_t to) { return static_cast<size_t>(std::ranges::count(s.substr(from, to - from), '\n')); }

void finish(const Reader& r, Matrix* m) {
    const size_t close = r.all[m->in].close;
    m->own_lines = m->rows.size() > 1;
    for (size_t k = 0; k < m->rows.size(); ++k) {
        MatrixRow& row = m->rows[k];
        const size_t from = row.after(), stop = std::min(r.line_end(from), close);
        row.note_end = from;
        if (r.before_space(from, stop) == from) {  // (no code after it on its line)
            size_t e = stop;
            while (e > from && (space(r.raw[e - 1]) || (e == stop && r.raw[e - 1] == '\\'))) --e;  // (a macro's \ is no comment)
            row.note_end = e;
        }
        if (k > 0 && line_of(r.raw, m->rows[k - 1].to, row.from) == 0) m->own_lines = false;
    }
}

// The list inside those that hold only it ({{1, 2}} as std::array has it),
// where the language writes one so.
size_t unwrapped(const Reader& r, size_t n) {
    if (!r.syn.double_brackets) return n;
    for (std::vector<size_t> in = r.lists_in(n); in.size() == 1; in = r.lists_in(n)) n = in[0];
    return n;
}

// The list whose lists are the rows, given one of them or a list around
// them that holds only it.
size_t rows_in(const Reader& r, size_t n) {
    for (std::vector<size_t> in = r.lists_in(n); in.size() == 1 && !r.lists_in(in[0]).empty(); in = r.lists_in(n)) n = in[0];
    if (!r.syn.double_brackets || r.lists_in(n).size() > 1) return n;
    // One row here: a row in brackets of its own, or the only one.
    std::vector<size_t> around = {n};
    for (size_t p = r.all[n].parent; p != kNone && r.all[p].lists && !r.lists_in(p).empty(); p = r.all[p].parent) {
        if (r.lists_in(p).size() > 1) return p;
        around.push_back(p);
    }
    return around.size() > 1 ? around[around.size() - 2] : n;  // (the outermost is the array's own second pair)
}

bool matrix_of(const Reader& r, size_t n, Matrix* m) {
    const std::vector<size_t> rows = r.lists_in(n);
    if (rows.empty()) return false;
    m->in = n;
    m->rows.clear();
    std::vector<std::pair<size_t, size_t>> e;
    r.elements(r.all[n], &e);
    for (size_t k = 0; k < rows.size(); ++k) {
        const Bracket& b = r.all[unwrapped(r, rows[k])];
        std::vector<std::pair<size_t, size_t>> cells;
        if (!r.elements(b, &cells)) return false;
        MatrixRow row;
        row.from = e[k].first;
        row.to = e[k].second;
        if (k < r.all[n].commas.size()) row.sep = r.all[n].commas[k];
        comma_fields(r, b.commas, b.open + 1, b.close, &row);
        if (row.fields.empty()) return false;
        m->rows.push_back(std::move(row));
    }
    finish(r, m);
    return true;
}

// The matrix the cursor is in: the innermost list of lists, or list of
// values where it is in none.
bool find(const Reader& r, size_t cursor, Matrix* m) {
    size_t n = kNone;
    for (size_t k = 0; k < r.all.size() && r.all[k].open < cursor; ++k)
        if (r.all[k].close != kNone && r.all[k].close >= cursor) n = k;
    if (n == kNone && cursor < r.raw.size()) n = r.at_open(cursor);  // (on the outermost bracket itself)
    for (; n != kNone; n = r.all[n].parent) {
        if (!r.all[n].lists || r.all[n].close == kNone) continue;
        if (r.syn.blanks_separate) {
            *m = {};
            m->in = n;
            blank_rows(r, n, m);
            if (m->rows.empty()) continue;
            finish(r, m);
            return true;
        }
        std::vector<std::pair<size_t, size_t>> e;
        if (r.all[n].statements || !r.elements(r.all[n], &e) || e.empty()) continue;
        if (!r.lists_in(n).empty()) {
            if (matrix_of(r, rows_in(r, n), m)) return true;
            continue;
        }
        // Values: a row of the list of lists around it, or a row alone.
        if (const size_t p = r.all[n].parent; p != kNone && r.all[p].lists && !r.lists_in(p).empty() && matrix_of(r, rows_in(r, p), m)) return true;
        *m = {};
        m->in = n;
        m->one_row = true;
        MatrixRow row;
        row.from = r.all[n].open;
        row.to = r.all[n].close + 1;
        row.note_end = row.to;
        comma_fields(r, r.all[n].commas, r.all[n].open + 1, r.all[n].close, &row);
        m->rows.push_back(std::move(row));
        return true;
    }
    return false;
}

void place(const Matrix& m, size_t cursor, size_t* row, size_t* col, size_t* in) {
    *row = *col = 0;
    while (*row + 1 < m.rows.size() && m.rows[*row + 1].from <= cursor) ++*row;
    const std::vector<Field>& f = m.rows[*row].fields;
    while (*col + 1 < f.size() && f[*col + 1].from <= cursor) ++*col;
    *in = cursor > f[*col].a ? std::min(cursor - f[*col].a, f[*col].b - f[*col].a) : 0;
}

// A cell for a new row or column beside `cells`: 0, or an empty string or
// false where that is what they all are; a list's own shape kept.
std::string fresh_cell(const std::vector<std::string_view>& cells, const MatrixSyntax& syn) {
    auto all = [&](auto f) { return !cells.empty() && std::ranges::all_of(cells, f); };
    if (all([](std::string_view c) { return c.starts_with('"') && c.ends_with('"'); })) return "\"\"";
    if (all([](std::string_view c) { return c.starts_with('\'') && c.ends_with('\''); })) return syn.c_comments ? "'\\0'" : "''";
    if (all([](std::string_view c) { return c == "true" || c == "false"; })) return "false";
    if (all([](std::string_view c) { return c == "True" || c == "False"; })) return "False";
    if (!cells.empty() && syn.open.contains(cells[0][0]) && !syn.blanks_separate) {
        std::string out;
        bool value = false;
        for (const char c : cells[0]) {
            const bool shape = space(c) || c == ',' || std::string_view("[]{}").contains(c);
            if (shape) out += c;
            else if (!value) out += '0';
            value = !shape;
        }
        return out;
    }
    return "0";
}

// How far each cell is from where its column starts, where every row is
// lined up with the others: for column 0 in blanks before the row, for the
// rest in the blanks their fields start with.
struct Layout {
    bool plain = true;                    // the blanks are spaces and nothing else: they can be shared out anew
    std::vector<size_t> lead, trail;      // each place's own: the least any row has
    std::vector<std::vector<size_t>> extra;  // and each cell's more than that, before it
    std::vector<std::vector<size_t>> extra_after;
};

Layout layout_of(const Reader& r, Matrix& m, size_t columns) {
    Layout out;
    auto spaces = [&](size_t a, size_t b) { return r.raw.substr(a, b - a).find_first_not_of(' ') == std::string_view::npos; };
    if (r.syn.blanks_separate && m.own_lines) {
        // The first cells right-aligned: what is before one belongs to it.
        size_t least = kNone;
        std::vector<size_t> col;
        for (const MatrixRow& row : m.rows) {
            const size_t nl = r.raw.rfind('\n', row.from);
            col.push_back(row.from - (nl == std::string_view::npos ? 0 : nl + 1));
            least = std::min(least, col.back());
        }
        bool fits = true;
        for (size_t k = 0; k < m.rows.size(); ++k) fits = fits && col[k] - least <= m.rows[k].from && spaces(m.rows[k].from - (col[k] - least), m.rows[k].from);
        if (fits)
            for (size_t k = 0; k < m.rows.size(); ++k) m.rows[k].from = m.rows[k].fields[0].from = m.rows[k].from - (col[k] - least);
    }
    out.lead.assign(columns, kNone);
    out.trail.assign(columns, kNone);
    for (const MatrixRow& row : m.rows)
        for (size_t c = 0; c < columns; ++c) {
            const Field& f = row.fields[c];
            out.plain = out.plain && spaces(f.from, f.a) && spaces(f.b, f.to);
            out.lead[c] = std::min(out.lead[c], f.a - f.from);
            out.trail[c] = std::min(out.trail[c], f.to - f.b);
        }
    for (const MatrixRow& row : m.rows) {
        out.extra.emplace_back();
        out.extra_after.emplace_back();
        for (size_t c = 0; c < columns; ++c) {
            out.extra.back().push_back(row.fields[c].a - row.fields[c].from - out.lead[c]);
            out.extra_after.back().push_back(row.fields[c].to - row.fields[c].b - out.trail[c]);
        }
    }
    return out;
}

// The sizes a declaration gives in front of a list, outermost first.
std::vector<std::pair<size_t, size_t>> declared_sizes(const Reader& r, size_t open) {
    std::vector<std::pair<size_t, size_t>> out;
    const std::string_view mask = r.mask;
    const size_t stop = open ? mask.find_last_of(";{}", open - 1) : std::string_view::npos;
    const size_t from = stop == std::string_view::npos ? 0 : stop + 1;
    const std::string_view decl = mask.substr(from, open - from);
    auto trimmed = [&](size_t a, size_t b) {
        while (a < b && space(mask[a])) ++a;
        while (b > a && space(mask[b - 1])) --b;
        return std::pair(a, b);
    };
    if (r.syn.sizes == MatrixSyntax::kInType) {  // [[i32; 3]; 2]: (the ; are inside it)
        const size_t line = open ? mask.rfind('\n', open - 1) : std::string_view::npos;
        size_t to = open;
        const size_t start = line == std::string_view::npos ? 0 : line + 1;
        while (to > start) {
            const size_t close = mask.rfind(']', to - 1);
            if (close == std::string_view::npos || close < start) break;
            const size_t semi = mask.rfind(';', close);
            if (semi == std::string_view::npos || semi < start || mask.substr(semi, close - semi).contains(']')) break;
            out.push_back(trimmed(semi + 1, close));
            to = semi;
            if (r.before_space(start, to) == start || mask[r.before_space(start, to) - 1] != ']') break;
        }
        return out;
    }
    if (r.syn.sizes != MatrixSyntax::kAfterName) return out;
    // The last run of [..][..].
    size_t end = r.before_space(from, open);
    if (end > from && mask[end - 1] == '=') end = r.before_space(from, end - 1);
    size_t e = end;
    while (e > from && mask[e - 1] == ']') {
        const size_t o = mask.rfind('[', e - 1);
        if (o == std::string_view::npos || o < from) break;
        out.insert(out.begin(), trimmed(o + 1, e - 1));
        e = r.before_space(from, o);
    }
    if (!out.empty()) return out;
    // array<array<int, 3>, 2>, Matrix<double, 2, 3>: the arguments of each.
    struct Open {
        std::string name;
        std::vector<size_t> args;
    };
    std::vector<Open> stack;
    for (size_t i = 0; i < decl.size(); ++i) {
        if (decl[i] == '<') {
            size_t b = i, a = b;
            while (a > 0 && in_word(decl[a - 1])) --a;
            stack.push_back({std::string(decl.substr(a, b - a)), {from + i + 1}});
        } else if (decl[i] == ',' && !stack.empty()) {
            stack.back().args.push_back(from + i + 1);
        } else if (decl[i] == '>' && !stack.empty()) {
            const Open o = std::move(stack.back());
            stack.pop_back();
            auto arg = [&](size_t k) { return trimmed(o.args[k], k + 1 < o.args.size() ? o.args[k + 1] - 1 : from + i); };
            if (o.name == "array" && o.args.size() == 2) out.insert(out.begin(), arg(1));
            if ((o.name == "Matrix" || o.name == "Array") && o.args.size() >= 3) out = {arg(1), arg(2)};
        }
    }
    return out;
}

struct Work {
    const Reader& r;
    Matrix m;
    const TableEdit& e;
    TableResult& out;
    size_t row = 0, col = 0;
    std::map<std::pair<size_t, size_t>, std::string> changes{};  // in the order of the text

    std::string raw(size_t a, size_t b) const { return std::string(r.raw.substr(a, b - a)); }
    void change(size_t a, size_t b, const std::string& with) {
        if (raw(a, b) != with) changes[{a, b}] += with;
    }

    // Two texts trade places.
    void trade(size_t a0, size_t a1, size_t b0, size_t b1) {
        const std::string a = raw(a0, a1), b = raw(b0, b1);
        change(a0, a1, b);
        change(b0, b1, a);
    }

    void columns(size_t n) {
        const Layout l = layout_of(r, m, n);
        std::vector<int> order;  // the cells of a row, by the old column (-1: the new one)
        for (size_t c = 0; c < n; ++c) order.push_back(static_cast<int>(c));
        const size_t at = col + (e.op == TableOp::kInsert && e.after ? 1 : 0);
        const auto it = order.begin() + static_cast<std::ptrdiff_t>(at);
        if (e.op == TableOp::kMove) std::iter_swap(it, e.after ? it + 1 : it - 1);
        else if (e.op == TableOp::kInsert) order.insert(it, -1);
        else order.erase(it);
        std::string fresh;
        if (e.op == TableOp::kInsert) {
            std::vector<std::string_view> beside;
            for (const MatrixRow& w : m.rows) beside.push_back(r.raw.substr(w.fields[col].a, w.fields[col].b - w.fields[col].a));
            fresh = fresh_cell(beside, r.syn);
        }
        for (size_t k = 0; k < m.rows.size(); ++k) {
            const std::vector<Field>& f = m.rows[k].fields;
            // The places' own blanks, and what is between them.
            std::vector<std::string> lead, trail, seps;
            for (size_t c = 0; c < n; ++c) {
                lead.push_back(l.plain ? std::string(l.lead[c], ' ') : raw(f[c].from, f[c].a));
                trail.push_back(l.plain ? std::string(l.trail[c], ' ') : raw(f[c].b, f[c].to));
                if (c) seps.push_back(raw(f[c - 1].to, f[c].from));
            }
            const auto i = static_cast<std::ptrdiff_t>(at);
            if (e.op == TableOp::kInsert) {
                const std::string sep = seps.empty() ? "," : seps[std::min(col, seps.size() - 1)];
                std::string gap = n > 1 ? lead[1] : " ";
                if (gap.find_first_not_of(' ') != std::string::npos) gap = sep == "," ? " " : "";
                lead.insert(at == 0 ? lead.begin() + 1 : lead.begin() + i, gap);
                trail.insert(at == n ? trail.end() - 1 : trail.begin() + i, n > 1 && l.plain ? trail[0] : "");
                seps.insert(seps.begin() + static_cast<std::ptrdiff_t>(std::min(at, seps.size())), sep);
            } else if (e.op == TableOp::kDelete) {
                lead.erase(at == 0 ? lead.begin() + 1 : lead.begin() + i);
                trail.erase(at + 1 == n ? trail.end() - 2 : trail.begin() + i);
                seps.erase(seps.begin() + static_cast<std::ptrdiff_t>(std::min(at, seps.size() - 1)));
            }
            std::string text;
            for (size_t p = 0; p < order.size(); ++p) {
                if (p) text += seps[p - 1];
                text += lead[p];
                if (order[p] < 0) {
                    text += fresh;
                } else {
                    const auto c = static_cast<size_t>(order[p]);
                    if (l.plain) text += std::string(l.extra[k][c], ' ');
                    text += raw(f[c].a, f[c].b);
                    if (l.plain) text += std::string(l.extra_after[k][c], ' ');
                }
                text += trail[p];
            }
            change(f.front().from, f.back().to, text);
        }
        if (e.op == TableOp::kMove) col += e.after ? 1 : size_t(-1);
        if (e.op == TableOp::kInsert) col = at;
        if (e.op == TableOp::kDelete) col = std::min(col, n - 2);
    }

    // What is between two rows, comments left out: from the last line's end
    // there, or the blanks.
    std::string gap() const {
        size_t a = 0, b = 0;
        if (m.rows.size() > 1) {
            const size_t k = row + 1 < m.rows.size() ? row : row - 1;
            a = m.rows[k].after(), b = m.rows[k + 1].from;
        } else if (const size_t open = r.all[m.in].open + 1; line_of(r.raw, open, m.rows[0].from)) {
            a = open, b = m.rows[0].from;
        } else {
            return " ";
        }
        const size_t nl = r.raw.substr(0, b).rfind('\n');
        if (nl == std::string_view::npos || nl < a) return m.rows.size() > 1 && b > a && r.raw.substr(a, b - a).find_first_not_of(' ') == std::string_view::npos ? raw(a, b) : b > a ? " " : "";
        const bool cr = nl > a && r.raw[nl - 1] == '\r';
        const size_t end = nl - (cr ? 1 : 0);
        const bool on = end > a && r.raw[end - 1] == '\\' && r.mask[end - 1] == ' ';  // (a macro's line that goes on)
        return std::string(on ? " \\" : "") + (cr ? "\r\n" : "\n") + raw(nl + 1, b);
    }

    void insert_row() {
        size_t columns = m.rows[row].fields.size();
        const bool even = std::ranges::all_of(m.rows, [&](const MatrixRow& w) { return w.fields.size() == columns; });
        // Lined up: each column's fields as wide in every row.
        bool aligned = even && m.own_lines;
        if (even) {
            Layout l = layout_of(r, m, columns);
            aligned = aligned && l.plain;
        }
        const MatrixRow& like = m.rows[row];
        for (const MatrixRow& w : m.rows)
            for (size_t c = 0; aligned && c < columns; ++c) aligned = w.fields[c].to - w.fields[c].from == like.fields[c].to - like.fields[c].from;
        const bool flat = !raw(like.from, like.to).contains('\n');
        std::string text;
        for (size_t i = like.from; i < like.fields.front().from; ++i)
            if (!space(r.mask[i]) || (flat && r.raw[i] == ' ')) text += r.mask[i];
        for (size_t c = 0; c < columns; ++c) {
            const Field& f = like.fields[c];
            std::vector<std::string_view> above;
            for (const MatrixRow& w : m.rows)
                if (c < w.fields.size()) above.push_back(r.raw.substr(w.fields[c].a, w.fields[c].b - w.fields[c].a));
            const std::string cell = fresh_cell(above, r.syn);
            if (c) text += raw(like.fields[c - 1].to, f.from) == "," ? "," : " ";
            size_t lead = c ? (flat ? f.a - f.from : raw(like.fields[c - 1].to, f.from) == "," ? 1 : 0) : (flat ? f.a - f.from : 0);
            if (flat && !aligned) {  // (as little as any row has)
                for (const MatrixRow& w : m.rows)
                    if (c < w.fields.size()) lead = std::min(lead, w.fields[c].a - w.fields[c].from);
            }
            const size_t trail = flat && aligned ? f.to - f.b : 0;
            if (aligned && flat && f.b - f.a > cell.size()) lead += f.b - f.a - cell.size();
            text += std::string(lead, ' ') + cell + std::string(trail, ' ');
        }
        for (size_t i = like.fields.back().to; i < like.to; ++i)
            if ((!space(r.mask[i]) && r.mask[i] != ',') || (flat && r.raw[i] == ' ')) text += r.mask[i];
        // The separator the rows have ("" where a line's end is all).
        std::string sep = r.syn.blanks_separate ? ";" : ",";
        if (m.own_lines && m.rows[0].sep == kNone) sep = "";
        std::string between = gap();
        if (!e.after && row == 0) {
            change(like.from, like.from, text + sep + between);
            return;
        }
        const size_t k = e.after ? row : row - 1;
        const MatrixRow& prev = m.rows[k];
        row = k + 1;
        if (prev.note_end > prev.after() && !between.contains('\n')) {  // (never on the line of a comment)
            const size_t line = r.raw.substr(0, prev.from).rfind('\n') + 1;
            between = "\n" + raw(line, std::min(r.raw.find_first_not_of(" \t", line), prev.from));
        }
        if (prev.sep != kNone || (k + 1 < m.rows.size() && sep.empty())) {
            change(prev.note_end, prev.note_end, between + text + (prev.sep != kNone ? raw(prev.sep, prev.sep + 1) : ""));
        } else {
            change(prev.to, prev.to, sep);
            change(prev.note_end, prev.note_end, between + text);
        }
    }

    void move_row() {
        const size_t other = e.after ? row + 1 : row - 1;
        const std::vector<size_t> counts = {m.rows[0].fields.size()};
        if (std::ranges::all_of(m.rows, [&](const MatrixRow& w) { return w.fields.size() == counts[0]; })) layout_of(r, m, counts[0]);
        const MatrixRow &a = m.rows[std::min(row, other)], &b = m.rows[std::max(row, other)];
        trade(a.from, a.to, b.from, b.to);
        // (A comment after each goes with it.)
        const bool note = a.note_end > a.after() || b.note_end > b.after();
        if (note && m.own_lines) trade(a.after(), a.note_end, b.after(), b.note_end);
        row = other;
    }

    void delete_row() {
        const MatrixRow& w = m.rows[row];
        if (row + 1 < m.rows.size()) {
            size_t to = w.note_end;
            while (to < m.rows[row + 1].from && (space(r.raw[to]) || (r.raw[to] == '\\' && r.mask[to] == ' '))) ++to;
            change(w.from, to, "");
            return;
        }
        const MatrixRow& prev = m.rows[row - 1];
        size_t from = w.from;
        while (from > prev.note_end && (space(r.raw[from - 1]) || (r.raw[from - 1] == '\\' && r.mask[from - 1] == ' '))) --from;
        // (A comment that ends with its line must still have the line's end after it.)
        std::string keep;
        const size_t line = r.raw.substr(0, from).rfind('\n') + 1;
        const size_t next = r.raw.find_first_not_of(" \t\r", w.note_end);
        if (from > prev.after() && !r.syn.line_comment.empty() && next != std::string_view::npos && r.raw[next] != '\n') {
            const size_t c = r.raw.find(r.syn.line_comment, std::max(line, prev.after()));
            if (c != std::string_view::npos && c < from) keep = gap();
        }
        if (w.sep == kNone && prev.sep != kNone) {
            if (prev.sep + 1 == from) return change(prev.sep, w.note_end, keep), void(--row);
            change(prev.sep, prev.sep + 1, "");
        }
        change(from, w.note_end, keep);
        --row;
    }

    // The sizes the declaration gives, after rows or columns were put in or taken out.
    void sizes(size_t rows, size_t cols, size_t new_rows, size_t new_cols) {
        size_t root = m.in;
        while (r.all[root].parent != kNone && r.all[r.all[root].parent].lists && !r.lists_in(r.all[root].parent).empty()) root = r.all[root].parent;
        if (r.all[root].parent != kNone && r.all[r.all[root].parent].lists && !r.all[r.all[root].parent].statements) return;  // (inside something else's list)
        const std::vector<std::pair<size_t, size_t>> sizes = declared_sizes(r, r.all[root].open);
        auto fix = [&](size_t from_end, size_t old, size_t now, const char* what) {
            if (old == now || sizes.size() <= from_end) return;
            const auto [a, b] = sizes[sizes.size() - 1 - from_end];
            if (a == b) return;
            const std::string text = raw(a, b);
            if (std::ranges::all_of(text, digit) && text.size() < 10) {
                const size_t n = static_cast<size_t>(std::stoul(text));
                if (now > n || (n == old && sizes.size() <= 2)) change(a, b, std::to_string(now));
            } else if (now > old) {
                out.note = "The number of " + std::string(what) + " is declared as " + text + ": change it there too";
            }
        };
        fix(0, cols, new_cols, "columns");
        fix(1, rows, new_rows, "rows");
    }
};

}  // namespace

const MatrixSyntax* matrix_syntax(std::string_view language) {
    static const MatrixSyntax kMatlab{.open = "[{", .line_comment = "%", .blanks_separate = true};
    static const MatrixSyntax kPython{.open = "[", .line_comment = "#", .triple_quotes = true, .even_planes = true};
    static const MatrixSyntax kC{.open = "{", .line_comment = "//", .c_comments = true, .raw_strings = true, .double_brackets = true, .sizes = MatrixSyntax::kAfterName};
    static const MatrixSyntax kRust{.open = "[", .line_comment = "//", .c_comments = true, .even_planes = true, .sizes = MatrixSyntax::kInType};
    static const MatrixSyntax kScript{.open = "[", .line_comment = "//", .c_comments = true};
    static const MatrixSyntax kLua{.open = "{", .line_comment = "--"};
    struct Named {
        std::string_view name;
        const MatrixSyntax* syntax;
    };
    static const Named kAll[] = {
        {"matlab", &kMatlab}, {"python", &kPython}, {"c", &kC}, {"cpp", &kC}, {"cuda", &kC}, {"hip", &kC}, {"objc", &kC}, {"opencl", &kC},
        {"glsl", &kC}, {"hlsl", &kC}, {"metal", &kC}, {"java", &kC}, {"rust", &kRust}, {"javascript", &kScript}, {"typescript", &kScript},
        {"tsx", &kScript}, {"json", &kScript}, {"lua", &kLua},
    };
    for (const Named& n : kAll)
        if (n.name == language) return n.syntax;
    return nullptr;
}

TableResult matrix_edit(std::string_view text, u64 cursor, const MatrixSyntax& syntax, const TableEdit& e) {
    TableResult out;
    if (text.size() > kMost) return out;
    const Reader r(text, syntax);
    Matrix m;
    if (!find(r, static_cast<size_t>(cursor), &m)) return out;
    out.found = true;
    Work w{r, std::move(m), e, out};
    size_t in = 0;
    place(w.m, static_cast<size_t>(cursor), &w.row, &w.col, &in);
    const size_t rows = w.m.rows.size(), cols = w.m.rows[w.row].fields.size();
    size_t new_rows = rows, new_cols = cols;
    auto refuse = [&](std::string why) { return out.why = std::move(why), out; };
    if (const size_t p = r.all[w.m.in].parent; syntax.even_planes && e.op != TableOp::kMove && !w.m.one_row && p != kNone && r.all[p].lists && r.lists_in(p).size() > 1)
        return refuse("This is one plane of a larger array: the others would no longer be its size");
    if (e.column) {
        for (const MatrixRow& row : w.m.rows)
            if (row.fields.size() != cols) return refuse("Its rows are not all as long: " + std::to_string(cols) + " and " + std::to_string(row.fields.size()) + " cells");
        if (e.op == TableOp::kMove && (e.after ? w.col + 1 >= cols : w.col == 0)) return refuse(e.after ? "It is the last column" : "It is the first column");
        if (e.op == TableOp::kDelete && cols == 1) return refuse("It is the matrix's only column");
        w.columns(cols);
        new_cols = cols + (e.op == TableOp::kInsert ? 1 : 0) - (e.op == TableOp::kDelete ? 1 : 0);
    } else {
        if (w.m.one_row) return refuse("A plain list has no rows to edit");
        if (e.op == TableOp::kMove && (e.after ? w.row + 1 >= rows : w.row == 0)) return refuse(e.after ? "It is the last row" : "It is the first row");
        if (e.op == TableOp::kDelete && rows == 1) return refuse("It is the matrix's only row");
        if (e.op == TableOp::kMove) w.move_row();
        else if (e.op == TableOp::kInsert) w.insert_row();
        else w.delete_row();
        new_rows = rows + (e.op == TableOp::kInsert ? 1 : 0) - (e.op == TableOp::kDelete ? 1 : 0);
    }
    if (e.op != TableOp::kMove) in = 0;
    w.sizes(rows, cols, new_rows, new_cols);
    size_t open = r.all[w.m.in].open;
    i64 shift = 0;
    for (auto& [range, with] : w.changes) {
        if (range.second <= open) shift += static_cast<i64>(with.size()) - static_cast<i64>(range.second - range.first);
        out.changes.push_back({range.first, range.second, std::move(with)});
    }
    // Read again: it must be the matrix meant.
    const std::string now = apply_changes(text, out.changes);
    const Reader again(now, syntax);
    Matrix made;
    open = static_cast<size_t>(static_cast<i64>(open) + shift);
    if (!find(again, open + 1, &made) || again.all[made.in].open != open || made.rows.size() != new_rows || made.rows[w.row].fields.size() != new_cols) {
        out.changes.clear();
        out.note.clear();
        return refuse("The way this matrix is written is not one blit can edit");
    }
    const Field& f = made.rows[w.row].fields[w.col];
    out.cursor = f.a + std::min(in, f.b - f.a);
    return out;
}

std::vector<std::pair<u64, u64>> matrix_column(std::string_view text, u64 cursor, const MatrixSyntax& syntax) {
    std::vector<std::pair<u64, u64>> out;
    if (text.size() > kMost) return out;
    const Reader r(text, syntax);
    Matrix m;
    if (!find(r, static_cast<size_t>(cursor), &m)) return out;
    size_t row = 0, col = 0, in = 0;
    place(m, static_cast<size_t>(cursor), &row, &col, &in);
    for (const MatrixRow& w : m.rows)
        if (col < w.fields.size()) out.emplace_back(w.fields[col].a, w.fields[col].b);
    return out;
}

}  // namespace blit
