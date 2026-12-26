// How things look and move: how round corners are and how far shadows
// reach (worked out from the [look] settings and the display's density),
// what the mouse is over, and the motion: popups that fade in, a cursor
// that glides, a scroll thumb that fades away when left alone.
#include <algorithm>
#include <cmath>

#include "app.hpp"
#include "look.hpp"
#include "tabbar.hpp"

namespace blit {

namespace {

constexpr double kFadeInS = 0.07;    // a popup, from nothing to all there
constexpr u64 kThumbRestNs = 1'200'000'000;  // the scroll thumb stays this long after the view last moved
constexpr double kThumbFadeS = 0.3;  // and then takes this long to go
constexpr double kJumpS = 0.6;       // the pulse on the line a jump lands on, all of it
constexpr float kJumpInk = 0.30f;    // how strong it is at first
constexpr u32 kBlankCell = 0;

}  // namespace

struct App::Fx {
    // The cursor on its way: where it is drawn and where it is going (x0 y0
    // x1 y1 in the text's own pixels: columns times the cell's width, lines
    // times its height, so that scrolling does not come into it), and in
    // which split's which document.
    double cur[4] = {0, 0, 0, 0}, to[4] = {0, 0, 0, 0};
    u64 cur_pane = 0, cur_doc = 0;
    bool cur_known = false;
    // Popups fading in, by kind: how far along each is (0 to 1), and
    // whether the frame being laid out shows one of that kind.
    float fade[kFxKinds] = {};
    bool shown[kFxKinds] = {};
    // Where the last jump landed, and how much is left of the pulse on its
    // line (1 as it lands, 0: gone).
    u64 jump_pane = 0, jump_doc = 0, jump_line = 0;
    u64 jumps = 0;  // (how many there have been: the tests')
    float jump_left = 0;
};

void App::fx_create() { fx_ = std::make_shared<Fx>(); }

// The sizes of things, in pixels. Everything rounded is sized from one
// setting, so that the corners of a menu, of the row lit in it and of a
// selection in the text stay in proportion.
Look App::look() const {
    Look l;
    // (The frame's own: corners of 3pt at most, as UiPaint's.)
    const float r = std::min(cfg_.look_rounding, studio_on() ? 3.0f : 1e9f) * scale_;
    const float ui = cfg_.ui_scale;  // (the interface's, not the text's: what is lit in that keeps its corners)
    const float cw = font_ ? static_cast<float>(font_->cell_w()) : 16, ch = font_ ? static_cast<float>(font_->cell_h()) : 31;
    // Spacing in points (look.hpp), here in pixels.
    l.edge = static_cast<int>(std::lround(kLookEdgePt * scale_ * ui));
    l.inset = static_cast<int>(std::lround(kLookInsetPt * scale_ * ui));
    l.gap = static_cast<int>(std::lround(kLookGapPt * scale_ * ui));
    l.pad_y = static_cast<int>(ch) / 4;
    l.hair = std::max(1, static_cast<int>(std::lround(scale_)));
    // A lit row's bar is rounded by the setting, and a box round it by that
    // and the inset: the two curves keep the same centre.
    l.pill = std::max(0.0f, std::min(std::round(r * ui), std::floor(ch / 2) - 1));
    l.box = l.pill > 0 ? l.pill + static_cast<float>(l.inset) : 0.0f;
    // (What is selected in the text is rounded cell by cell: no more than half a cell.)
    l.sel = std::min(std::round(r * 0.55f), std::floor(std::min(cw, ch) / 2) - 1);
    l.match = std::min(std::round(r * 0.4f), std::floor(std::min(cw, ch) / 2) - 1);
    l.cursor = std::round(r * 0.25f);
    l.shadow = cfg_.look_shadows ? std::round((studio_on() ? 8 : 22) * scale_ * ui) : 0;  // (the frame's: tight)
    return l;
}

TabLooks App::tab_looks() const {
    return {font_.get(), &theme_, &cfg_.theme(dark()), theme_gen_, scale_, density_, look(), cfg_.redact_secrets && !secrets_shown_};
}

// Something has begun to move: frames follow one another until it is there.
void App::fx_kick() {
    if (!fx_moving_) fx_fading_ = false;
    fx_moving_ = true;
}

// A box that floats over the rest (a menu, a completion list, hover text):
// round corners, a shadow under it, the row lit in it as a rounded bar, and
// it fades in, rising a little.
void App::fx_float(Popup& p, int kind) {
    const Look l = look();
    p.radius = l.box;
    p.pill = l.pill;
    if (l.pill > 0) {
        p.pill_dy = std::round(0.5f * scale_);
        p.pill_out = std::max(0.0f, static_cast<float>(p.pad_x - l.inset));  // (a lit row reaches to the inset from the box's edge)
    }
    p.shadow = l.shadow;
    p.shadow_dy = std::round(l.shadow * 0.3f);
    Fx& f = *fx_;
    if (!f.shown[kind] && f.fade[kind] <= 0) f.fade[kind] = 0.2f;  // (its first frame is not spent on nothing at all)
    f.shown[kind] = true;
    if (!fx_live_ || !animations_on()) return;
    const float t = std::min(f.fade[kind], 1.0f), eased = 1 - (1 - t) * (1 - t);
    p.opacity = eased;
    p.y += static_cast<int>(std::lround((1 - eased) * 4 * scale_));
    if (t < 1) fx_kick();
}

void App::fx_begin_layout() { std::fill(std::begin(fx_->shown), std::end(fx_->shown), false); }

void App::fx_end_layout() {
    for (int k = 0; k < kFxKinds; ++k)
        if (!fx_->shown[k]) fx_->fade[k] = 0;  // gone: the next one of its kind fades in afresh
}

// Where to draw the cursor this frame, given where it belongs (both in the
// text's own pixels). It glides there from where it was; it jumps when it
// has just come to another document, or would have further to go than the
// view is wide or high.
void App::fx_cursor(const double to[4], double out[4]) {
    Fx& f = *fx_;
    const bool same = f.cur_known && f.cur_pane == pane_->id && f.cur_doc == pane_->doc->id;
    const double far_x = pane_->x1 - pane_->text_x, far_y = pane_->y1 - pane_->text_y;
    std::copy(to, to + 4, f.to);
    if (!same || !fx_live_ || cfg_.look_cursor_glide_ms <= 0 || motion_reduced() || std::fabs(to[0] - f.cur[0]) > far_x || std::fabs(to[1] - f.cur[1]) > far_y) {
        std::copy(to, to + 4, f.cur);
    } else if (!std::equal(to, to + 4, f.cur)) {
        fx_kick();
    }
    f.cur_known = true;
    f.cur_pane = pane_->id;
    f.cur_doc = pane_->doc->id;
    std::copy(f.cur, f.cur + 4, out);
}

// A jump (a definition, a mark, a search's result, a file opened at a line)
// has put the cursor on a line of the split with the keyboard: a band of
// the accent over that line that fades away, for the eye to find it. None
// with animations off, or where less motion is asked for.
void App::jump_landed() {
    if (!cfg_.look_jump_pulse || !animations_on() || restoring_ || !pane_ || !pane_->doc || !fx_) return;
    const Doc& d = *pane_->doc;
    if (d.loading || !d.has_own_text()) return;
    Fx& f = *fx_;
    f.jump_pane = pane_->id, f.jump_doc = d.id;
    f.jump_line = d.ed.buf.line_of(std::min(d.ed.cursor(), d.ed.buf.size()));
    ++f.jumps;
    if (!fx_live_) return;  // (a scripted run: drawn as it ends, with nothing there)
    f.jump_left = 1;
    fx_kick();
    dirty_ = true;
}

void App::jump_pulse_layout(FrameDesc& fd) {
    Fx& f = *fx_;
    if (f.jump_left <= 0 || fd.popup_count >= std::size(fd.popups)) return;
    Pane* on = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == f.jump_pane && p->doc && p->doc->id == f.jump_doc && !put_away(*p)) on = p.get();
    if (!on) return;
    Pane* const keep = pane_;
    pane_ = on;
    const int ch = text_ch();
    const i64 y = on->text_y + static_cast<i64>(row_of_line(f.jump_line)) * ch - std::llround(on->scroll_y);
    const int x1 = on->x1 - minimap_px(*on);
    pane_ = keep;
    const int y0 = static_cast<int>(std::clamp<i64>(y, on->text_y, on->y1)), y1 = static_cast<int>(std::clamp<i64>(y + ch, on->text_y, on->y1));
    if (y1 <= y0 || x1 <= on->text_x) return;
    Popup& p = fd.popups[fd.popup_count++];
    p.x = on->text_x, p.y = y0, p.w = x1 - on->text_x, p.h = y1 - y0;
    p.cols = p.rows = 1;
    p.pad_x = p.w;  // (all margin, as a divider: a band of one colour)
    p.cells = &kBlankCell;
    p.border_px = 0;
    p.bg = theme_.palette[kInkAccent];
    p.opacity = kJumpInk * f.jump_left * (2 - f.jump_left);  // (strong while the eye comes to it, then gone)
}

