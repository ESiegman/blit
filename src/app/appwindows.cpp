// More windows than the first: a tab moved to a window of its own, which
// can go to another screen (the waves on one monitor, the code on the
// other). Such a window has splits of its own, a tree as the first
// window's is, with their tabs and tab bars; the side panel, the toolbar
// and strips, the status bar and the command line stay the first window's.
//
// One GPU device draws every window (Renderer::add_window), so the glyph
// atlas and the pictures are the same for all of them. A window's events
// and its frame's layout run in a WindowScope: only its own splits in
// panes_ (the others put aside, and back after), its tree as tree_on(),
// and, when the split with the keyboard is in another window, its own last
// focused split standing in as pane_ (keys_ then holds the one with the
// keyboard): what lays out a frame or takes a click finds what it always
// did. Keys go to the split with the keyboard, in its window's scope.
//
// Closing a window (its close button) moves its tabs back to the first
// window; a window whose last tab goes closes. Off a display (the tests'
// --offscreen) a window has no window of the system's: it is drawn into the
// offscreen target when a script says so (window:N), and its events are the
// script's while it does.
#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cstdio>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdesktop.hpp"
#include "applsp.hpp"
#include "fnv.hpp"
#include "render.hpp"
#include "windowmake.hpp"

namespace blit {

std::unique_ptr<SplitNode>& App::tree_of_window(u32 id) {
    if (AppWindow* w = window_of(id)) return w->split;
    return split_;
}

std::unique_ptr<SplitNode>& App::tree_of(const Pane* p) { return tree_of_window(p ? p->win : 0); }

AppWindow* App::window_of(u32 id) {
    if (id == 0) return nullptr;
    for (const std::unique_ptr<AppWindow>& w : windows_)
        if (w->id == id) return w.get();
    return nullptr;
}

App::WindowScope::WindowScope(App& app, int win) : a(app) {
    if (win < 0 || a.windows_.empty() || a.scoped_) return;  // (nothing to put aside; or a scope already on)
    AppWindow* w = a.window_of(static_cast<u32>(win));
    if (win != 0 && (!w || !w->split)) return;
    const u32 id = static_cast<u32>(win);
    // The window's own splits stay, the rest are put aside.
    for (size_t i = 0; i < a.panes_.size(); ++i)
        if (a.panes_[i]->win != id) aside.emplace_back(i, std::move(a.panes_[i]));
    std::erase_if(a.panes_, [](const std::unique_ptr<Pane>& p) { return !p; });
    if (a.panes_.empty()) {  // (a window with no splits: nothing to scope to)
        for (auto& [i, p] : aside) a.panes_.insert(a.panes_.begin() + static_cast<std::ptrdiff_t>(std::min(i, a.panes_.size())), std::move(p));
        aside.clear();
        return;
    }
    on = true;
    a.scoped_ = true;
    a.scope_ = this;
    was_on = a.win_on_;
    a.win_on_ = id;
    px_w = a.px_w_, px_h = a.px_h_;
    density = a.density_;
    if (w) {
        if (w->px_w > 0) a.px_w_ = w->px_w, a.px_h_ = w->px_h;
        a.density_ = w->density;
        // (On a display of another scale: its own font and scale while it
        // is laid out or handled, the first window's put aside.)
        if (w->font && w->scale > 0) {
            std::swap(a.font_, w->font);
            std::swap(a.scale_, w->scale);
            swapped = true;
        }
    }
    // The keyboard is in another window's split: this one's last focused
    // split stands in for it.
    if (a.pane_ && a.pane_->win != id) {
        a.keys_ = a.pane_;
        Pane* last = nullptr;
        for (const std::unique_ptr<Pane>& p : a.panes_)
            if (p->doc && !p->floating && (!last || p->focused_ns > last->focused_ns)) last = p.get();
        a.pane_ = last ? last : a.panes_.front().get();
    }
}

void App::WindowScope::end() {
    if (!on) return;
    on = false;
    if (swapped) {  // (the first window's font and scale back)
        if (AppWindow* w = a.window_of(a.win_on_)) {
            std::swap(a.font_, w->font);
            std::swap(a.scale_, w->scale);
        }
        swapped = false;
    }
    if (AppWindow* w = a.window_of(a.win_on_); w && a.win_on_) w->px_w = a.px_w_, w->px_h = a.px_h_;
    if (a.keys_) {  // (the keyboard stayed where it was)
        a.pane_ = a.keys_;
        a.keys_ = nullptr;
    }
    for (auto& [i, p] : aside) a.panes_.insert(a.panes_.begin() + static_cast<std::ptrdiff_t>(std::min(i, a.panes_.size())), std::move(p));
    a.win_on_ = was_on;
    a.px_w_ = px_w, a.px_h_ = px_h;
    a.density_ = density;
    a.scoped_ = false;
    a.scope_ = nullptr;
}

// An event's window: the one it happened in (the mouse's, a window's own),
// the keyboard's for keys and typing, none (-1) for the rest. A script's
// events (off a display) are for the window it has chosen.
int App::event_window(const SDL_Event& e) const {
    if (windows_.empty()) return -1;
    SDL_WindowID id = 0;
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_TEXT_EDITING: return pane_ ? static_cast<int>(pane_->win) : 0;
        case SDL_EVENT_MOUSE_MOTION: id = e.motion.windowID; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: id = e.button.windowID; break;
        case SDL_EVENT_MOUSE_WHEEL: id = e.wheel.windowID; break;
        case SDL_EVENT_DROP_FILE:
        case SDL_EVENT_DROP_TEXT:
        case SDL_EVENT_DROP_COMPLETE: id = e.drop.windowID; break;
        case SDL_EVENT_PINCH_UPDATE: return pane_ ? static_cast<int>(pane_->win) : 0;
        default:
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) {
                id = e.window.windowID;
                break;
            }
            return -1;
    }
    if (!win_) return static_cast<int>(drive_window_);  // (a script's)
    for (const std::unique_ptr<AppWindow>& w : windows_)
        if (w->sdl && SDL_GetWindowID(w->sdl) == id) return static_cast<int>(w->id);
    return 0;
}

