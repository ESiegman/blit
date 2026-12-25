// The notes' table painted (appnotetable.hpp), under its lines of text: a
// header, the first column kept in place as the others go by, a heading over
// each group, the cell chosen framed and the one typed in a field; and the
// mouse on it.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "appnotes.hpp"
#include "appnotetable.hpp"
#include "doc.hpp"
#include "font.hpp"
#include "frame.hpp"
#include "grid.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"

namespace blit {

namespace {
constexpr u32 kPainted = 6;         // the line of text it starts at
constexpr size_t kMeasured = 3000;  // rows looked at for how wide a column is
constexpr size_t kLongest = 8;      // of their cells, measured
using Row = NoteQueryAnswer::Row;
using Type = NotePropType;

int digits_of(size_t n) { return static_cast<int>(std::to_string(n).size()); }
}  // namespace

// How wide each column is: what is in it, no less than its name, no more
// than leaves room for the others.
void NoteTableFeature::widths(Table& t, UiPaint& ui, float pt, int px, int row) {
    if (t.laid == t.gen && t.laid_pt == pt && t.width.size() == columns(t)) return;
    t.laid = t.gen, t.laid_pt = pt;
    t.width.assign(columns(t), 0);
    const int pad = 8 * px;
    const bool levels = t.answer.outline && t.sort.empty() && t.group.empty();
    for (size_t c = 0; c < columns(t); ++c) {
        std::vector<std::pair<size_t, std::string>> longest;
        for (size_t k = 0; k < t.answer.rows.size() && k < kMeasured; ++k) {
            std::string s = cell_text(t, t.answer.rows[k], c, today_);
            if (longest.size() == kLongest && s.size() <= longest.back().first) continue;
            if (std::ranges::any_of(longest, [&](const auto& l) { return l.second == s; })) continue;
            if (longest.size() == kLongest) longest.pop_back();
            const size_t n = s.size();
            longest.insert(std::ranges::find_if(longest, [&](const auto& l) { return l.first < n; }), {n, std::move(s)});
        }
        int w = ui.text_w(head_of(t, c), pt * 0.92f, true) + row;  // (and the arrow beside it)
        for (const auto& [n, s] : longest) w = std::max(w, ui.text_w(s, pt, !c && !t.answer.tasks) + (c ? 6 * px : t.answer.tasks ? row : levels ? 3 * row : 0));
        t.width[c] = std::clamp(w + 2 * pad, 4 * row, (c ? 14 : 18) * row);
    }
}

void NoteTableFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme&, const Font& font, float scale) {
    for (const auto& one : tables_) {
        Table& t = *one;
        t.painted = false;
        for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
            const TextView& v = fd.views[vi];
            if (v.grid.doc != t.doc || !t.once || !t.answer.wrong.said.empty()) continue;
            const Font& f = v.font ? *v.font : font;
            const UiChrome c = frame_.chrome();
            const int cw = f.cell_w(), ch = f.cell_h(), px = std::max(1, static_cast<int>(std::lround(scale)));
            const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.9f, 9.0f, 18.0f);
            const int row = static_cast<int>(std::lround(pt * scale * 1.75f)), pad = 8 * px;
            const i64 first = v.grid.row_of(kPainted);
            const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw, x1 = v.x + v.w - cw;
            const int y0 = first >= 0 ? v.y - static_cast<int>(v.origin[1]) + static_cast<int>(first) * ch : v.y, y1 = v.y + v.h - 2 * px;
            if (x1 - x0 < 6 * row || y1 - y0 < 3 * row) continue;
            widths(t, ui, pt, px, row);
            t.x = x0, t.head_y = y0, t.y = y0 + row + px, t.row = row, t.end = y1;
            const size_t fit = static_cast<size_t>(std::max((y1 - t.y) / row, 1));

            // What is in view: the lines, then the columns beside the first.
            if (t.follow) t.top = std::clamp(t.top, t.line + 1 > fit ? t.line + 1 - fit : 0, t.line);
            t.top = std::min(t.top, t.lines.size() > fit ? t.lines.size() - fit : 0);
            const size_t n = columns(t);
            const int frozen = std::min(t.width[0], (x1 - x0) / 2);
            t.left = std::clamp<size_t>(t.left, 1, std::max<size_t>(n - 1, 1));
            if (t.follow && t.col) {
                t.left = std::min(t.left, t.col);
                int used = 0;
                for (size_t k = t.left; k <= t.col; ++k) used += t.width[k];
                while (t.left < t.col && used > x1 - x0 - frozen) used -= t.width[t.left++];
            }
            t.follow = false;
            t.shown.assign(1, {0, x0, frozen});
            int x = x0 + frozen;
            for (size_t k = t.left; k < n && x < x1; x += t.width[k++]) t.shown.push_back({k, x, std::min(t.width[k], x1 - x)});
            t.w = std::min(x, x1) - x0;
            t.painted = true;
            const bool lit = panels_.tab_in_front(t.doc) && !panels_.panel_has_keyboard();
            const bool levels = t.answer.outline && t.sort.empty() && t.group.empty();
            u32 least = 6;
            for (const Row& r : t.answer.rows) least = std::min(least, std::max(r.level, 1u));

            ui.after(fd.popup_count);
            ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
            const auto edges = [&](int y, int h) {  // (columns gone by under the first: its edge is plain)
                for (const Table::Column& col : t.shown)
                    if (col.col) ui.rect(col.x, y, px, h, c.line, 0, col.col == t.left && t.left > 1 ? 1.0f : 0.5f);
            };
            // The header: each column's name, and how the rows are sorted by it.
            ui.rect(x0, y0, t.w, row, c.chrome, static_cast<float>(3 * px));
            edges(y0 + row / 4, row / 2);
            for (const Table::Column& col : t.shown) {
                const Name name = name_of(t, col.col);
                const auto by = std::ranges::find_if(t.sort, [&](const NoteQuery::Sort& s) { return note_view_same(s.name, name); });
                const bool sorted = by != t.sort.end();
                const int most = col.w - 2 * pad - (sorted ? row * 2 / 3 : 0);
                if (most <= 0) continue;
                const int w = ui.text(col.x + pad, y0, row, head_of(t, col.col), pt * 0.92f, col.col == t.col && lit ? c.accent : c.muted, true, most);
                if (!sorted) continue;
                const int size = row / 2, ax = col.x + pad + w + 3 * px;
                ui.icon(by->down ? UiIcon::kChevronDown : UiIcon::kChevronUp, ax, y0 + (row - size) / 2, size, c.accent);
                if (t.sort.size() > 1 && ax + size + digits_of(t.sort.size()) * 6 * px < col.x + col.w) ui.text(ax + size, y0, row, std::to_string(by - t.sort.begin() + 1), pt * 0.75f, c.accent);
            }
            for (size_t k = 0; k < fit && t.top + k < t.lines.size(); ++k) {
                const size_t at = t.top + k;
                const NoteTableLine& l = t.lines[at];
                const int y = t.y + static_cast<int>(k) * row;
                const bool here = at == t.line;
                if (l.heading()) {
                    const NoteQueryAnswer::Group& g = t.answer.groups[l.group];
                    ui.rect(x0, y, t.w, row - px, here && lit ? c.sel : c.hover, static_cast<float>(3 * px));
                    const int size = row / 2;
                    ui.icon(l.folded ? UiIcon::kChevronRight : UiIcon::kChevronDown, x0 + pad / 2, y + (row - size) / 2, size, c.muted);
                    std::string said = g.said;
                    if (said.empty()) said = "No " + t.answer.grouped;
                    const int w = ui.text(x0 + pad + size, y, row, said, pt, g.said.empty() ? c.muted : c.text, true, std::max(t.w - 6 * row, row));
                    ui.text(x0 + 2 * pad + size + w, y, row, std::to_string(g.rows.size()), pt, c.muted);
                    continue;
                }
                const Row& r = t.answer.rows[l.row];
                if (here) ui.rect(x0, y, t.w, row - px, c.hover, 0, 0.7f);
                ui.rect(x0, y + row - px, t.w, px, c.line, 0, 0.6f);
                edges(y, row);
                for (const Table::Column& col : t.shown) {
                    const bool chosen = here && col.col == t.col;
                    if (chosen) ui.frame(col.x + px, y, col.w - 2 * px, row - px, lit ? c.accent : c.muted, c.bg, static_cast<float>(3 * px), lit ? 2 * px : px);
                    int tx = col.x + pad;
                    if (!col.col) {
                        if (t.answer.tasks) {  // (its circle, to tick it by)
                            const int dot = row / 2;
                            if (r.done) ui.icon(UiIcon::kCheck, tx, y + (row - dot) / 2, dot, c.green);
                            else ui.frame(tx, y + (row - dot) / 2, dot, dot, c.muted, c.bg, static_cast<float>(dot) / 2, px);
                            tx += dot + pad / 2;
                        } else if (levels) {
                            tx += static_cast<int>(std::max(r.level, 1u) - least) * row * 2 / 3;
                        }
                    }
                    const int most = col.x + col.w - pad - tx;
                    const std::string s = cell_text(t, r, col.col, today_);
                    if (s.empty() || most <= 0) continue;
                    if (!col.col) {
                        ui.text(tx, y, row, s, pt, r.done ? c.muted : c.text, !t.answer.tasks && (!levels || r.level == least), most);
                        continue;
                    }
                    const std::vector<NoteValue>& values = r.cells[col.col - 1];
                    const NoteQuery::Field field = t.answer.columns[col.col - 1].field;
                    const bool wrong = !wrong_of(t, r, col.col).empty(), late = field == NoteQuery::kDue && r.late;
                    const float* const ink = wrong ? c.amber : late ? c.red : r.done ? c.muted : values[0].kind == Type::kLink || field == NoteQuery::kTags ? c.accent : c.text;
                    if (values.size() == 1 && values[0].kind == Type::kYesNo && !wrong) {
                        const int box = row / 2;
                        if (values[0].num != 0) ui.icon(UiIcon::kCheck, tx, y + (row - box) / 2, box, c.green);
                        else ui.text(tx, y, row, s, pt, c.muted, false, most);
                    } else if (values.size() == 1 && values[0].kind == Type::kNumber && !wrong) {
                        const int w = ui.text_w(s, pt);
                        ui.text(std::max(col.x + col.w - pad - w, tx), y, row, s, pt, ink, false, most);  // (to the right: read down the column)
                    } else {
                        const int w = ui.text(tx, y, row, s, pt, ink, false, most);
                        if (wrong) ui.rect(tx, y + row - 5 * px, w, px, c.amber);
                    }
                }
            }

            // The cell typed in: a field over it, as wide as what is typed needs.
            if (t.typing) {
                Typing& w = *t.typing;
                const auto line = std::ranges::find_if(t.lines, [&](const NoteTableLine& l) { return !l.heading() && t.answer.rows[l.row].place == w.row.place && t.answer.rows[l.row].line == w.row.line && t.answer.rows[l.row].said == w.row.said; });
                const auto col = std::ranges::find(t.shown, w.col, &Table::Column::col);
                const size_t at = line == t.lines.end() ? t.line : static_cast<size_t>(line - t.lines.begin());
                if (col != t.shown.end() && at >= t.top && at < t.top + fit) {
                    const int y = t.y + static_cast<int>(at - t.top) * row, whole = ui.text_w(w.text, pt);
                    const int wide = std::clamp(whole + 2 * pad + row, std::max(col->w, 8 * row), std::max(x1 - x0, 8 * row));
                    const int fx = std::max(std::min(col->x, x1 - wide), x0), inner = wide - 2 * pad;
                    const int caret = ui.text_w(std::string_view(w.text).substr(0, w.caret), pt);
                    w.left = std::clamp(w.left, std::max(caret - inner + px, 0), std::max(caret, 0));
                    w.x = fx + pad - w.left, w.y = y, w.from = fx, w.to = fx + wide;
                    ui.rect(fx - px, y - px, wide + 4 * px, row + 4 * px, c.shadow, static_cast<float>(4 * px));
                    ui.frame(fx, y - px, wide, row + px, c.accent, c.field, static_cast<float>(3 * px), 2 * px);
                    ui.clip(fx + pad / 2, y, fx + wide - pad / 2, y + row);
                    ui.text(w.x, y, row, w.text, pt, c.text);
                    ui.rect(w.x + caret, y + row / 5, std::max(2 * px, 2), row * 3 / 5, c.accent);
                    w.pt = pt;
                }
            }
            ui.unclip();
        }
    }
}

