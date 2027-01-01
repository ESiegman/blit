// Tool tabs and the reference slot.
//
// A tool tab is one of the side panel's tabs (Git, Debug, Problems, Build,
// Tests, Profile, Targets: each that draws its own rows) shown as a split's
// tab: drawn over its text area as the panel draws it, its keys, typing,
// clicks and wheel the tab's own as they are in the panel. Being a tab, it
// goes where any tab goes: another split, the reference slot, a window of
// its own ("Move the side panel tab to a new window" tears one off, "Dock
// the tool tab in the side panel" puts it back).
//
// The reference slot is a split along the right of the first window (beside
// the terminals' split, not over it) that keeps what is pinned there in view
// while one works elsewhere: a file (shown there too, the same text), a
// preview, a picture or a PDF (moved there: they have one view), a tool tab.
// A file opened or gone to while the keyboard is in it opens in the split it
// came from, so what is pinned stays where it is. The session and layouts by
// name keep it (refslot.hpp's lines): its files by path, its tool tabs by
// the side panel tab's name, and the one on show.
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>

#include "app.hpp"
#include "appcommands.hpp"
#include "apppanel.hpp"
#include "appterm.hpp"
#include "paintnote.hpp"
#include "refslot.hpp"
#include "textbox.hpp"
#include "vim.hpp"