bool App::window_event(const SDL_Event& e) {
    if (windows_.empty() || e.type < SDL_EVENT_WINDOW_FIRST || e.type > SDL_EVENT_WINDOW_LAST) return false;
    const int win = event_window(e);
    // The split last focused in a window, for the keyboard as the window comes to the front.
    auto last_in = [&](u32 id) {
        Pane* last = nullptr;
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->win == id && p->doc && !p->floating && (!last || p->focused_ns > last->focused_ns)) last = p.get();
        return last;
    };
    if (win <= 0) {  // the first window
        if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED && pane_ && pane_->win != 0)
            if (Pane* p = last_in(0)) focus_pane(p);  // (the profiles then: App::handle)
        if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {  // (with a window more, closing the first sends no SDL_EVENT_QUIT)
            request_quit();
            return true;
        }
        return false;
    }
    AppWindow* w = window_of(static_cast<u32>(win));
    if (!w) return true;
    switch (e.type) {
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: windows_closing_.push_back(w->id); break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            front_ = true;
            if (pane_ && pane_->win != w->id)
                if (Pane* p = last_in(w->id)) focus_pane(p);
            profiles_check();  // (this window may be on another display: appprofiles.cpp)
            break;
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED: profiles_check(); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            desktop().ime_clear();
            drag_cancel();
            text_press_ = false;
            autosave_blur();
            break;
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:  // (its font made again at its new scale as it is next drawn: window_font)
            if (w->sdl) w->density = std::max(1.0f, SDL_GetWindowPixelDensity(w->sdl));
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
            WindowScope s(*this, win);
            hover_update(-1, -1);
            lsp().lsp_mouse_away(-1, -1);
            break;
        }
        default: break;
    }
    w->dirty = true;
    dirty_ = true;
    return true;
}

