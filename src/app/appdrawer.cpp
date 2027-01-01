// The drawer: a tool (the terminal, Problems, Runs, any of the side panel's
// tabs that a split's tab can show) called up in a box over the text, and
// sent away again with the same key or Esc. The splits under it do not
// move: the box is a floating split, as a peek's is (apppeek.cpp), in no
// window's tree, so no session, layout or perspective keeps it.
//
// The terminals in it are the terminals' split's own (appterm.cpp's
// TermDock): while that split is hidden its pane is shown here instead,
// and goes back to being hidden after, its programs running all along. If
// the split is on show the key goes to it there, and back. A side panel
// tab keeps its own state, so its tool tab here (appreference.cpp) is made
// for each showing.
//
// It goes when the keyboard goes to another split (a problem gone to, a
// click beside it). Esc closes it unless something in it wants Esc: a tool
// with a filter or a box of its own to shut, or a terminal, whose program
// has Esc always, but for a shell known (by its OSC 133 marks) to be
// waiting at an empty prompt, and a program that has ended.
#include <algorithm>
#include <cmath>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdebug.hpp"
#include "apppanel.hpp"
#include "appsnippet.hpp"
#include "appterm.hpp"
#include "apptermdock.hpp"
#include "paintnote.hpp"
#include "termtabs.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr std::string_view kTerminal = "Terminal";
constexpr u32 kBlank = 0;

// The commands whose keys work wherever the keyboard is, a terminal too.
constexpr std::string_view kDrawerCommands[] = {"Show or hide the drawer", "Open a tool in the drawer\xE2\x80\xA6", "Terminal in the drawer", "Problems in the drawer",
                                                "Recent runs in the drawer", "Bookmarks in the drawer"};

}  // namespace

Pane* App::drawer_pane() const {
    if (!drawer_) return nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == drawer_) return p.get();
    return nullptr;
}

// The part of the window a click on the split being laid out is for: the
// drawer's own, where that is the drawer, which has its clicks before the
// splits do.
PaintPart App::part_in(PaintPart p) const { return pane_ == drawer_pane() ? PaintPart::kDrawer : p; }

// The split a floating one is over: what is opened from it goes there, and
// the keyboard after it.
Pane* App::host_of(const Pane* p) const {
    Pane* any = nullptr;
    for (const std::unique_ptr<Pane>& q : panes_) {
        if (q.get() == p || q->floating) continue;
        if (p && q->id == p->host) return q.get();
        if (!any || q->focused_ns > any->focused_ns) any = q.get();
    }
    return any;
}

// Its box: over the middle of the window's splits, most of their room.
void App::drawer_place(Pane& p) {
    int x0 = px_w_, y0 = px_h_, x1 = 0, y1 = 0;
    for (const std::unique_ptr<Pane>& q : panes_) {
        if (q->floating) continue;
        x0 = std::min(x0, q->x0), y0 = std::min(y0, q->y0), x1 = std::max(x1, q->x1), y1 = std::max(y1, q->y1);
    }
    if (x1 <= x0 || y1 <= y0) return;
    const int cw = font_->cell_w(), ch = font_->cell_h();
    auto part = [](int size, double share, int least) { return std::min(size, std::max(static_cast<int>(std::lround(size * share)), least)); };
    const int w = part(x1 - x0, 0.84, 60 * cw), h = part(y1 - y0, 0.76, tabs_px() + 10 * ch);
    p.x0 = x0 + (x1 - x0 - w) / 2;
    p.y0 = y0 + (y1 - y0 - h) / 2;
    p.x1 = p.x0 + w;
    p.y1 = p.y0 + h;
    p.text_y = std::min(p.y0 + tabs_px(), p.y1);
    p.text_x = p.x0;
}

// The key: the tool last in it (the terminal, the first time), or a tool by
// name; the one there already goes away.
void App::drawer_toggle(const std::string& named) {
    const std::string tool = named.empty() ? drawer_tool_ : named;
    if (Pane* p = drawer_pane()) {
        const bool same = named.empty() || tool == drawer_tool_;
        drawer_close();
        if (same && p) return;
    }
    drawer_open(tool);
}