namespace blit {

// A tool tab's view (Doc::tool): which side panel tab it shows, and its
// cells as last drawn.
struct ToolTab {
    std::string tab;  // the side panel tab's name
    TextBox box;      // its rows, row 0 (the panel's tab bar) not shown
    std::array<u64, 2> drawn{};
    u64 font_gen = 0, theme_gen = 0;
    bool focus = false, ever = false;
    int x = 0, y = 0, w = 0, h = 0, pad_x = 0, pad_y = 0;  // where it was drawn, in pixels
    float tones[8][4] = {};
    float values[32][4] = {};
};

namespace {

// The empty tab a split is begun with (its first tab takes its place).
bool placeholder(const Doc& d) {
    return d.kind() == DocKind::kText && !d.tool && d.ed.path.empty() && d.title.empty() && d.ed.buf.size() == 0 && !d.ed.modified() && !d.read_only;
}

}  // namespace

// ---------------------------------------------------------------- tool tabs

Doc* App::tool_open(Pane* into, const std::string& tab) {
    if (!into || !panel_tab_of(tab)) return nullptr;
    Pane* const keep = pane_;
    pane_ = into;
    Doc* d = nullptr;
    size_t at = into->docs.size();
    for (size_t i = 0; i < into->docs.size(); ++i)
        if (into->docs[i]->tool && into->docs[i]->tool->tab == tab) d = into->docs[i].get(), at = i;
    if (!d) {
        if (into->doc && placeholder(*into->doc) && views_of(into->doc) == 1) {
            d = into->doc;
            at = into->tab;
        } else {
            at = into->doc ? into->tab + 1 : 0;
            d = add_doc(at);
        }
        d->tool = std::make_shared<ToolTab>();
        d->tool->tab = tab;
        d->title = tab;
        d->read_only = true;
        d->no_numbers = true;
    }
    tab_show(at);
    bool kept = false;
    for (const std::unique_ptr<Pane>& p : panes_) kept |= p.get() == keep;
    pane_ = kept ? keep : into;
    place_view(pane_);
    dirty_ = true;
    return d;
}

std::string App::tool_panel_tab(bool keyboard_only) {
    if (keyboard_only && !panel_has_keyboard()) return {};
    const std::string name = panel_tab_name(panel_tab());
    if (name.empty()) {
        notify("A plugin's tab stays in the side panel", 1);
        return {};
    }
    if (!panel_tab_of(name)) {
        notify("The " + name + " tab stays in the side panel: it is how files are opened", 1);
        return {};
    }
    return name;
}

u64 App::tool_gen(const Pane& p) {
    if (!p.doc || !p.doc->tool) return 0;
    PanelTab* t = panel_tab_of(p.doc->tool->tab);
    if (!t || !t->gen) return frames_;  // (what it shows is not counted: drawn again with the first window)
    const std::array<u64, 2> g = t->gen();
    return g[0] * 1000003 + g[1];
}

// Each split's tool tab in front, over its text area, as the panel draws it.
void App::tool_layout(FrameDesc& fd, bool drawer) {
    const int cw = font_->cell_w(), ch = font_->cell_h();
    const Look lk = look();
    const Pane* const keys = keys_ ? keys_ : pane_;
    for (const std::unique_ptr<Pane>& up : panes_) {
        Pane& p = *up;
        if (!p.doc || !p.doc->tool || p.floating != drawer) continue;  // (the drawer's own after everything under it: appdrawer.cpp)
        if (fd.popup_count >= std::size(fd.popups)) break;
        ToolTab& v = *p.doc->tool;
        PanelTab* const t = panel_tab_of(v.tab);
        const int x = p.x0, y = p.text_y, w = p.x1 - p.x0, h = p.y1 - p.text_y;
        if (!t || w < cw * 6 || h < ch * 2) continue;
        const int pad_x = lk.edge, pad_y = lk.pad_y;
        const u32 cols = static_cast<u32>(std::max(1, (w - 2 * pad_x) / cw)), rows = static_cast<u32>(std::max(1, (h - 2 * pad_y) / ch));
        const bool focus = &p == keys && !panel_has_keyboard() && !find_open_;
        const std::array<u64, 2> gen = t->gen ? t->gen() : std::array<u64, 2>{};
        if (!v.ever || !t->gen || gen != v.drawn || cols != v.box.cols || rows + 1 != v.box.rows || focus != v.focus || font_->generation() != v.font_gen ||
            theme_gen_ != v.theme_gen) {
            v.box.resize(cols, rows + 1);
            panel_tool_draw(*t, v.box, focus);
            v.drawn = gen;
            v.focus = focus;
            v.font_gen = font_->generation();
            v.theme_gen = theme_gen_;
            v.ever = true;
        }
        v.x = x, v.y = y, v.w = w, v.h = h, v.pad_x = pad_x, v.pad_y = pad_y;
        Popup& pp = fd.popups[fd.popup_count++];
        pp.x = x;
        pp.y = y;
        pp.w = w;
        pp.h = h;
        pp.pad_x = pad_x;
        pp.pad_y = pad_y;
        pp.cols = cols;
        pp.rows = rows;
        pp.cells = v.box.cells.data() + cols;  // (from row 1: row 0 is the panel's tab bar)
        pp.border_px = 0;
        paint_rows(fd, &p == drawer_pane() ? PaintPart::kDrawer : PaintPart::kContent, pp, ch, "row");
        panel_tool_look(*t, pp, v.tones, v.values);
    }
}

bool App::tool_key(const SDL_KeyboardEvent& k) {
    Doc* const d = pane_->doc;
    if (!d || !d->tool) return false;
    if (cfg_.modal && vim_->mode() == Vim::kCommand) return false;  // (Vim's command line has the keys)
    const bool plain = !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI));
    if (cfg_.modal && plain && k.key == SDLK_SEMICOLON && (k.mod & SDL_KMOD_SHIFT)) return false;  // (`:` opens Vim's command line)
    PanelTab* const t = panel_tab_of(d->tool->tab);
    if (!t) return false;
    auto took = [&](bool moved) {
        if (moved || !t->text) terms().drop_text();  // (a key's text is not typed after it, unless the tab takes typing: the Git tab's message)
        dirty_ = true;
        return true;
    };
    if (t->key_first && t->key_first(k)) return took(false);
    // (As in the panel: j and k go down and up the list.)
    SDL_KeyboardEvent to = k;
    const bool moved = plain && (k.key == SDLK_J || k.key == SDLK_K);
    if (moved) to.key = k.key == SDLK_J ? SDLK_DOWN : SDLK_UP, to.mod = 0;
    if (t->key && t->key(to)) return took(moved);
    return false;
}

bool App::tool_text(std::string_view text) {
    Doc* const d = pane_->doc;
    if (!d || !d->tool) return false;
    if (cfg_.modal && (vim_->mode() == Vim::kCommand || text == ":")) return false;
    PanelTab* const t = panel_tab_of(d->tool->tab);
    if (!t || !t->text) return false;
    if (t->text(text)) dirty_ = true;
    return true;
}

bool App::tool_mouse_down(const SDL_MouseButtonEvent& b) {
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    const int cw = font_->cell_w(), ch = font_->cell_h();
    for (const std::unique_ptr<Pane>& up : panes_) {
        Pane& p = *up;
        if (!p.doc || !p.doc->tool || pane_at(px, py) != &p) continue;
        const ToolTab& v = *p.doc->tool;
        if (!v.ever || px < v.x || py < v.y || px >= v.x + v.w || py >= v.y + v.h) continue;
        PanelTab* const t = panel_tab_of(v.tab);
        if (!t) return false;
        if (panel_has_keyboard()) panel_focus(false);
        focus_pane(&p);
        const int row = (py - v.y - v.pad_y) / ch + 1, col = (px - v.x - v.pad_x) / cw;
        if (t->click && py >= v.y + v.pad_y && row >= 1 && col >= 0) t->click(row, col, b);
        dirty_ = true;
        return true;
    }
    return false;
}