// The tab in front, in a window of its own: as big as the first was made,
// a little down and to the right of it.
void App::window_new() {
    if (!pane_ || !pane_->doc) return;
    window_tear(pane_->id, pane_->doc->id, false, false, 0, 0);
}

// A tab (`doc` of pane `pane`; all its tabs: `group`) in a window of its
// own; `placed`: with its top left near the screen's point x, y (where a
// tab dragged out of its window was let go), else beside the first window.
// Let go over another of blit's windows: into that window's split there.
// (Wayland does not say where a window or the pointer is on the screen, only
// which window the pointer is in once the button is up: waited for, the
// first motion in another of them, window_landed.)
void App::window_tear(u64 pane, u64 doc, bool group, bool placed, int x, int y) {
    if (scoped_) {  // (from a key or a click: once it has been taken)
        windows_later_.push_back({pane, doc, group, placed, x, y});
        return;
    }
    Pane* from = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == pane) from = p.get();
    if (!from || !from->doc) return;
    size_t index = from->docs.size();
    for (size_t i = 0; i < from->docs.size(); ++i)
        if (from->docs[i]->id == doc) index = i;
    if (!group && index >= from->docs.size()) return;
    // Let go over another window of blit's: into its split under the point.
    if (placed && pointer_late_ && !windows_.empty()) {
        landing_ = WindowAsk{pane, doc, group, placed, x, y};
        landing_due_ns_ = now_ns() + kLandingNs;
        return;
    }
    if (placed && win_) {
        auto into = [&](SDL_Window* sw, u32 id) -> bool {
            int wx = 0, wy = 0, ww = 0, wh = 0;
            if (!sw || id == from->win || !SDL_GetWindowPosition(sw, &wx, &wy) || !SDL_GetWindowSize(sw, &ww, &wh)) return false;
            if (x < wx || y < wy || x >= wx + ww || y >= wy + wh) return false;
            const float dens = std::max(1.0f, SDL_GetWindowPixelDensity(sw));
            return window_take(from, index, group, id, static_cast<int>((x - wx) * dens), static_cast<int>((y - wy) * dens));
        };
        if (into(win_, 0)) return;
        for (size_t i = 0; i < windows_.size(); ++i)
            if (into(windows_[i]->sdl, windows_[i]->id)) return;
    }
    window_fresh(from, index, group, placed, x, y);
}

// A tab of `from` (all its tabs: `group`) into window `id`: into its split
// under the point px, py of that window, else the one last focused there.
bool App::window_take(Pane* from, size_t index, bool group, u32 id, int px, int py) {
    Pane *to = nullptr, *last = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (p->win != id || !p->doc || p->floating) continue;
        if (px >= p->x0 && px < p->x1 && py >= p->y0 && py < p->y1) to = p.get();
        if (!last || p->focused_ns > last->focused_ns) last = p.get();
    }
    if (!to) to = last;
    if (!to) return false;
    const u64 to_id = to->id;
    if (group) {
        for (size_t n = from->docs.size(); n > 0; --n) move_doc(from, 0, to, to->docs.size());  // (the last lets go of it)
    } else {
        move_doc(from, index, to, to->docs.size());
    }
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == to_id) focus_pane(p.get());
    const AppWindow* const w = window_of(id);
    if (SDL_Window* const sw = w ? w->sdl : win_) SDL_RaiseWindow(sw);
    dirty_ = true;
    return true;
}