void App::drawer_open(const std::string& tool) {
    if (peek_) peek_close();
    const bool terminal = tool == kTerminal;
    if (!terminal && !panel_tab_of(tool)) return notify("No tool called " + tool + " can be shown in the drawer", 1);
    Pane* const dock = dock_pane();
    if (terminal && dock) {  // (in view already, in its split: to it, and from it)
        if (pane_ == dock && !panel_has_keyboard()) return focus_pane(open_target());
        drawer_tool_ = tool;
        return TermDock::enter(*this, false);
    }
    if (terminal && scope_)  // (in view in another window)
        for (const auto& [i, q] : scope_->aside)
            if (term_dock().id && q->id == term_dock().id) {
                WindowAsk ask;
                ask.terminal = true;
                windows_later_.push_back(std::move(ask));
                return;
            }
    if (panes_.size() >= kMaxViews) return notify("No room for the drawer: close a split first", 1);
    Pane* const host = open_target();
    TermDock& k = term_dock();
    Pane* p = nullptr;
    if (terminal && k.away) {
        p = k.away.get();
        panes_.push_back(std::move(k.away));
    } else {
        p = add_pane();
        if (terminal) k.id = p->id;
    }
    p->floating = true;
    p->host = host->id;
    p->win = host->win;
    p->cache_rev = ~0ull;
    drawer_ = p->id;
    drawer_tool_ = tool;
    panel_focus(false);
    if (pane_ != host) focus_pane(host);
    drawer_place(*p);
    if (terminal) {
        TermDock::enter(*this, false);  // (its terminal last used, or a new one; says why if none starts)
    } else {
        PanelTab* const t = panel_tab_of(tool);
        if (t->shown) t->shown();  // (as in the side panel: what it lists, looked for again)
        if (!tool_open(p, tool)) return remove_pane(p);
        focus_pane(p);
    }
    pick_theme();
    dirty_ = true;
}

// It goes, and the keyboard back to the split it was called from. The
// terminals go on, hidden; a file's tab that got into it stays open, there.
void App::drawer_close() {
    Pane* p = drawer_pane();
    drawer_ = 0;
    if (!p) return;
    Pane* const host = host_of(p);
    if (!host) return;
    TermDock& k = term_dock();
    const bool terminals = p->id == k.id;
    if (terminals && p->doc && p->doc->term) k.term = p->doc->id;
    if (pane_ == p) focus_pane(host);
    for (size_t i = p->docs.size(); i-- > 0;) {
        const Doc& d = *p->docs[i];
        if (d.tool || (terminals && (d.term || debug().console_doc(d)))) continue;
        const bool last = p->docs.size() == 1;
        move_doc(p, i, host, host->docs.size());
        if (last) {  // (the move let go of the box)
            p = nullptr;
            break;
        }
    }
    if (p && terminals) {
        for (std::unique_ptr<Pane>& x : panes_)
            if (x.get() == p) k.away = std::move(x);
        std::erase_if(panes_, [](const std::unique_ptr<Pane>& x) { return !x; });
        k.away->unwrap();  // (as in dock_hide: hidden, it is told of no file that closes)
        k.away->floating = false;
        k.away->host = 0;
    } else if (p) {
        remove_pane(p);
    }
    place_panes(px_w_, px_h_);
    pick_theme();
    dirty_ = true;
}

// Each frame, before the splits are laid out: its place, last of the splits
// (drawn over the others); gone when the keyboard has gone to another.
void App::drawer_layout() {
    Pane* const p = drawer_pane();
    if (!p) return;
    if (!p->doc || (pane_ != p && !find_open_)) return drawer_close();
    if (panes_.back().get() != p) {
        auto it = std::ranges::find_if(panes_, [p](const std::unique_ptr<Pane>& q) { return q.get() == p; });
        std::rotate(it, it + 1, panes_.end());
    }
    p->view = kMaxViews;  // (none, until drawer_draw)
    drawer_place(*p);
}

// The box and what is in it, over everything the splits have drawn.
void App::drawer_draw(FrameDesc& fd, bool focused) {
    Pane* const p = drawer_pane();
    if (!p || !p->doc || fd.view_count >= kMaxViews || fd.popup_count + 4 >= std::size(fd.popups)) return;
    const Look l = look();
    const int edge = l.hair + static_cast<int>(std::ceil(l.box * 0.3f));  // (the round corners clear of the square rows inside)
    Popup& box = fd.popups[fd.popup_count++];
    box.x = p->x0 - edge;
    box.y = p->y0 - edge;
    box.w = p->x1 - p->x0 + 2 * edge;
    box.h = p->y1 - p->y0 + 2 * edge;
    box.cols = box.rows = 1;
    box.pad_x = box.w;  // (no cell shows: the box is all margin)
    box.cells = &kBlank;
    box.border_px = static_cast<float>(l.hair);
    box.bg = p->doc->tool ? theme_.popup_bg : theme_.bg;
    box.radius = l.box;
    box.shadow = l.shadow;
    box.shadow_dy = std::round(l.shadow * 0.3f);
    paint_ground(fd, PaintPart::kDrawer, {p->x0, p->y0, p->x1, p->y1}, "drawer");
    Pane* const keep = pane_;
    pane_ = p;
    place_view(pane_);
    p->view = fd.view_count;
    if (focused) focus_view_ = fd.view_count;
    fd.views[fd.view_count].after = fd.popup_count;  // (over the box, under its tabs)
    layout_pane(fd, focused);
    pane_ = keep;
    place_view(pane_);
    term_layout(fd, true);
    tool_layout(fd, true);
}

