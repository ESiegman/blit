// Sliders in cells (appcellslider.hpp).
#include "appcellslider.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "appnotebook.hpp"
#include "appnoterun.hpp"
#include "cellpins.hpp"
#include "codetext.hpp"
#include "doc.hpp"
#include "font.hpp"
#include "frame.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u32 kGap = 3, kCells = 16, kFewest = 6;  // the columns before it, and its own (fewer where there is no room for them)
constexpr u64 kMostLine = 2000;

// The row (of g's lines) a line ends on, if that is on show; -1: it is not.
i64 last_row(const TextView& v, u64 line) {
    const GridSpec& g = v.grid;
    for (u32 r = g.rows; r-- > v.blank_rows;)
        if (g.line_at(r - v.blank_rows) == line) return g.end_at(r - v.blank_rows) == ~0ull ? static_cast<i64>(r - v.blank_rows) : -1;
    return -1;
}

// The columns there are for text (the scroll bar is over the last).
i64 room_of(const GridSpec& g) {
    const i64 all = i64{g.cols} - g.lead;
    return g.wrap_cols ? std::min<i64>(g.wrap_cols, all) : all - 1;
}

}  // namespace

CellSliderFeature::CellSliderFeature(BufferAccess& docs, FrameAccess& frame, Status& status, NotebookFeature& notebooks, NoteRunFeature& notes)
    : docs_(docs), frame_(frame), status_(status), notebooks_(notebooks), notes_(notes) {}

// The slider on a line, if it is one of a cell's (null: none).
const CellSlider* CellSliderFeature::at_line(Doc& d, u64 line) {
    Seen& seen = seen_[d.id];
    if (seen.revision != d.ed.revision() || seen.lines.size() > 4096) seen = {d.ed.revision(), {}};
    auto it = seen.lines.find(line);
    if (it == seen.lines.end()) {
        const u64 start = d.ed.buf.line_start(line), end = d.ed.line_end(line);
        std::optional<CellSlider> s;
        if (end - start <= kMostLine) s = cell_slider(d.ed.buf.text(start, end - start));
        if (s && !(notes_.runs(d) ? notes_.in_cell(d, line) : notebooks_.has_cells(d))) s.reset();
        it = seen.lines.emplace(line, std::move(s)).first;
    }
    return it->second ? &*it->second : nullptr;
}

// Where on its row a note after a line is, as grid.cpp puts it there.
i64 CellSliderFeature::column(const GridSpec& g, u32 row, const GridNote& n) {
    for (const GridShown& shown : g.shown)
        if (shown.row == row) {
            u32 first = n.col;
            for (const GridNote& o : g.notes)
                if (o.line == n.line && o.row < 0) first = std::min(first, o.col);
            return i64{shown.count} + 2 + (n.col - first);
        }
    i64 col = static_cast<i64>(n.col) - static_cast<i64>(g.col_at(row));
    for (const GridNote& in : g.inserts)
        if (in.line == n.line && in.col >= g.col_at(row)) col += in.count;
    return col;
}

void CellSliderFeature::marks(FrameDesc& fd) {
    std::erase_if(seen_, [&](const auto& s) { return !docs_.find_doc(s.first); });
    // (Blanks, not empty cells: what is put after them must not take them for room.)
    blank_.assign(kCells, frame_.font().glyph(' '));
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        GridSpec& g = fd.views[vi].grid;
        Doc* const d = docs_.find_doc(g.doc);
        if (!d || v.buf != &d->ed.buf || !d->has_own_text() || d->read_only || d->loading) continue;
        std::vector<GridNote>& all = marks_[vi];
        all.assign(g.notes.begin(), g.notes.end());
        const size_t had = all.size();
        u64 last = ~0ull;
        for (u32 r = v.blank_rows; r < g.rows; ++r) {
            const u64 line = g.line_at(r - v.blank_rows);
            if (line >= d->ed.buf.line_count()) break;
            if (line == last || !at_line(*d, last = line)) continue;
            const i64 row = last_row(v, line);
            if (row < 0) continue;
            GridNote n{line, d->ed.col_between(d->ed.buf.line_start(line), d->ed.line_end(line)) + kGap, blank_.data(), kCells};
            for (const GridNote& o : g.notes)
                if (o.line == line && o.row < 0) n.col = std::max(n.col, o.col + o.count + 2);
            const i64 room = room_of(g) - column(g, static_cast<u32>(row), n);
            if (room < kFewest) continue;  // (paint() draws it under its comment)
            n.count = static_cast<u32>(std::min<i64>(kCells, room));
            all.push_back(n);
        }
        if (all.size() != had) g.notes = all;
    }
}