// (The tests': how many jumps have had one, the last one's line, and how much of it is left, in tenths.)
std::string App::jump_pulse_dump() {
    const Fx& f = *fx_;
    if (!f.jumps) return "no pulse";
    std::string name;
    if (const Doc* d = find_doc(f.jump_doc)) name = d->ed.path.substr(d->ed.path.find_last_of('/') + 1);
    return "pulse " + std::to_string(f.jumps) + ": " + name + ":" + std::to_string(f.jump_line + 1) + (f.jump_left > 0 ? " " + std::to_string(static_cast<int>(std::ceil(f.jump_left * 10))) : std::string(" over")) + (fx_moving_ ? " moving" : "");
}

// Whether a split's scroll thumb shows, and how strongly: fully while the
// view moves or the mouse is by it, then fading away.
float App::fx_thumb(Pane& p, i64 sx, i64 sy) {
    if (!fx_live_ || !animations_on()) return 1;
    if (static_cast<double>(sx) != p.thumb_x || static_cast<double>(sy) != p.thumb_y || dragging_thumb_) {
        p.thumb_x = static_cast<double>(sx);
        p.thumb_y = static_cast<double>(sy);
        p.thumb_alpha = 1;
        p.thumb_until_ns = now_ns() + kThumbRestNs;
    }
    return p.thumb_alpha;
}