// A tab let go outside its window, on a desktop that says where only with
// the pointer's next motion: `e` is one, in another of blit's windows, or
// the time for one is up (null) and the tab gets a window of its own.
void App::window_landed(const SDL_Event* e) {
    if (!landing_ || scoped_) return;
    Pane* from = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == landing_->pane) from = p.get();
    size_t index = 0;
    while (from && index < from->docs.size() && from->docs[index]->id != landing_->doc) ++index;
    if (!from || !from->doc || (!landing_->group && index >= from->docs.size())) return landing_.reset();  // (closed meanwhile)
    if (e) {
        const int win = event_window(*e);
        if (win < 0 || static_cast<u32>(win) == from->win) return;
        const AppWindow* const w = window_of(static_cast<u32>(win));
        const float dens = w ? w->density : density_;
        const WindowAsk ask = *std::exchange(landing_, std::nullopt);
        if (window_take(from, index, ask.group, static_cast<u32>(win), static_cast<int>(e->motion.x * dens), static_cast<int>(e->motion.y * dens))) return;
        return window_fresh(from, index, ask.group, true, ask.x, ask.y);
    }
    if (now_ns() < landing_due_ns_) return;
    const WindowAsk ask = *std::exchange(landing_, std::nullopt);
    window_fresh(from, index, ask.group, true, ask.x, ask.y);
}

int App::landing_wait_ms() const {
    if (!landing_) return -1;
    const u64 now = now_ns();
    return now >= landing_due_ns_ ? 0 : static_cast<int>((landing_due_ns_ - now) / 1'000'000 + 1);
}

// A tab of `from` (all its tabs: `group`) in a new window (window_tear).
void App::window_fresh(Pane* from, size_t index, bool group, bool placed, int x, int y) {
    const bool whole = group || from->docs.size() == 1;
    if (from->win == 0 && whole && split_ && split_->pane == from)
        return notify("The first window keeps at least one tab: open another file first", 1);
    if (whole && from->win && tree_of(from) && tree_of(from)->pane == from && !group && from->docs.size() == 1 && placed) {
        // Another window's only tab: the window itself is what moved.
        if (AppWindow* w = window_of(from->win); w && w->sdl) SDL_SetWindowPosition(w->sdl, x - pt(60), y - pt(12));
        return;
    }
    if (panes_.size() >= kMaxViews) return notify("No room for another split in any window", 1);
    auto w = std::make_unique<AppWindow>();
    w->id = next_window_++;
    if (win_) {
        int ww = cfg_.window_width, wh = cfg_.window_height;
        SDL_Window* const like = from->win ? window_of(from->win)->sdl : win_;
        SDL_GetWindowSize(like ? like : win_, &ww, &wh);
        if (placed) ww = std::max(ww * 2 / 3, 480), wh = std::max(wh * 2 / 3, 360);  // (torn off: a smaller window than the one it came from)
        const Doc& d = group ? *from->doc : *from->docs[index];
        w->sdl = window_make(d.title.empty() ? "blit" : d.title.c_str(), ww, wh);
        if (!w->sdl) return notify(std::string("Cannot make a window: ") + SDL_GetError(), 2);
        int wx = 0, wy = 0;
        if (placed) SDL_SetWindowPosition(w->sdl, x - pt(60), y - pt(12));  // (its tab bar under the pointer, about)
        else if (SDL_GetWindowPosition(win_, &wx, &wy)) SDL_SetWindowPosition(w->sdl, wx + pt(40), wy + pt(40));
        std::string err;
        w->gpu = gpu_->add_window(w->sdl, &err);
        if (!w->gpu) {
            SDL_DestroyWindow(w->sdl);
            return notify("Cannot draw in another window: " + err, 2);
        }
        w->density = std::max(1.0f, SDL_GetWindowPixelDensity(w->sdl));
        SDL_GetWindowSizeInPixels(w->sdl, &w->px_w, &w->px_h);
        SDL_StartTextInput(w->sdl);
    } else {
        w->px_w = px_w_, w->px_h = px_h_;
        w->density = density_;
    }
    Pane* fresh = add_pane();
    fresh->win = w->id;
    w->split = std::make_unique<SplitNode>();
    w->split->pane = fresh;
    windows_.push_back(std::move(w));
    if (group) {
        const u64 front = from->doc ? from->doc->id : 0;
        for (size_t n = from->docs.size(); n > 0; --n) move_doc(from, 0, fresh, fresh->docs.size());  // (the last lets go of it)
        for (size_t i = 0; i < fresh->docs.size(); ++i)
            if (fresh->docs[i]->id == front) {
                Pane* const keep = pane_;
                pane_ = fresh;
                tab_show(i);
                pane_ = keep;
            }
    } else {
        move_doc(from, index, fresh, 0);
    }
    focus_pane(fresh);
    dirty_ = true;
}