void CellSliderFeature::paint(FrameDesc& fd) {
    hits_.clear();
    UiPaint* const ui = frame_.painter();
    if (!ui || !ui->ok()) return;
    const UiChrome chrome = frame_.chrome();
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        const GridSpec& g = v.grid;
        Doc* const d = docs_.find_doc(g.doc);
        if (!d || v.buf != &d->ed.buf || !d->has_own_text() || d->read_only || d->loading) continue;
        const Font& font = v.font ? *v.font : frame_.font();
        const int cw = font.cell_w(), ch = font.cell_h();
        bool any = false;
        u64 last = ~0ull;
        for (u32 r = v.blank_rows; r < g.rows; ++r) {
            const u64 line = g.line_at(r - v.blank_rows);
            if (line >= d->ed.buf.line_count()) break;
            if (line == last) continue;
            const CellSlider* const s = at_line(*d, last = line);
            const i64 row = s ? last_row(v, line) : -1;
            if (row < 0) continue;
            const u32 of = static_cast<u32>(row);
            const auto note = std::ranges::find_if(g.notes, [&](const GridNote& n) { return n.line == line && n.row < 0 && n.cells == blank_.data(); });
            i64 col = 0, count = 0;
            const bool after = note != g.notes.end();
            if (after) {
                col = column(g, of, *note), count = std::min<i64>(note->count, room_of(g) - col);
            } else if (std::ranges::none_of(g.shown, [&](const GridShown& x) { return x.row == of; })) {
                // No room after the line: along the foot of its comment, as far as that is on the row.
                const u64 start = d->ed.buf.line_start(line);
                const u32 from = d->ed.col_between(start, start + s->comment), to = d->ed.col_between(start, d->ed.line_end(line));
                GridNote at{line, std::max(from, g.col_at(of)), nullptr, 0};
                col = column(g, of, at), count = std::min<i64>(i64{to} - at.col, room_of(g) - col);
            }
            if (col < 0 || count < kFewest) continue;  // (out of sight: the number is still there to change)
            col += g.lead;
            const int x = v.x + static_cast<int>(std::lround(static_cast<float>(col * cw) - v.origin[0])), w = static_cast<int>(count) * cw;
            const int top = v.y + static_cast<int>(std::lround(static_cast<float>(i64{v.blank_rows} + row) * static_cast<float>(ch) - v.origin[1]));
            if (!any) ui->after(0), ui->clip(v.x, v.y, v.x + v.w, v.y + v.h), any = true;  // (over the text, under every box)
            const bool held = drag_ && drag_->hit.doc == d->id && drag_->at.line == line;
            const int small = std::max(4, ch / 3), knob = !after ? small : held ? ch * 6 / 10 : ch / 2, h = after ? ch : small, y = top + ch - h;
            const int bar = std::max(2, ch / (after ? 8 : 14)), at = static_cast<int>(std::lround(slider_part(*s) * (w - knob)));
            ui->rect(x, y + (h - bar) / 2, w, bar, chrome.muted, static_cast<float>(bar) / 2, 0.45f);
            ui->rect(x, y + (h - bar) / 2, at + knob / 2, bar, chrome.accent, static_cast<float>(bar) / 2);
            ui->rect(x + at, y + (h - knob) / 2, knob, knob, chrome.accent, static_cast<float>(knob) / 2);
            hits_.push_back({d->id, line, *s, x, y, w, h, after ? ch / 2 : small});
        }
        if (any) ui->unclip(), ui->over_popups();
    }
}

// ---------------------------------------------------------------- moving one