bool App::tool_wheel(const SDL_MouseWheelEvent& w) {
    const int px = static_cast<int>(mouse_x_ * density_), py = static_cast<int>(mouse_y_ * density_);
    for (const std::unique_ptr<Pane>& up : panes_) {
        const Pane& p = *up;
        if (!p.doc || !p.doc->tool || pane_at(px, py) != &p) continue;
        const ToolTab& v = *p.doc->tool;
        if (!v.ever || px < v.x || py < v.y || px >= v.x + v.w || py >= v.y + v.h) continue;
        PanelTab* const t = panel_tab_of(v.tab);
        if (t && t->wheel) t->wheel(w.y);
        dirty_ = true;
        return true;
    }
    return false;
}

// "Move the side panel tab to a new window": its tool tab (the one open
// already, or a new one) in a window of its own, with the keyboard.
void App::tool_tear() {
    const std::string tab = tool_panel_tab(false);
    if (tab.empty()) return;
    Pane* from = nullptr;
    Doc* d = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->tool && x->tool->tab == tab) from = p.get(), d = x.get();
    if (!d) {
        from = open_target();
        d = tool_open(from, tab);
        if (!d) return;
    }
    panel_focus(false);
    window_tear(from->id, d->id, false, false, 0, 0);
}

// "Dock the tool tab in the side panel": the tool tab in front closed (its
// window with it, if it was the last tab there), its tab shown in the side
// panel with the keyboard.
void App::tool_dock() {
    Doc* const d = pane_->doc;
    if (!d || !d->tool) return notify("The tab in front is not a side panel tab", 1);
    const std::string tab = d->tool->tab;
    tab_close(pane_->tab, true);
    if (scoped_ && win_on_ != 0) {  // (from another window: the keyboard goes to the first once this event is over)
        WindowAsk ask;
        ask.tool = tab;
        windows_later_.push_back(std::move(ask));
        return;
    }
    tool_docked(tab);
}

// The keyboard back in the first window, on the side panel's tab.
void App::tool_docked(const std::string& tab) {
    if (pane_ && pane_->win != 0) {
        Pane* home = nullptr;
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->win == 0 && p->doc && !p->floating && (!home || p->focused_ns > home->focused_ns)) home = p.get();
        if (home) focus_pane(home);
    }
    panel_show_named(tab);
    if (win_) SDL_RaiseWindow(win_);
    dirty_ = true;
}

// ---------------------------------------------------------------- the reference slot

Pane* App::ref_pane() const {
    if (!ref_id_ || panes_.size() < 2) return nullptr;  // (the only split left is not beside anything)
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == ref_id_ && !p->floating) return last_split(p.get()) ? nullptr : p.get();
    return nullptr;
}

Pane* App::ref_make() {
    if (Pane* p = ref_pane()) return p;
    if (!split_ || !chrome_here()) return nullptr;
    // Along the right of every split of the first window, but for the
    // terminals' split along its bottom: beside the rest, above that.
    std::unique_ptr<SplitNode>* at = &split_;
    if (Pane* dock = dock_pane(); dock && !split_->pane && !split_->side_by_side && split_->b && split_->b->pane == dock) at = &split_->a;
    Pane* const p = (*at)->pane ? split_pane((*at)->pane, kEdgeRight) : pane_right_of(*at);
    if (!p) {
        notify("No room for the reference slot", 1);
        return nullptr;
    }
    split_room(p, 0.34f);
    ref_id_ = p->id;
    Pane* const keep = pane_;
    pane_ = p;
    p->doc = add_doc(0);  // (a split is never without a tab: the first pinned takes this one's place)
    p->tab = 0;
    pane_ = keep;
    dirty_ = true;
    return p;
}

// The empty tab the slot was begun with gone, and the first pinned let go
// while there are more than RefSlot::kMax.
void App::ref_trim(Pane* r) {
    Pane* const keep = pane_;
    pane_ = r;
    for (size_t i = 0; i < r->docs.size() && r->docs.size() > 1; ++i)
        if (placeholder(*r->docs[i]) && views_of(r->docs[i].get()) == 1) {
            tab_close(i, true);
            break;
        }
    while (ref_pane() == r && r->docs.size() > RefSlot::kMax)
        if (!tab_close(0)) break;
    bool kept = false;
    for (const std::unique_ptr<Pane>& p : panes_) kept |= p.get() == keep;
    pane_ = kept ? keep : open_target();
    place_view(pane_);
}

