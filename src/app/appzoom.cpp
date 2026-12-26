// A split's own text size: a split zoomed in or out draws its text, its
// line numbers and what is laid over its text in a font of that size, its
// cells that font's. Each size in use has a font of its own, with a page of
// the renderer's glyph atlas (render.hpp, Renderer::set_pages); a size no
// split has any more is kept a while, for a split zoomed back to it, then
// let go. The window's chrome (tab bars, the side panel, the status bar)
// keeps the window's size.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app.hpp"
#include "appcommands.hpp"
#include "scripthooks.hpp"
#include "render.hpp"
#include "tabbar.hpp"

namespace blit {

namespace {

constexpr int kZoomMost = 48;  // points either way of the window's size (the size itself stays within 6 to 96)
constexpr u64 kKeepNs = 30'000'000'000ull;  // a size no split has, kept this long
constexpr size_t kKept = 4;  // sizes kept at most, those in use among them
constexpr u32 kSlots = 2048;  // a zoomed size's slots in the atlas: a screen of text, its marks and some more

}  // namespace

float App::pane_pt(const Pane& p) const { return std::clamp(pt_ + static_cast<float>(p.zoom), 6.0f, 96.0f); }

// While a window on a display of another scale is laid out or handled its
// font and scale are font_ and scale_, the first window's put aside in its
// AppWindow (WindowScope).
float App::pane_scale(const Pane& p) {
    const AppWindow* const on = scoped_ && scope_ && scope_->swapped ? window_of(win_on_) : nullptr;
    if (on && p.win == win_on_) return scale_;
    if (const AppWindow* w = window_of(p.win); w && w != on && w->font && w->scale > 0) return w->scale;
    return on ? on->scale : scale_;
}

std::vector<Pane*> App::all_panes() {
    std::vector<Pane*> out;
    for (const std::unique_ptr<Pane>& p : panes_) out.push_back(p.get());
    if (scoped_ && scope_)
        for (const auto& [i, p] : scope_->aside) out.push_back(p.get());
    return out;
}

// The font of a size at a display scale: one kept, or made (the window's
// family, style and features, the italic and bold faces it has ready, and
// no colour glyphs: those are the window's font's alone).
Font* App::zoom_font(float pt, float scale, std::string* err) {
    const float px = pt * scale;
    for (ZoomFont& z : zoom_fonts_)
        if (z.px == px) {
            z.used_ns = now_ns();
            return z.font.get();
        }
    FontSpec s = font_spec(scale);
    s.px = px;
    s.max_slots = kSlots;
    s.colour = false;
    s.styles = 0;
    for (u32 st = 1; st < Font::kStyles; ++st)
        if (font_->has_style(st)) s.styles |= 1u << st;
    auto f = std::make_unique<Font>();
    f->set_gamma(text_gamma_);
    if (!f->init(s, err)) return nullptr;
    zoom_fonts_.push_back({px, std::move(f), now_ns()});
    return zoom_fonts_.back().font.get();
}

// The sizes splits have, and those used lately (the newest first, up to
// kKept in all), each a page of the atlas. A font let go goes only once
// the renderer has no page of it. (Every window's splits: those a
// WindowScope has put aside too, whose fonts are in use as much.)
bool App::zoom_sync(bool tight) {
    const u64 now = now_ns();
    const std::vector<Pane*> panes = all_panes();
    auto in_use = [&](const Font* f) { return std::ranges::any_of(panes, [&](const Pane* p) { return p->font == f; }); };
    for (ZoomFont& z : zoom_fonts_)
        if (in_use(z.font.get())) z.used_ns = now;
    std::ranges::stable_sort(zoom_fonts_, [](const ZoomFont& a, const ZoomFont& b) { return a.used_ns > b.used_ns; });
    std::vector<Font*> keep;
    // (A window's on a display of another scale: window_font. While one is
    // laid out or handled its font is font_, the first window's put aside
    // in its place: the atlas's own, which is no page.)
    keep.push_back(font_.get());
    for (const std::unique_ptr<AppWindow>& w : windows_)
        if (w->font) keep.push_back(w->font.get());
    size_t kept = 0;
    for (const ZoomFont& z : zoom_fonts_) {
        const bool used = in_use(z.font.get());
        if (used || (!tight && kept < kKept && now - z.used_ns < kKeepNs)) {
            keep.push_back(z.font.get());
            ++kept;
        }
    }
    std::string err;
    if (!gpu_->set_pages(keep, &err)) return false;
    std::erase_if(zoom_fonts_, [&](const ZoomFont& z) { return std::ranges::find(keep, z.font.get()) == keep.end(); });
    return true;
}

// Before a frame (never during one: the atlas may be made again): a size
// left unused long enough is let go.
void App::zoom_tick() {
    if (zoom_fonts_.empty()) return;
    zoom_fit();
    const u64 now = now_ns();
    if (now - zoom_tick_ns_ < 1'000'000'000ull) return;
    zoom_tick_ns_ = now;
    zoom_sync(false);
}

// A zoomed split whose font is not at its window's scale (the window moved
// to a display of another scale, or the split's tab to another window)
// gets one that is, its view kept on its text; with no room for it in the
// atlas, the window's size.
void App::zoom_fit() {
    std::vector<Pane*> fitted;
    for (Pane* p : all_panes()) {
        if (!p->font) continue;
        const float pt = pane_pt(*p), scale = pane_scale(*p);
        if (p->font->px() == pt * scale) continue;
        const int cw = p->font->cell_w(), ch = p->font->cell_h();
        std::string err;
        Font* const f = zoom_font(pt, scale, &err);
        if (!f) p->zoom = 0;  // (as zoom_refont: the window's size)
        p->font = f;
        rescale_pane(*p, cw, ch);
        fitted.push_back(p);
    }
    if (fitted.empty()) return;
    if (!zoom_sync(false) && !zoom_sync(true)) {
        // (Those given a new font above: each is at its scale now, and has no page.)
        for (Pane* p : fitted) {
            if (!p->font) continue;
            const int cw = p->font->cell_w(), ch = p->font->cell_h();
            p->zoom = 0, p->font = nullptr;
            rescale_pane(*p, cw, ch);
        }
        zoom_sync(true);
        notify("No room in the glyph atlas for a split's text size at this display's scale: it has the window's", 1);
    }
    windows_touch();
    dirty_ = true;
}

// Scroll positions are in pixels of a split's cells: when its cells change
// size, it keeps its place in the text (the rows stay whole).
void App::rescale_pane(Pane& p, int old_cw, int old_ch) {
    if (old_cw <= 0 || old_ch <= 0) return;
    const Font& f = pane_font(p);
    const double kx = static_cast<double>(f.cell_w()) / old_cw;
    const int ch = f.cell_h();
    p.scroll_y = p.target_y = std::floor(p.scroll_y / old_ch) * ch;
    p.scroll_x *= kx;
    p.target_x *= kx;
    for (auto& [id, at] : p.places) {
        at.scroll_y = std::floor(at.scroll_y / old_ch) * ch;
        at.scroll_x *= kx;
    }
    p.cache_rev = ~0ull;
    if (p.bar) p.bar->g_font = ~0u;  // (its line numbers made again, in its rows)
}

bool App::pane_zoom(Pane& p, int zoom) {
    if (p.floating) return false;  // (a peek's box keeps its host's size)
    zoom = std::clamp(zoom, -kZoomMost, kZoomMost);
    const Font& was = pane_font(p);
    const int old_cw = was.cell_w(), old_ch = was.cell_h();
    const int old_zoom = p.zoom;
    Font* const old_font = p.font;
    p.zoom = zoom;
    Font* f = nullptr;
    if (zoom != 0 && pane_pt(p) != pt_) {
        std::string err;
        if (!(f = zoom_font(pane_pt(p), pane_scale(p), &err))) {
            p.zoom = old_zoom;
            notify("Cannot make the text that size: " + err, 1);
            return false;
        }
    }
    p.font = f;
    if (!zoom_sync(false) && !zoom_sync(true)) {
        p.zoom = old_zoom;
        p.font = old_font;
        zoom_sync(true);
        notify("No room in the glyph atlas for another text size: zoom another split back first", 1);
        return false;
    }
    rescale_pane(p, old_cw, old_ch);
    if (&p == pane_ && p.doc && !restoring_) scroll_to_cursor();
    dirty_ = true;
    return true;
}

void App::pane_zoom_step(int d) {
    if (pane_) pane_zoom(*pane_, d == 0 ? 0 : pane_->zoom + d);  // (the split with the keyboard: the terminals' too)
}

std::vector<std::tuple<Pane*, int, int>> App::zoom_cells() {
    std::vector<std::tuple<Pane*, int, int>> out;
    if (!font_) return out;
    for (Pane* p : all_panes())
        if (p->zoom) out.emplace_back(p, pane_font(*p).cell_w(), pane_font(*p).cell_h());
    return out;
}

// The window's font changed (its size, its family, the display's scale):
// each zoomed split's font made again from it, the same points more or
// fewer, at its own window's scale, and its view kept on its text. (The
// renderer let go of the old pages with the window's old font.) Every
// window's splits, those a WindowScope has put aside too.
void App::zoom_refont(const std::vector<std::tuple<Pane*, int, int>>& was) {
    if (zoom_fonts_.empty() && was.empty()) return;
    std::vector<ZoomFont> old = std::move(zoom_fonts_);
    zoom_fonts_.clear();
    const std::vector<Pane*> panes = all_panes();
    for (Pane* p : panes) {
        p->font = nullptr;
        std::string err;
        if (p->zoom && pane_pt(*p) != pt_ && !(p->font = zoom_font(pane_pt(*p), pane_scale(*p), &err))) p->zoom = 0;
    }
    if (!zoom_sync(true)) {  // (no room for them all now: the window's size for each)
        for (Pane* p : panes) p->zoom = 0, p->font = nullptr;
        zoom_fonts_.clear();
        notify("No room in the glyph atlas for the splits' text sizes: each has the window's again", 1);
    }
    for (const auto& [p, cw, ch] : was) rescale_pane(*p, cw, ch);
}

// For the tests: each split's zoom, its size in points and its cell, and
// the sizes kept.
std::string App::zoom_dump() const {
    std::string out = "zoom";
    for (const std::unique_ptr<Pane>& p : panes_) {
        char one[96];
        const Font& f = pane_font(*p);
        std::snprintf(one, sizeof one, " %s%+d=%gpt/%dx%d", p.get() == pane_ ? "*" : "", p->zoom, static_cast<double>(p->font ? pane_pt(*p) : pt_), f.cell_w(), f.cell_h());
        out += one;
    }
    out += " fonts " + std::to_string(zoom_fonts_.size());
    return out;
}

BLIT_COMMANDS(Zoom, 510) {
    cmds.sent("Make the text bigger", {key(SDLK_EQUALS, kP)});
    cmds.sent("Make the text smaller", {key(SDLK_MINUS, kP)});
    cmds.sent("Reset text size", {key(SDLK_0, kP)});
    // The interface's size (the bars, panels, menus and messages), the text
    // as it is: look.ui_scale, kept for this run (init.lua keeps it).
    auto ui_size = [this](float to) {
        to = std::clamp(std::round(to * 20) / 20, 0.75f, 2.5f);
        char num[16];
        std::snprintf(num, sizeof num, "%g", static_cast<double>(to));
        if (const std::string wrong = script_set("look.ui_scale", num, "command"); !wrong.empty()) return notify(wrong, kError);
        notify("The interface at " + std::to_string(static_cast<int>(std::lround(to * 100))) + "% (blit.opt.look.ui_scale = " + num + " in init.lua keeps it)");
        dirty_ = true;
    };
    cmds.own("Make the interface bigger", {}, [this, ui_size] { ui_size(cfg_.ui_scale + 0.1f); });
    cmds.own("Make the interface smaller", {}, [this, ui_size] { ui_size(cfg_.ui_scale - 0.1f); });
    cmds.own("Reset the interface size", {}, [ui_size] { ui_size(1); });
    // (One split's own text size, the window's keys with Option or Alt: appzoom.cpp.)
    cmds.own("Make this split's text bigger", {key(SDLK_EQUALS, kP | kA)}, [this] { pane_zoom_step(1); });
    cmds.own("Make this split's text smaller", {key(SDLK_MINUS, kP | kA)}, [this] { pane_zoom_step(-1); });
    cmds.own("Reset this split's text size", {key(SDLK_0, kP | kA)}, [this] { pane_zoom_step(0); });
}

}  // namespace blit