// The keys of the drawer's commands, wherever the keyboard is; and Esc in
// a tool or a terminal there.
bool App::drawer_key(const SDL_KeyboardEvent& k) {
    if (find_open_ || panel_has_keyboard()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))
        for (const std::string& title : commands_with_key(k))
            if (std::ranges::find(kDrawerCommands, title) != std::end(kDrawerCommands) && command_key(k)) {
                terms().drop_text();
                return true;
            }
    Pane* const p = drawer_pane();
    if (!p || pane_ != p || !p->doc || k.key != SDLK_ESCAPE || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (p->doc->tool) {
        if (cfg_.modal && vim_->mode() == Vim::kCommand) return false;  // (Vim's command line has it)
        if (tool_key(k)) return true;
    } else if (!p->doc->term || !TermTabs::esc_spare(*p->doc->term)) {
        return false;
    }
    drawer_close();
    return true;
}

// Esc in a text there (the debug console), when nothing in the text wants it.
bool App::drawer_text_key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_ESCAPE || !drawer_ || pane_ != drawer_pane() || !pane_->doc || pane_->doc->term || find_open_ || panel_has_keyboard()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (cfg_.modal && (vim_->mode() != Vim::kNormal || vim_->pending() || !vim_->showcmd().empty())) return false;
    if (pane_->doc->ed.multi() || snippets().active()) return false;
    drawer_close();
    return true;
}

bool App::over_drawer(int px, int py) const {
    const Pane* const p = drawer_pane();
    return p && pane_at(px, py) == p;
}

// A click in it is its own; one on the splits beside it sends it away, and
// goes on to where it was made.
bool App::drawer_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* const p = drawer_pane();
    if (!p) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    Pane* const over = pane_at(px, py);
    if (over != p) {
        if (over) drawer_close();
        return false;
    }
    if (tool_mouse_down(b) || term_mouse_down(b)) return true;
    if (panel_has_keyboard()) panel_focus(false);
    focus_pane(p);
    if (!tabs_mouse_down(b) && !p->doc->tool && !p->doc->term) on_mouse_down(b);
    dirty_ = true;
    return true;
}

bool App::drawer_wheel(const SDL_MouseWheelEvent& w) {
    if (!over_drawer(static_cast<int>(mouse_x_ * density_), static_cast<int>(mouse_y_ * density_))) return false;
    if (tool_wheel(w) || term_wheel(w)) return true;
    Pane* const keep = pane_;
    pane_ = drawer_pane();
    wheel_pane(w);
    pane_ = keep;
    return true;
}

// "Open a tool in the drawer...": the terminal, and the side panel's tabs
// that draw their own rows.
void App::drawer_pick() {
    std::vector<std::string> tools{std::string(kTerminal)};
    for (u32 i = 0; !panel_tab_name(i).empty(); ++i)
        if (panel_tab_here(i) && panel_tab_of(panel_tab_name(i))) tools.push_back(panel_tab_name(i));
    find_choose_item("Show which tool in the drawer?", tools, [this, tools](int i) {
        if (i < 0 || static_cast<size_t>(i) >= tools.size()) return;
        drawer_close();
        drawer_open(tools[static_cast<size_t>(i)]);
    });
}

// For the tests: the tool, whether it has the keyboard, and whether its box
// is inside the splits and clear of their edges.
std::string App::drawer_dump() {
    const Pane* const p = drawer_pane();
    if (!p || !p->doc) return "no drawer";
    std::string out = drawer_tool_ + " | " + (p->doc->title.empty() ? "untitled" : p->doc->title) + (pane_ == p ? " | keyboard" : " | not");
    int x0 = px_w_, y0 = px_h_, x1 = 0, y1 = 0;
    for (const std::unique_ptr<Pane>& q : panes_)
        if (!q->floating) x0 = std::min(x0, q->x0), y0 = std::min(y0, q->y0), x1 = std::max(x1, q->x1), y1 = std::max(y1, q->y1);
    return out + (p->x0 >= x0 && p->y0 >= y0 && p->x1 <= x1 && p->y1 <= y1 ? " | inside" : " | outside");
}

BLIT_COMMANDS(Drawer, 615) {
    cmds.own("Show or hide the drawer", {key(SDLK_GRAVE, ctl() | kA)}, [this] { drawer_toggle({}); }).state = [this] { return drawer_pane() ? 1 : 0; };
    cmds.own("Open a tool in the drawer\xE2\x80\xA6", {}, [this] { drawer_pick(); });
    cmds.own("Terminal in the drawer", {}, [this] { drawer_toggle("Terminal"); });
    cmds.own("Problems in the drawer", {}, [this] { drawer_toggle("Problems"); });
    cmds.own("Recent runs in the drawer", {}, [this] { drawer_toggle("Runs"); });
    cmds.own("Bookmarks in the drawer", {}, [this] { drawer_toggle("Bookmarks"); });
}

}  // namespace blit