// Where a slider is now: on its line, else on the nearest line that gives
// its name (what a note's cells above it gave is put in the text).
bool CellSliderFeature::find(Doc& d, Due* at, CellSlider* out) {
    const u64 lines = d.ed.buf.line_count();
    for (u64 off = 0; off < lines; ++off)
        for (const bool down : {true, false}) {
            if (down ? at->line + off >= lines : off == 0 || off > at->line) continue;
            const u64 line = down ? at->line + off : at->line - off;
            const u64 start = d.ed.buf.line_start(line), end = d.ed.line_end(line);
            if (end - start > kMostLine) continue;
            const std::optional<CellSlider> s = cell_slider(d.ed.buf.text(start, end - start));
            if (!s || s->name != at->name) continue;
            at->line = line, *out = *s;
            return true;
        }
    return false;
}

// Its number written, and its cell to run again. `point`: what was written
// since that save point was the same drag's, and is taken back with it.
bool CellSliderFeature::put(Doc& d, Due* at, double value, u64 point) {
    CellSlider s;
    if (!find(d, at, &s)) return false;
    const std::string text = slider_text(s, value);
    const u64 from = d.ed.buf.line_start(at->line);
    if (d.ed.buf.text(from + s.at, s.end - s.at) == text) return true;
    // (The cursor and what is selected stay by their text.)
    const auto moved = [&](u64 p) { return p >= from + s.end ? p + text.size() - (s.end - s.at) : p > from + s.at ? std::min<u64>(p, from + s.at + text.size()) : p; };
    const u64 cursor = moved(d.ed.cursor()), anchor = moved(d.ed.anchor());
    const bool again = d.ed.save_point() != point && d.ed.retake(point);
    if (again) {
        CellSlider was;  // (the text is as it was before the drag)
        if (find(d, at, &was)) s = was;
    }
    const u64 start = d.ed.buf.line_start(at->line) + s.at;
    const bool ok = d.ed.replace(start, start + (s.end - s.at), text);
    if (again) d.ed.end_group();
    if (!ok) return false;
    d.ed.move_to(anchor, false);
    if (cursor != anchor) d.ed.move_to(cursor, true);
    std::vector<Due>& due = due_[d.id];
    if (std::ranges::none_of(due, [&](const Due& o) { return o.name == at->name && o.line == at->line; })) due.push_back(*at);
    tick();
    status_.redraw();
    return true;
}

void CellSliderFeature::tick() {
    if (due_.empty()) return;
    std::vector<u64> ids;
    for (const auto& [id, due] : due_) ids.push_back(id);
    for (const u64 id : ids) {
        Doc* const d = docs_.find_doc(id);
        if (!d) {
            due_.erase(id);
            continue;
        }
        const bool note = notes_.runs(*d);
        if (note ? notes_.busy(*d) : NotebookFeature::busy(*d)) continue;
        std::vector<Due> due = std::move(due_[id]);
        due_.erase(id);
        Due at = due.front();
        due.erase(due.begin());
        CellSlider s;
        if (!find(*d, &at, &s)) continue;
        const bool ran = note ? notes_.rerun(*d, at.line) : notebooks_.rerun(*d, at.line);
        if (ran && !due.empty()) due_[id] = std::move(due);  // (the others after it)
    }
}

void CellSliderFeature::drag_to(float x) {
    Doc* const d = docs_.find_doc(drag_->hit.doc);
    if (!d) return drag_.reset();
    const Hit& h = drag_->hit;
    const int knob = h.knob;
    put(*d, &drag_->at, slider_value(h.slider, static_cast<double>((x * frame_.density() - static_cast<float>(h.x) - static_cast<float>(knob) / 2) / static_cast<float>(h.w - knob))), drag_->point);
}

bool CellSliderFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT) return false;
    const int px = static_cast<int>(b.x * frame_.density()), py = static_cast<int>(b.y * frame_.density());
    for (const Hit& h : hits_) {
        if (px < h.x || px >= h.x + h.w || py < h.y || py >= h.y + h.h) continue;
        Doc* const d = docs_.find_doc(h.doc);
        if (!d) return false;
        drag_ = Drag{h, {h.line, h.slider.name}, d->ed.save_point()};
        drag_to(b.x);
        status_.redraw();
        return true;
    }
    return false;
}

bool CellSliderFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!drag_) return false;
    drag_to(m.x);
    return true;
}

void CellSliderFeature::mouse_up() {
    if (std::exchange(drag_, std::nullopt)) status_.redraw();
}

// ---------------------------------------------------------------- the commands

