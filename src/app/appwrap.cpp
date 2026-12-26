// Soft wrap in the window: whether a split's file wraps (editor.soft_wrap,
// or its language in editor.soft_wrap_languages, or the file's own choice
// with "Soft wrap (on or off)"), and the split's map (wrap.hpp), kept for the
// split's width, which what goes by rows asks: the view, the cursor, a
// click, the moves up and down, the line numbers.
#include <algorithm>
#include <cmath>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdebug.hpp"
#include "applsp.hpp"
#include "appnotelive.hpp"
#include "appscriptmarks.hpp"
#include "lsp.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

// Where a split's view is, while its lines get other rows: kept on the row
// it was on, the same line from the same column. (A row that shows none of
// its line's text: as many rows into the line.)
class ViewKept {
public:
    ViewKept(const Pane& p, double ch) : ch_(ch), top_(at(p, p.scroll_y)), target_(at(p, p.target_y)) {}
    void put_back(Pane* p) const {
        p->scroll_y = y_of(*p, top_), p->target_y = y_of(*p, target_);
        p->cache_rev = ~0ull;
    }

private:
    struct At {
        u64 line = 0, below = 0;
        u32 col = 0;
        double part = 0;  // (of a row: scrolling between two; the rows above the text)
    };
    At at(const Pane& p, double y) const {
        const Wrap& w = *p.wrap;
        const double rows = y / ch_, row = std::max(0.0, std::floor(rows));
        const u64 r = static_cast<u64>(row), line = w.line_at(r);
        return {line, r - std::min(r, w.row_of(line)), w.start_col(r), rows - row};
    }
    double y_of(const Pane& p, const At& a) const {
        const Wrap& w = *p.wrap;
        const u64 rows = w.rows_of(a.line);
        const u64 row = rows == 0 ? w.row_of(a.line) - std::min<u64>(1, w.row_of(a.line)) : a.col == LineLook::kNoText ? w.row_of(a.line) + std::min(a.below, rows - 1) : w.row_at(a.line, a.col);
        return (static_cast<double>(row) + a.part) * ch_;
    }
    double ch_;
    At top_, target_;
};

constexpr u64 kLargest = 16u << 20;  // (a larger file does not wrap: its map would be made line by line, all of it)
static_assert(kLargest <= Editor::kOwnMost, "a file that wraps changes by edits only, which its map hears of");

}  // namespace

bool App::wrap_wanted(const Pane& p, const Doc* doc) const {
    if (!doc) doc = p.doc;
    if (!doc || p.floating) return doc && p.floating && doc->wrap_choice == 1;
    const Doc& d = *doc;
    if (d.drawn_over() || d.marks || d.loading || d.ed.buf.size() > kLargest) return false;
    if (d.wrap_choice >= 0) return d.wrap_choice == 1;
    if (d.large && !d.large_allowed) return false;  // (a large file, or minified code: until allowed, appbigfile.cpp)
    if (note_live().on(d)) return true;  // (a note shown finished as it is edited: appnotelive.cpp)
    if (debug().console_doc(d)) return true;  // (the debug console: a long value, an error, read whole)
    if (cfg_.soft_wrap) return true;
    if (cfg_.soft_wrap_languages.empty()) return false;
    std::string lang;
    if (!d.lang.empty()) {
        lang = d.lang == "-" ? std::string() : d.lang;
    } else if (!d.ed.path.empty()) {
        char head[128];
        const u64 n = d.ed.buf.read(0, head, sizeof head);
        const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
        lang = Syntax::language_for(d.ed.path, first, cfg_.grammars);
    }
    if (lang.empty()) lang = "text";
    return std::ranges::find(cfg_.soft_wrap_languages, lang) != cfg_.soft_wrap_languages.end();
}