// Moves everything that is on its way along by dt seconds. True while
// something still is.
bool App::step_fx(double dt) {
    Fx& f = *fx_;
    bool moving = false, fading = false;
    // The cursor: most of the way in the time the setting gives.
    if (f.cur_known && !std::equal(f.to, f.to + 4, f.cur)) {
        const double tau = cfg_.look_cursor_glide_ms * 1e-3 / 4;
        const double k = tau > 0 ? 1.0 - std::exp(-dt / tau) : 1.0;
        bool there = true;
        for (int i = 0; i < 4; ++i) {
            f.cur[i] += (f.to[i] - f.cur[i]) * k;
            there = there && std::fabs(f.to[i] - f.cur[i]) < 0.4;
        }
        if (there) std::copy(f.to, f.to + 4, f.cur);
        else moving = true;
        dirty_ = true;
    }
    for (int k = 0; k < kFxKinds; ++k) {
        if (!f.shown[k] || f.fade[k] >= 1) continue;
        f.fade[k] = std::min(1.0f, f.fade[k] + static_cast<float>(dt / kFadeInS));
        moving = moving || f.fade[k] < 1;
        dirty_ = true;
    }
    if (f.jump_left > 0) {
        f.jump_left = std::max(0.0f, f.jump_left - static_cast<float>(dt / kJumpS));
        fading = fading || f.jump_left > 0;
        dirty_ = true;
    }
    if (animations_on()) {
        const u64 now = now_ns();
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->thumb_alpha <= 0 || now < p->thumb_until_ns) continue;
            p->thumb_alpha = std::max(0.0f, p->thumb_alpha - static_cast<float>(dt / kThumbFadeS));
            fading = fading || p->thumb_alpha > 0;
            dirty_ = true;
        }
    }
    fx_moving_ = moving || fading;
    fx_fading_ = fading && !moving;
    return fx_moving_;
}

// Everything where it is going, at once (a scripted run, between events).
void App::fx_settle() {
    Fx& f = *fx_;
    std::copy(f.to, f.to + 4, f.cur);
    for (int k = 0; k < kFxKinds; ++k)
        if (f.shown[k]) f.fade[k] = 1;
    f.jump_left = 0;
    if (!fx_live_)
        for (const std::unique_ptr<Pane>& p : panes_) p->thumb_alpha = 1, p->thumb_until_ns = ~0ull;
    fx_moving_ = false;
}

// How long the main loop may sleep before a scroll thumb starts to fade
// (-1: none is waiting to), and what it does when that time has come.
int App::fx_wait_ms() const {
    if (!fx_live_ || !animations_on()) return -1;
    const u64 now = now_ns();
    u64 soonest = ~0ull;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->thumb_alpha > 0) soonest = std::min(soonest, p->thumb_until_ns);
    if (soonest == ~0ull) return -1;
    return soonest <= now ? 0 : static_cast<int>((soonest - now) / 1'000'000) + 1;
}

void App::fx_tick() {
    if (!fx_live_ || !animations_on()) return;
    const u64 now = now_ns();
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->thumb_alpha > 0 && now >= p->thumb_until_ns) fx_kick();
}

// What the mouse is over, of the things that light up under it: a tab, a
// row of the side panel, a scroll thumb's edge of a split. (-1, -1: it has
// left the window.)
void App::hover_update(int px, int py) {
    bool changed = false;
    const int bar = tabs_px(), cw = font_->cell_w();
    const bool carrying = dragging_ || dragging_thumb_;
    for (const std::unique_ptr<Pane>& p : panes_) {
        TabBar& t = *p->bar;
        int hover = -1;
        if (bar && !carrying && !tab_held(*p) && px >= p->x0 && px < p->x1 && py >= p->y0 && py < p->y0 + bar) {
            const int col = static_cast<int>(std::floor(static_cast<double>(px - p->x0 - look().edge) / cw)) + t.scroll;  // (the tab bar's text starts at the edge)
            for (size_t i = 0; i < t.spans.size(); ++i)
                if (col >= t.spans[i].x0 && col < t.spans[i].x1) hover = static_cast<int>(i);
            if (hover < 0 && col >= t.plus - 1 && col <= t.plus + 1) hover = static_cast<int>(t.spans.size());  // the "+"
        }
        if (hover != t.hover) {
            t.hover = hover;
            changed = true;
        }
        // By the right edge of the text: the scroll thumb comes back.
        if (fx_live_ && animations_on() && p->has_thumb && px >= p->x1 - static_cast<int>(std::lround(14 * scale_)) && px < p->x1 && py >= p->text_y && py < p->y1) {
            changed = changed || p->thumb_alpha < 1;
            p->thumb_alpha = 1;
            p->thumb_until_ns = now_ns() + kThumbRestNs;
        }
    }
    if (panel_hover(carrying ? -1 : px, py)) changed = true;
    if (changed) dirty_ = true;
}

}  // namespace blit