// ---------------------------------------------------------------- the mouse

bool NoteTableFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT) return false;
    const int x = static_cast<int>(b.x * frame_.density()), y = static_cast<int>(b.y * frame_.density());
    for (const auto& one : tables_) {
        Table& t = *one;
        if (!t.painted || !panels_.on_show(t.doc) || x < t.x || x >= t.x + t.w || y < t.head_y || y >= t.end) continue;
        docs_.show_doc(t.doc);
        if (t.typing && t.typing->to > t.typing->from && x >= t.typing->from && x < t.typing->to && y >= t.typing->y && y < t.typing->y + t.row) {  // (the caret put there)
            Typing& w = *t.typing;
            UiPaint* const ui = frame_.painter();
            if (!ui) return true;
            size_t at = 0;
            int was = 0;
            for (size_t k = 0; k <= w.text.size(); ++k) {
                if (k < w.text.size() && is_cont(static_cast<u8>(w.text[k]))) continue;
                const int to = ui->text_w(std::string_view(w.text).substr(0, k), w.pt);
                if (w.x + (was + to) / 2 <= x) at = k;
                was = to;
            }
            w.caret = at;
            status_.redraw();
            return true;
        }
        const auto col = std::ranges::find_if(t.shown, [&](const Table::Column& s) { return x >= s.x && x < s.x + s.w; });
        if (col == t.shown.end() || !commit(t)) return true;
        const size_t c = col->col;
        const bool shift = SDL_GetModState() & SDL_KMOD_SHIFT;
        if (y < t.y) {
            t.col = c;
            sort(t, c, shift);
            return true;
        }
        const size_t line = t.top + static_cast<size_t>((y - t.y) / std::max(t.row, 1));
        if (line >= t.lines.size()) return true;
        const bool circle = t.answer.tasks && !c && x < t.x + t.row;
        go(t, static_cast<i64>(line), static_cast<i64>(c));
        if (t.lines[line].heading()) fold(t);
        else if (circle && b.clicks < 2) turn(t);
        else if (b.clicks == 2) edit(t, true, false);
        return true;
    }
    return false;
}