// Before a split is laid out: its map made, or made again for a new width,
// file or folds; or let go of. The editor of the split with the keyboard
// moves up and down by its rows.
void App::wrap_sync(Pane& p) {
    if (!p.doc) return;
    Doc& d = *p.doc;
    if (!wrap_wanted(p)) {
        if (p.wrap) {
            p.unwrap();
            note_live().drop(p.id);
            if (&p == pane_ || d.ed.skip) d.ed.skip = d.folds.empty() ? nullptr : &d.folds;
            p.cache_rev = ~0ull;  // (the cursor's row: worked out again)
        }
        return;
    }
    if (!p.wrap) p.wrap = std::make_unique<Wrap>();
    const u64 before = p.wrap->rows();
    // A note shown finished as it is edited: what is drawn of its lines says
    // how many rows they take. The cursor moves by the rows of its text as
    // it is written, into each line of a table or a diagram.
    const bool live = !p.floating && note_live().on(d);
    if (p.wrap->doc() != d.id) p.wrap->detach();  // (what drew the last file's lines is not asked of this one's)
    LineLook* const drawn = live ? note_live().look(p.id, d) : nullptr;
    if (live && !p.as_written) p.as_written = std::make_unique<Wrap>();
    if (!live && p.as_written) p.as_written.reset();
    if (!live && p.wrap->look()) p.wrap->set_look(nullptr), note_live().drop(p.id), p.cache_rev = ~0ull;
    if (live) p.as_written->set(&d.ed, d.id, d.folds.empty() ? nullptr : &d.folds, d.folds.generation(), wrap_width(p), d.ed.tab_width);
    if (live && p.wrap->look() != drawn) p.wrap->set_look(drawn);
    p.wrap->set(&d.ed, d.id, d.folds.empty() ? nullptr : &d.folds, d.folds.generation(), wrap_width(p), d.ed.tab_width);
    // The inlay hints take room in the rows: given again as the server sends
    // new ones (the map moves them with each edit meanwhile, as the server's
    // own are moved). On the cursor's line too, where they are not drawn, so
    // that a line's rows stay as they are as the cursor comes and goes.
    const std::vector<InlayHint>* hints = cfg_.lsp && cfg_.lsp_inlay_hints && lsp_->can_hint(d.id) ? lsp_->hints(d.id) : nullptr;
    // (And the texts scripts draw between characters, blit.mark's inline.)
    const u64 key = (hints ? lsp_->hints_given(d.id) * 0x9E3779B97F4A7C15ull + reinterpret_cast<u64>(hints) : 0) ^ (script_ ? script_marks().puts_key(d) * 0xC2B2AE3D27D4EB4Full : 0);
    if (key != p.wrap->hints_key()) {
        std::vector<Wrap::Hint> h;
        if (hints) {
            h.reserve(hints->size());
            for (const InlayHint& x : *hints) h.push_back({x.off, std::max<u32>(1, width_of(lsp().hint_text(x)))});
        }
        if (const auto puts = script_ ? script_marks().puts(d) : std::vector<std::pair<u64, u32>>(); !puts.empty()) {
            for (const auto& [off, cols] : puts) h.push_back({off, cols});
            std::ranges::stable_sort(h, {}, &Wrap::Hint::off);
        }
        // A server answers for the lines near the view only, so its new
        // hints give rows to some lines and take them from others above
        // it: the view stays on the row it was on, the same line from the
        // same column (the top line's own rows may be others now: a part
        // of the way through them would be another row).
        if (live) p.as_written->set_hints(h, key);
        const ViewKept kept(p, pane_font(p).cell_h());
        if (p.wrap->set_hints(std::move(h), key)) kept.put_back(&p);
    }
    if (live) live_sync(p);
    if (p.wrap->rows() != before) p.cache_rev = ~0ull;
    if (&p == pane_) d.ed.skip = live ? p.as_written.get() : p.wrap.get();
    p.scroll_x = p.target_x = 0;  // (nothing goes past the right edge)
}

// What is drawn of a note's lines brought up to date: with its text, where
// the cursor is, and what the preview's worker has drawn of it since.
void App::live_sync(Pane& p) {
    if (!p.wrap || !p.doc || !p.wrap->look() || p.wrap->doc() != p.doc->id) return;  // (another file come in front: its map is made as it is laid out)
    NoteLiveFeature& live = note_live();
    const double ch = pane_font(p).cell_h();
    const ViewKept kept(p, ch);
    const u64 was = live.gen(p.id);
    const double vh = p.y1 - p.text_y;
    const u32 tall = static_cast<u32>(std::max(1.0, vh / ch));
    // (Drawings above the cursor that take more rows than their text did
    // must not push its line out of the view it was in.)
    const auto cursor_y = [&] {
        const Editor& ed = p.doc->ed;
        const u64 line = ed.buf.line_of(ed.cursor());
        u64 row = 0;
        u32 x = 0;
        shown_at(p, line, ed.col_between(ed.buf.line_start(line), ed.cursor()), &row, &x);
        return static_cast<double>(row) * ch;
    };
    const bool here = p.doc->placed == p.id;
    const double y = here ? cursor_y() : 0;
    const bool seen = here && y + ch > p.target_y && y < p.target_y + vh;
    if (live.sync(p.id, *p.doc, *p.wrap, tall, here)) {
        kept.put_back(&p);
        const double now = seen ? cursor_y() : 0;
        if (const double by = now + ch - vh - p.target_y; seen && by > 0) p.target_y += by, p.scroll_y += by;
    }
    if (live.gen(p.id) != was) p.cache_rev = ~0ull;
}

void App::shown_at(const Pane& p, u64 line, u32 col, u64* row, u32* x) const {
    const Wrap* const w = p.wrap && p.doc && p.wrap->doc() == p.doc->id ? p.wrap.get() : nullptr;
    if (!w) return *row = row_of_line(line), *x = col, void();
    u32 below = 0;
    if (w->look() && note_live().place(p.id, line, col, &below, x)) return *row = w->row_of(line) + below, void();
    *row = w->row_at(line, col);  // (lines wrapped: the row of its part of the line, along it)
    *x = col - std::min(col, w->start_col(*row));
}