void App::ref_pin() {
    if (!chrome_here()) return notify("The reference slot is in the first window: pin from there", 1);
    std::string tool;
    if (panel_has_keyboard()) {
        tool = tool_panel_tab(true);
        if (tool.empty()) return;
    }
    Pane* const from = pane_;
    Doc* const d = from ? from->doc : nullptr;
    if (tool.empty() && !d) return;
    if (tool.empty() && from == ref_pane()) return notify("The tab is pinned already", 1);
    const u64 from_id = from ? from->id : 0;
    Pane* const r = ref_make();
    if (!r) return;
    std::string name;
    if (!tool.empty()) {  // the side panel's tab: its tool tab (moved there, if one is open elsewhere)
        Pane* had = nullptr;
        size_t at = 0;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (size_t i = 0; i < p->docs.size(); ++i)
                if (p->docs[i]->tool && p->docs[i]->tool->tab == tool && p.get() != r) had = p.get(), at = i;
        if (had) move_doc(had, at, r, r->tab + 1);
        else tool_open(r, tool);
        name = tool;
    } else {
        for (size_t i = 0; i < r->docs.size(); ++i)
            if (r->docs[i].get() == d) {
                Pane* const keep = pane_;
                pane_ = r;
                tab_show(i);
                pane_ = keep;
                place_view(pane_);
                return notify("The tab is pinned already", 1);
            }
        name = d->title.empty() ? d->ed.path.substr(d->ed.path.find_last_of('/') + 1) : d->title;
        if (name.empty()) name = "untitled";
        if (shareable(*d)) {  // a file: shown there too, the same text
            size_t index = from->tab;
            Pane* const keep = pane_;
            pane_ = r;
            show_also(from, index);
            pane_ = keep;
            place_view(pane_);
        } else {  // a preview, a picture, a PDF, a tool tab: one view, moved there
            move_doc(from, from->tab, r, r->tab + 1);
        }
    }
    if (ref_pane() != r) return;
    ref_trim(r);
    // (The keyboard stays where it was: the side panel, or the split, if it is still there.)
    if (tool.empty())
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->id == from_id && p.get() != r) focus_pane(p.get());
    notify("Pinned " + name + " to the reference slot");
    dirty_ = true;
}

void App::ref_unpin() {
    Pane* const r = ref_pane();
    if (!r) return notify("Nothing is pinned", 1);
    Pane* const keep = pane_;
    pane_ = r;
    tab_close(r->tab);
    bool kept = false;
    for (const std::unique_ptr<Pane>& p : panes_) kept |= p.get() == keep;
    pane_ = kept ? keep : open_target();
    if (pane_ == ref_pane() && keep != r) pane_ = open_target();
    place_view(pane_);
    dirty_ = true;
}

void App::ref_cycle(int by) {
    Pane* const r = ref_pane();
    if (!r) return notify("Nothing is pinned", 1);
    if (r->docs.size() < 2) return notify("Only one thing is pinned", 1);
    RefSlot s;  // (round the ends as the list does)
    s.list.resize(r->docs.size());
    s.front = r->tab;
    s.cycle(by);
    Pane* const keep = pane_;
    pane_ = r;
    tab_show(s.front);
    pane_ = keep;
    place_view(pane_);
    dirty_ = true;
}

void App::ref_go() {
    Pane* const r = ref_pane();
    if (!r) return notify("Nothing is pinned", 1);
    if (panel_has_keyboard()) panel_focus(false);
    if (pane_ != r) {
        focus_pane(r);
    } else if (Pane* to = open_target(); to && to != r) {
        focus_pane(to);
    }
    dirty_ = true;
}

void App::ref_close() {
    Pane* r = ref_pane();
    if (!r) return notify("Nothing is pinned", 1);
    Pane* const keep = pane_ == r ? nullptr : pane_;
    for (size_t tries = r->docs.size() + 1; tries-- > 0 && (r = ref_pane());) {
        pane_ = r;
        if (!tab_close(r->docs.size() - 1)) break;  // (the user kept a file with changes)
    }
    bool kept = false;
    for (const std::unique_ptr<Pane>& p : panes_) kept |= p.get() == keep;
    pane_ = kept ? keep : open_target();
    if (pane_ == ref_pane()) pane_ = open_target();
    place_view(pane_);
    dirty_ = true;
}