void CellSliderFeature::make() {
    Doc* const d = docs_.front_doc();
    if (!d || !d->has_own_text() || d->read_only || d->loading) return status_.notify("The tab in front is not one to edit", 1);
    const u64 line = d->ed.buf.line_of(d->ed.cursor()), start = d->ed.buf.line_start(line), end = d->ed.line_end(line);
    if (notes_.runs(*d) ? !notes_.in_cell(*d, line) : !notebooks_.has_cells(*d)) return status_.notify("The cursor is in no cell that can be run", 1);
    const std::string text = d->ed.buf.text(start, std::min(end - start, kMostLine));
    if (cell_slider(text)) return status_.notify("It is a slider already: drag it, or change its range in the comment");
    std::string mark = code_style(docs_.code_language()).line;
    if (mark.empty()) mark = "#";
    const std::string comment = slider_comment(text, mark);
    if (comment.empty()) return status_.notify("Put the cursor on a line that gives a name a number, with no comment after it (n = 5)", 1);
    const u64 cursor = d->ed.cursor();
    if (!d->ed.replace(end, end, comment)) return;
    d->ed.move_to(cursor, false);
    status_.redraw();
}

void CellSliderFeature::step(int way) {
    Doc* const d = docs_.front_doc();
    if (!d || !d->has_own_text() || d->read_only || d->loading) return status_.notify("The tab in front is not one to edit", 1);
    u64 line = d->ed.buf.line_of(d->ed.cursor());
    const CellSlider* s = at_line(*d, line);
    if (!s) {  // (its cell's first)
        std::vector<PinnedCell> cells;
        std::vector<NotebookFeature::Gave> gave;
        if (notes_.runs(*d)) cells = cell_pins_note(note_run_cells(d->ed.buf.text(0, d->ed.buf.size())));
        else if (notebooks_.has_cells(*d)) notebooks_.code_cells(*d, &cells, &gave);
        for (const PinnedCell& c : cells)
            if (line >= c.line && line < c.end)
                for (u64 l = c.first; l < c.end && !s; ++l)
                    if ((s = at_line(*d, l))) line = l;
    }
    if (!s) return status_.notify("The cell has no slider: Make the number a slider makes one of a line such as n = 5", 1);
    Due at{line, s->name};
    const double to = s->value + way * s->step;
    if (to < s->low - s->step / 2 || to > s->high + s->step / 2) return status_.notify("The slider is at its " + std::string(way > 0 ? "end" : "start"));
    put(*d, &at, to, d->ed.save_point());
}

void CellSliderFeature::slide_for_test(const std::string& how, const std::function<void(u32 type, float x, float y)>& send) const {
    int line = 0, steps = 4;
    float from = 0, to = 1;
    if (std::sscanf(how.c_str(), "%d,%f,%f,%d", &line, &from, &to, &steps) < 3) return;
    const std::vector<Hit> hits = hits_;  // (they are found again as it moves)
    for (const Hit& h : hits) {
        if (h.line + 1 != static_cast<u64>(line)) continue;
        const float k = frame_.density(), knob = static_cast<float>(h.knob);
        const auto x = [&](float part) { return (static_cast<float>(h.x) + knob / 2 + part * (static_cast<float>(h.w) - knob)) / k; };
        const float y = (static_cast<float>(h.y) + static_cast<float>(h.h) / 2) / k;
        send(SDL_EVENT_MOUSE_BUTTON_DOWN, x(from), y);
        for (int i = 1; i <= steps; ++i) send(SDL_EVENT_MOUSE_MOTION, x(from + (to - from) * static_cast<float>(i) / static_cast<float>(steps)), y);
        send(SDL_EVENT_MOUSE_BUTTON_UP, x(to), y);
        return;
    }
    std::fprintf(stderr, "slide: no slider on line %d\n", line);
}

std::string CellSliderFeature::dump() const {
    std::string out;
    const double k = static_cast<double>(frame_.density());
    for (const Hit& h : hits_) {
        char b[160];
        const int knob = h.knob;
        std::snprintf(b, sizeof b, "%llu %s%s %.1f %.1f %.1f\n", static_cast<unsigned long long>(h.line + 1), h.slider.name.c_str(), slider_text(h.slider, h.slider.value).c_str(), (h.x + knob / 2.0) / k,
                      (h.x + h.w - knob / 2.0) / k, (h.y + h.h / 2.0) / k);
        out += b;
    }
    return out;
}

}  // namespace blit