// Its rows on show put in the split's view (appnotelive.cpp), before what lies over them.
void App::live_layout(FrameDesc& fd, TextView& v) {
    Pane& p = *pane_;
    if (!p.wrap || !p.doc || !p.wrap->look() || p.wrap->doc() != p.doc->id) return;
    const int cw = text_cw(), ch = text_ch();
    const i64 sy = std::llround(p.scroll_y);
    const i64 top = sy < 0 ? 0 : sy / ch;
    const NoteLiveFeature::At at{.left = p.text_x + pad_x_, .top = p.text_y + static_cast<int>(top * ch - sy), .x0 = p.text_x, .y0 = p.text_y, .x1 = p.x1 - minimap_px(p), .y1 = p.y1, .cw = cw, .ch = ch};
    note_live().layout(fd, p.id, *p.wrap, v, static_cast<u64>(top), at, live_inks_);
    v.grid.rows_key = v.grid.rows_key * 1000003 + note_live().gen(p.id);
}

// The columns a split's rows hold.
u32 App::wrap_width(const Pane& p) const {
    const int cw = pane_font(p).cell_w();
    const int text = p.x1 - p.text_x - pad_x_ - minimap_px(p) - cw;  // (a column left over: the cursor at a row's end)
    return static_cast<u32>(std::max(8 * cw, text) / cw);
}

// A view's top, as a session keeps it: rows of the split's map (its soft
// wrap, or what is folded) as a line and the part through it, and back. A
// file not in front there has no map of its own: it is walked to.
double App::view_line(const Pane& p, const Doc& d, double rows) const {
    rows = std::max(0.0, rows);
    const Folds* f = d.folds.empty() ? nullptr : &d.folds;
    if (f) f->sync(d.ed.buf, d.ed.revision());
    if (&d == p.doc && p.wrap && p.wrap->doc() == d.id) return p.wrap->top_line(rows);
    if (&d != p.doc && wrap_wanted(p, &d)) return Wrap::walk_line(d.ed, f, wrap_width(p), d.ed.tab_width, rows);
    if (!f) return rows;
    const double row = std::floor(rows);
    return static_cast<double>(f->line_at(static_cast<u64>(row))) + (rows - row);
}

double App::view_rows(const Pane& p, const Doc& d, double line) const {
    const u64 lines = d.ed.buf.line_count();
    line = std::clamp(line, 0.0, static_cast<double>(lines > 0 ? lines - 1 : 0) + 0.9999);
    const Folds* f = d.folds.empty() ? nullptr : &d.folds;
    if (f) f->sync(d.ed.buf, d.ed.revision());
    if (&d == p.doc && p.wrap && p.wrap->doc() == d.id) return p.wrap->top_rows(line);
    if (&d != p.doc && wrap_wanted(p, &d)) return Wrap::walk_rows(d.ed, f, wrap_width(p), d.ed.tab_width, line);
    if (!f) return line;
    const double whole = std::floor(line);
    const u64 l = static_cast<u64>(whole);
    return static_cast<double>(f->row_of(l)) + (f->hidden(l) ? 0 : line - whole);
}

const Wrap* App::wrap_on() const {
    const Pane* p = pane_;
    return p && p->wrap && p->doc && p->wrap->doc() == p->doc->id ? p->wrap.get() : nullptr;
}

// "Soft wrap (on or off)": the file in front wraps, or not, whatever the settings say.
void App::wrap_toggle() {
    Doc& d = *pane_->doc;
    d.wrap_choice = wrap_on() ? 0 : 1;
    wrap_sync(*pane_);
    if (d.wrap_choice == 1 && !wrap_on() && !d.loading) {  // (a file on its way wraps once it is here)
        d.wrap_choice = -1;
        return notify(d.ed.buf.size() > kLargest ? "A file larger than 16 MB does not wrap" : "This tab does not wrap");
    }
    pane_->cache_rev = ~0ull;
    scroll_to_cursor();
    dirty_ = true;
}

// A document that goes: the maps made for it let go of it first.
void App::wrap_forget(const Doc& d) {
    for (Pane* const p : all_panes())
        if ((p->wrap && p->wrap->doc() == d.id) || (p->as_written && p->as_written->doc() == d.id)) {
            p->unwrap();
            note_live().drop(p->id);
            p->cache_rev = ~0ull;
        }
}

// For the tests: the split in front's wrap (its width and rows, and the
// rows on show: each line from 1, and the column its row starts at), or off.
std::string App::wrap_dump() {
    const Wrap* w = wrap_on();
    if (!w) return "off";
    std::string out = "width " + std::to_string(w->width()) + ", " + std::to_string(w->rows()) + " rows:";
    const u64 top = static_cast<u64>(std::max(0.0, pane_->scroll_y)) / static_cast<u64>(text_ch());
    for (u64 r = top; r < std::min<u64>(w->rows(), top + 12); ++r) out += " " + std::to_string(w->line_at(r) + 1) + "@" + std::to_string(w->start_col(r));
    return out;
}

BLIT_COMMANDS(Wrap, 530) {
    cmds.own("Soft wrap (on or off)", {key(SDLK_Z, kA)}, [this] { wrap_toggle(); }).state = [this] { return wrap_on() ? 1 : 0; };
    cmds.renamed("Toggle soft wrap", "Soft wrap (on or off)");
}

}  // namespace blit