bool NoteTableFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    for (const auto& one : tables_) {
        Table& t = *one;
        if (!t.painted || !panels_.on_show(t.doc) || mx < static_cast<float>(t.x) || mx >= static_cast<float>(t.x + t.w) || my < static_cast<float>(t.head_y) || my >= static_cast<float>(t.end)) continue;
        const bool aside = SDL_GetModState() & SDL_KMOD_SHIFT;
        const float down = aside ? 0 : -w.y, right = aside && w.x == 0 ? -w.y : w.x;
        const auto by = [](float f) { return static_cast<i64>(f > 0 ? std::ceil(f) : std::floor(f)); };
        const size_t fit = static_cast<size_t>(std::max((t.end - t.y) / std::max(t.row, 1), 1));
        t.top = static_cast<size_t>(std::clamp<i64>(static_cast<i64>(t.top) + 3 * by(down), 0, static_cast<i64>(t.lines.size() > fit ? t.lines.size() - fit : 0)));
        t.left = static_cast<size_t>(std::clamp<i64>(static_cast<i64>(t.left) + by(right), 1, std::max<i64>(static_cast<i64>(columns(t)) - 1, 1)));
        status_.redraw();
        return true;
    }
    return false;
}

// (The tests: the table in front as words: "Papers kept 3 | Note, rating ^,
// status | [to read 1] | Raft: 3, to read | >Paxos: <4>, reading", a cell
// being typed in as {4}; "block": its query's lines; "said": its top lines;
// "head:COLUMN", "group:NAME" and "cell:ROW,COLUMN": where that is painted,
// as a click has it.)
std::string NoteTableFeature::dump(const std::string& arg) {
    const Table* const at = front();
    if (!at) return "no table";
    const Table& t = *at;
    const auto lines = [](std::string s) {
        while (s.ends_with('\n')) s.pop_back();
        for (size_t k = 0; (k = s.find('\n', k)) != std::string::npos; k += 3) s.replace(k, 1, " / ");
        return s;
    };
    if (arg == "block") return lines(t.block);
    if (arg == "said") return lines(t.text);
    if (const size_t colon = arg.find(':'); colon != std::string::npos) {
        const std::string what = arg.substr(0, colon), rest = arg.substr(colon + 1);
        const size_t comma = rest.rfind(',');
        const std::string col = what == "head" ? rest : what == "cell" && comma != std::string::npos ? rest.substr(comma + 1) : std::string(), name = rest.substr(0, what == "cell" ? comma : std::string::npos);
        const auto c = std::ranges::find_if(t.shown, [&](const Table::Column& s) { return what == "group" ? !s.col : head_of(t, s.col) == col; });
        if (!t.painted || c == t.shown.end()) return "not on show";
        const auto point = [&](int y) { return std::to_string(static_cast<int>(static_cast<float>(c->x + c->w / 2) / frame_.density())) + "," + std::to_string(static_cast<int>(static_cast<float>(y + t.row / 2) / frame_.density())); };
        if (what == "head") return point(t.head_y);
        for (size_t k = t.top; k < t.lines.size() && t.y + static_cast<int>(k - t.top + 1) * t.row <= t.end; ++k)
            if (const NoteTableLine& l = t.lines[k]; l.heading() ? what == "group" && t.answer.groups[l.group].said == name : what == "cell" && t.answer.rows[l.row].said == name) return point(t.y + static_cast<int>(k - t.top) * t.row);
        return "not on show";
    }
    std::string out = title_of(t) + (t.kept.empty() ? "" : " kept") + " " + std::to_string(t.answer.total) + " | ";
    if (!t.answer.wrong.said.empty()) return out + t.answer.wrong.said;
    for (size_t c = 0; c < columns(t); ++c) {
        out += (c ? ", " : "") + head_of(t, c);
        for (const NoteQuery::Sort& s : t.sort)
            if (note_view_same(s.name, name_of(t, c))) out += s.down ? " v" : " ^";
    }
    for (size_t k = 0; k < t.lines.size() && k < 200; ++k) {
        const NoteTableLine& l = t.lines[k];
        const bool here = k == t.line;
        out += std::string(" | ") + (here ? ">" : "");
        if (l.heading()) {
            const NoteQueryAnswer::Group& g = t.answer.groups[l.group];
            out += "[" + (g.said.empty() ? "none" : g.said) + " " + std::to_string(g.rows.size()) + (l.folded ? " folded]" : "]");
            continue;
        }
        const Row& r = t.answer.rows[l.row];
        for (size_t c = 0; c < columns(t); ++c) {
            const bool on = here && c == t.col;
            const std::string s = on && t.typing ? t.typing->text : cell_text(t, r, c, today_);
            out += (c == 0 ? (r.done ? "[x] " : "") : c == 1 ? std::string(": ") : std::string(", ")) + (on ? t.typing ? "{" : "<" : "") + (wrong_of(t, r, c).empty() ? "" : "!") + s + (on ? t.typing ? "}" : ">" : "");
        }
    }
    return out;
}

}  // namespace blit