std::string App::ref_text() {
    const Pane* const r = ref_pane();
    if (!r) return {};
    RefSlot s;
    for (size_t i = 0; i < r->docs.size(); ++i) {
        const Doc& d = *r->docs[i];
        RefEntry e;
        if (d.tool) e = {RefEntry::kTool, d.tool->tab};
        else if (!d.ed.path.empty() && d.title.empty()) e = {RefEntry::kFile, full_path(d.ed.path)};
        else continue;  // (a preview, a terminal: nothing to open again by name)
        if (!ref_name_ok(e.name) || s.find(e) < s.list.size()) continue;
        if (i <= r->tab) s.front = s.list.size();
        s.list.push_back(std::move(e));
    }
    return s.text();
}

void App::ref_restore(const RefSlot& slot) {
    if (slot.empty() || !chrome_here()) return;
    Pane* const keep = pane_;
    Pane* const r = ref_make();
    if (!r) return;
    for (const RefEntry& e : slot.list) {
        if (ref_pane() != r) break;
        pane_ = r;
        tab_show(r->docs.size() - 1);  // (each after the last: in the slot's order)
        if (e.kind == RefEntry::kTool) {
            Pane* had = nullptr;  // (one open elsewhere, as a layout leaves it: moved there)
            size_t at = 0;
            for (const std::unique_ptr<Pane>& p : panes_)
                for (size_t i = 0; i < p->docs.size(); ++i)
                    if (p->docs[i]->tool && p->docs[i]->tool->tab == e.name && p.get() != r) had = p.get(), at = i;
            if (had) move_doc(had, at, r, r->docs.size());
            else tool_open(r, e.name);
            continue;
        }
        Pane* where = nullptr;
        size_t have = 0;
        if (find_open(e.name, &where, &have)) {
            if (where == r) continue;
            if (shareable(*where->docs[have])) show_also(where, have);
            else move_doc(where, have, r, r->docs.size());
            continue;
        }
        pane_ = r;
        ref_filling_ = true;
        open_path(e.name.c_str(), true);
        ref_filling_ = false;
    }
    if (ref_pane() != r) return;
    ref_trim(r);
    if (const RefEntry* on = slot.shown())
        for (size_t i = 0; i < r->docs.size(); ++i) {
            const Doc& d = *r->docs[i];
            if (on->kind == RefEntry::kTool ? d.tool && d.tool->tab == on->name : !d.tool && !d.ed.path.empty() && full_path(d.ed.path) == on->name) {
                pane_ = r;
                tab_show(i);
            }
        }
    bool kept = false;
    for (const std::unique_ptr<Pane>& p : panes_) kept |= p.get() == keep;
    pane_ = kept && keep != r ? keep : open_target();
    place_view(pane_);
    dirty_ = true;
}

std::string App::ref_dump() {
    const Pane* const r = ref_pane();
    if (!r) return "ref: none";
    std::string out = "ref:";
    for (size_t i = 0; i < r->docs.size(); ++i) {
        const Doc& d = *r->docs[i];
        const std::string t = d.tool ? "@" + d.tool->tab : !d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1);
        out += " " + (r->doc == &d ? "*" + t : t);
    }
    return out + (pane_ == r ? " <" : "");
}

std::string App::tool_dump() {
    const Doc* const d = pane_ ? pane_->doc : nullptr;
    if (!d || !d->tool) return "tool: none";
    const ToolTab& v = *d->tool;
    size_t on = 0, sel = 0;
    for (size_t i = v.box.cols; i < v.box.cells.size(); ++i) {
        on += v.box.cells[i] != 0;
        if (!sel && (v.box.cells[i] & kCellSelected)) sel = i / v.box.cols;
    }
    return "tool: " + v.tab + " " + std::to_string(v.box.cols) + "x" + std::to_string(v.box.rows ? v.box.rows - 1 : 0) + (on ? " drawn" : " blank") + (v.focus ? " focus" : "") +
           (sel ? " row " + std::to_string(sel) : std::string());
}

BLIT_COMMANDS(Reference, 625) {
    // The reference slot and tool tabs (appreference.cpp).
    cmds.own("Pin to the reference slot", {}, [this] { ref_pin(); });
    cmds.own("Unpin the reference", {}, [this] { ref_unpin(); });
    cmds.own("Show the next reference", {}, [this] { ref_cycle(1); });
    cmds.own("Show the reference before", {}, [this] { ref_cycle(-1); });
    cmds.own("Go to the reference slot (or back)", {}, [this] { ref_go(); });
    cmds.own("Close the reference slot", {}, [this] { ref_close(); });
    cmds.own("Move the side panel tab to a new window", {}, [this] { tool_tear(); });
    cmds.own("Dock the tool tab in the side panel", {}, [this] { tool_dock(); });
}

}  // namespace blit