// The tab in front, back in the first window: in its split last focused.
void App::window_tab_home() {
    if (scoped_) {
        windows_later_.push_back({0, 0, false, false, 0, 0, true});
        return;
    }
    Pane* const from = pane_;
    if (!from || !from->doc) return;
    if (from->win == 0) return notify("The tab is in the first window already", 1);
    Pane* home = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->win == 0 && p->doc && !p->floating && p.get() != dock_pane() && (!home || p->focused_ns > home->focused_ns)) home = p.get();
    if (!home)
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->win == 0 && p->doc && !p->floating) home = p.get();
    if (!home) return;
    move_doc(from, from->tab, home, home->docs.size());
    focus_pane(home);
    if (win_) SDL_RaiseWindow(win_);
    dirty_ = true;
}

// A window's tabs, each to the first window's split last focused (in
// their order), then the window.
void App::window_close(u32 id) {
    AppWindow* w = window_of(id);
    if (!w) return;
    if (w->split) {
        for (size_t tries = panes_.size(); tries-- > 0;) {  // (a peek's box over one of its splits: shut)
            Pane* peek = nullptr;
            for (const std::unique_ptr<Pane>& p : panes_)
                if (p->win == id && p->floating) peek = p.get();
            if (!peek) break;
            if (peek == drawer_pane()) drawer_close();  // (its terminals go on, hidden)
            else remove_pane(peek);
        }
        Pane* home = nullptr;
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->win == 0 && p->doc && !p->floating && p.get() != dock_pane() && (!home || p->focused_ns > home->focused_ns)) home = p.get();
        if (home) {
            for (size_t tries = panes_.size(); tries-- > 0 && window_of(id) && window_of(id)->split;) {
                Pane* from = nullptr;
                for (const std::unique_ptr<Pane>& p : panes_)
                    if (p->win == id && !p->floating) from = p.get();
                if (!from) break;
                if (pane_ == from) focus_pane(home);
                while (!from->docs.empty()) {
                    const bool last = from->docs.size() == 1;
                    move_doc(from, 0, home, home->docs.size());  // (the last lets go of it, and of the tree)
                    if (last) break;
                }
            }
        }
    }
    if (!window_of(id)) return;
    for (const std::unique_ptr<Pane>& p : panes_)  // (whatever is left of it: there was nowhere to put it)
        if (p->win == id) p->win = 0;
    // Out of windows_ before it is destroyed: SDL_DestroyWindow sends
    // events, and blit draws a frame as they come (event_watch), which
    // must not find it to close it again, nor draw into it.
    std::unique_ptr<AppWindow> gone;
    for (std::unique_ptr<AppWindow>& x : windows_)
        if (x->id == id) gone = std::move(x);
    std::erase_if(windows_, [](const std::unique_ptr<AppWindow>& x) { return !x; });
    if (drive_window_ == id) drive_window_ = 0;
    if (gone->font) {  // (its font, a page of the atlas: out of it before it goes)
        if (!zoom_sync(false)) zoom_sync(true);
        gone->font.reset();
        zoom_fit();  // (its zoomed splits, at the first window's scale now)
    }
    if (gone->sdl) {
        gpu_->drop_window(gone->gpu);
        SDL_DestroyWindow(gone->sdl);
    }
    if (pane_ && pane_->win == 0 && win_) SDL_RaiseWindow(win_);
    dirty_ = true;
}

// Every other window closed, its tabs in the first window, now (a
// session or a layout about to arrange the splits anew): the scope of the
// event being handled ends first, so that every split is in panes_.
void App::windows_fold() {
    if (windows_.empty()) return;
    if (scope_) scope_->end();
    while (!windows_.empty()) window_close(windows_.back()->id);
}

// Between events: the moves asked for from a key, the windows asked to
// close, and those left with no splits.
void App::windows_tick() {
    if (scoped_ || windows_ticking_) return;
    windows_ticking_ = true;
    std::vector<WindowAsk> later;
    later.swap(windows_later_);
    for (const WindowAsk& ask : later) {
        if (!ask.tool.empty()) tool_docked(ask.tool);
        else if (ask.terminal) {  // (the drawer's terminal, on show in another window: the keyboard to it)
            if (Pane* const dock = dock_pane()) {
                focus_pane(dock);
                SDL_Window* const w = dock->win ? window_of(dock->win) ? window_of(dock->win)->sdl : nullptr : win_;
                if (w) SDL_RaiseWindow(w);
            }
        }
        else if (ask.home) window_tab_home();
        else window_tear(ask.pane, ask.doc, ask.group, ask.placed, ask.x, ask.y);
    }
    window_landed(nullptr);
    std::vector<u32> closing;
    closing.swap(windows_closing_);
    for (const u32 id : closing) window_close(id);
    std::vector<u32> empty;
    for (const std::unique_ptr<AppWindow>& w : windows_)
        if (!w->split) empty.push_back(w->id);
    for (const u32 id : empty)
        if (AppWindow* w = window_of(id); w && !w->split) window_close(id);
    windows_ticking_ = false;
}

// The windows besides the first, each drawn (off a display, only the one a
// script has chosen, by frame()).
// Its own font: the first window's family, styles and size, at its
// display's scale, where that is not the first window's; kept as a page of
// the glyph atlas (zoom_sync). Null: it draws with the first window's.
Font* App::window_font(AppWindow& w) {
    if (w.sdl && !opt_.scale) {
        const float s = SDL_GetWindowDisplayScale(w.sdl);
        if (s > 0) w.scale = s;
    }
    if (opt_.scale || w.scale <= 0 || w.scale == scale_) {
        if (w.font) {
            w.font.reset();
            zoom_sync(false);
            zoom_fit();  // (its zoomed splits at the first window's scale now)
        }
        return nullptr;
    }
    const float px = pt_ * w.scale;
    if (w.font && w.font->px() == px) return w.font.get();
    if (w.no_font_px == px) return nullptr;  // (tried at this size already, and it could not be had)
    FontSpec s = font_spec(w.scale);
    s.px = px;
    s.colour = false;  // (colour glyphs are the atlas font's: the first window's)
    s.styles = 0;
    for (u32 st = 1; st < Font::kStyles; ++st)
        if (font_->has_style(st)) s.styles |= 1u << st;
    auto f = std::make_unique<Font>();
    std::string err;
    f->set_gamma(text_gamma_);
    if (!f->init(s, &err)) {
        std::fprintf(stderr, "blit: a window on a display of scale %g draws at the first window's: %s\n", static_cast<double>(w.scale), err.c_str());
        w.font.reset();  // (one of another size is not for this display)
        w.no_font_px = px;
        zoom_sync(false);
        return nullptr;
    }
    w.font = std::move(f);
    if (!zoom_sync(false)) {  // (no room in the atlas for its page: drawn at the first window's)
        w.font.reset();
        w.no_font_px = px;
        zoom_sync(false);
        return nullptr;
    }
    w.no_font_px = 0;
    w.dirty = true;
    zoom_fit();  // (its zoomed splits at its scale)
    return w.font.get();
}

void App::windows_touch() {
    for (const std::unique_ptr<AppWindow>& w : windows_) w->dirty = true;
}

// Each other window, drawn when something it shows has changed: an event
// in it, news any window may show (windows_touch), the keyboard in it, or
// its splits' files, text, cursors, places or the theme changed since.
// (Not on every frame of the first window: a key typed there would cost
// every window a whole frame.)
void App::windows_draw() {
    for (size_t i = 0; i < windows_.size(); ++i) {
        AppWindow& w = *windows_[i];
        if (!w.sdl || !w.split) continue;
        if (SDL_GetWindowFlags(w.sdl) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) {
            w.dirty = true;  // (not drawn while it cannot be seen: drawn as it can be again)
            continue;
        }
        window_font(w);  // (before the frame: the atlas may be made again)
        u64 key = kFnvStart;
        auto mix = [&](u64 v) { key = fnv1a_step(key, v); };
        mix(theme_gen_);
        mix(font_->generation());
        mix(static_cast<u64>(animating_));
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->win != w.id) continue;
            mix(reinterpret_cast<uintptr_t>(p->doc));
            mix(p->tab);
            mix(p->docs.size());
            mix(static_cast<u64>(p->x0) << 32 ^ static_cast<u32>(p->y0));
            mix(static_cast<u64>(p->x1) << 32 ^ static_cast<u32>(p->y1));
            mix(std::bit_cast<u64>(p->scroll_x));
            mix(std::bit_cast<u64>(p->scroll_y));
            if (p->doc) mix(p->doc->ed.revision()), mix(p->doc->ed.cursor()), mix(p->doc->ed.modified());
            if (p->doc && p->doc->tool) mix(tool_gen(*p));  // (a side panel tab's: what it shows)
        }
        const bool keyboard = pane_ && (pane_->win == w.id || (keys_ && keys_->win == w.id));
        if (!w.dirty && !keyboard && key == w.key) continue;
        if (!gpu_->use_window(w.gpu)) continue;
        WindowScope s(*this, static_cast<int>(w.id));
        if (!s.on) continue;
        FrameStats st;
#if BLIT_DEV
        ui_inspect_frame();
#endif
        const Renderer::Result r = gpu_->draw(*font_, [this](int pw, int ph, FrameDesc& fd) { layout(pw, ph, fd); }, &st);
#if BLIT_DEV
        ui_inspect_drawn();
#endif
        if (r == Renderer::kLost) {
            window_lost_ = true;  // (frame() makes the device again)
            break;
        }
        if (r == Renderer::kDrawn) w.dirty = false, w.key = key;
        // Its title: its own file in front (the first window's is its own, update_title).
        if (pane_ && pane_->doc && pane_->win == w.id) {
            std::string title = window_title_of(*pane_);
            if (title != w.title) SDL_SetWindowTitle(w.sdl, title.c_str()), w.title = std::move(title);
        }
    }
    gpu_->use_window(0);
}

std::string App::window_title_of(const Pane& p) {
    const Doc& d = *p.doc;
    const std::string& shown = d.title.empty() ? d.ed.path : d.title;
    const size_t cut = shown.find_last_of("/\\");
    const std::string name = shown.empty() ? std::string("untitled") : shown.substr(cut == std::string::npos ? 0 : cut + 1);
#if defined(__APPLE__)
    const bool dot = false;  // (a Mac shows unsaved changes in the close button)
#else
    const bool dot = d.ed.modified();
#endif
    return (dot ? "\xE2\x97\x8F " : "") + name + " \xE2\x80\x94 " + (opt_.notes ? "Notes" : "blit");
}

// The tests': each window (the first is 0), its splits and their tabs, the
// one in front marked; ">" before the window with the keyboard.
std::string App::window_dump() {
    std::string out;
    auto one = [&](u32 id, const char* name) {
        if (!out.empty()) out += " | ";
        out += (pane_ && pane_->win == id ? ">" : "") + std::string(name) + ":";
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->win != id || p->floating) continue;
            out += " [";
            for (size_t i = 0; i < p->docs.size(); ++i) {
                const Doc& d = *p->docs[i];
                std::string t = !d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1);
                out += (i ? " " : "") + (p->doc == &d ? "*" + t : t);
            }
            out += "]";
        }
    };
    one(0, "0");
    for (size_t i = 0; i < windows_.size(); ++i) one(windows_[i]->id, std::to_string(i + 1).c_str());
    return out;
}

BLIT_COMMANDS(Windows, 620) {
    // Windows (appwindows.cpp).
    cmds.own("Move the tab to a new window", {}, [this] { window_new(); });
    cmds.own("Move the tab to the first window", {}, [this] { window_tab_home(); });
}

}  // namespace blit
