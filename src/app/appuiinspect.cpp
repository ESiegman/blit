// The inspector of blit's own interface ("Inspect blit's interface (on or
// off)", \ xI; Debug builds alone): what is drawn under the mouse and what a
// click there is for, each with the source line that says so, its bounds and
// what of them shows, its font, glyph, colour, pipeline and place among the
// frame's draws (paintindex.hpp, filled by the renderer from the frame's
// description before it is made into draws).
//
// What is seen is outlined in the accent, what a click is for in the
// warning's colour. A click holds the place (with Alt, it is the interface's
// own, so that a menu can be opened and looked at); then the arrows go
// through what is drawn there, Return opens the line that drew it, Shift+
// Return the click's, and p, a, o, h and r lay over the window the padding
// and distances, what is aligned, how often each place is drawn, the click
// targets that nothing shows, and what the last frame that changed changed.
//
// It looks at the frame before the one it is drawn in, and leaves itself out.
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "doc.hpp"
#include "instance.hpp"
#include "look.hpp"
#include "paintnote.hpp"
#include "render.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

enum Overlay : u32 { kPadding = 1, kAligned = 2, kOverdraw = 4, kUnseen = 8, kRedraws = 16 };
struct OverlayDef {
    Overlay bit;
    SDL_Keycode key;
    const char* name;
};
constexpr OverlayDef kOverlays[] = {
    {kPadding, SDLK_P, "padding"}, {kAligned, SDLK_A, "alignment"}, {kOverdraw, SDLK_O, "overdraw"}, {kUnseen, SDLK_H, "unseen targets"}, {kRedraws, SDLK_R, "redraws"},
};
constexpr int kTile = 8;           // (the overdraw's squares, pixels)
constexpr int kNearly = 3;         // (edges this far apart were meant to be one)
constexpr size_t kMostMarks = 1500;  // (an overlay's rectangles at most: a frame has room for 4096 pictures)

}  // namespace

struct App::UiInspect {
    PaintLog log;
    u32 window = 0;           // the one looked at
    int x = -1, y = -1;       // the pixel asked about (-1: none yet)
    bool held = false;        // it stays there
    size_t depth = 0;         // of what is drawn there, which (0 the topmost)
    u32 overlays = 0;
    std::string said;         // the answer as it was drawn last
    u32 asked_again = 0;      // frames asked for, one after the other, because the answer had changed
    bool up = false;          // the button's release is to be kept from the interface too
    bool through = false;     // (an event handed on)
    TextBox box;
    size_t marks = 0;         // the rectangles of its overlays and outlines in the last frame
    std::string footer;       // (which overlays are on, as its box says it)
    std::vector<PaintRole> roles;
};

void App::ui_inspect_toggle() {
    if (ui_inspect_) {
        ui_inspect_.reset();
        gpu_->keep_paint(nullptr);
    } else {
        ui_inspect_ = std::make_shared<UiInspect>();
        ui_inspect_->window = win_on_;
    }
    dirty_ = true;
}

// Before a window's frame is drawn: its paint kept, if it is the one looked at.
void App::ui_inspect_frame() { gpu_->keep_paint(ui_inspect_ && ui_inspect_->window == win_on_ ? &ui_inspect_->log : nullptr); }

// After it: the box shows the frame before this one, so where this one's
// answer is another, one more is drawn. (What changes at every frame, as the
// performance HUD's figures do, is followed four times a second.)
void App::ui_inspect_drawn() {
    if (!ui_inspect_ || ui_inspect_->window != win_on_) return;
    UiInspect& u = *ui_inspect_;
    if (!u.log.frames()) return;
    if (ui_inspect_dump("box") == u.said) {
        u.asked_again = 0;
    } else if (u.asked_again++ < 3) {
        dirty_ = true;
    } else {
        redraw_ns_ = now_ns() + 250'000'000ull;
    }
}

// For its box and the tests: "box", what its box says; "at X,Y" (window
// coordinates), the answer for a place; "hits", each click region, a line
// each: its state, its part and name, its bounds (px); "overdraw X,Y", how
// many draws cover it; "changed", what the last change was; "index", how
// much is kept; "marks", how many rectangles its overlays and outlines put
// in the last frame, and the box's last lines; anything else turned on or
// off, an overlay by its name.
std::string App::ui_inspect_dump(const std::string& what) {
    if (!ui_inspect_) return "off";
    UiInspect& u = *ui_inspect_;
    const PaintIndex& last = u.log.last();
    auto place = [&](size_t from, int* x, int* y) {
        float fx = 0, fy = 0;
        std::sscanf(what.c_str() + from, "%f,%f", &fx, &fy);
        *x = static_cast<int>(fx * density_), *y = static_cast<int>(fy * density_);
    };
    int x = 0, y = 0;
    if (what == "box") {
        if (u.x < 0) return "Move the mouse over anything in the window\n";
        return last.say(u.x, u.y, u.roles, u.depth);
    }
    if (what.starts_with("at ")) return place(3, &x, &y), last.say(x, y, u.roles);
    if (what.starts_with("overdraw ")) return place(9, &x, &y), "draws " + std::to_string(last.overdraw(x, y));
    if (what == "hits") {
        std::string out;
        for (const PaintHit& h : last.hits())
            out += std::string("hit ") + hit_state_name(last.state(h)) + " | " + paint_part_name(h.part) + ": " + h.name + " | " + h.detail + " | " + std::to_string(h.bounds.x0) + "," + std::to_string(h.bounds.y0) + "," +
                   std::to_string(h.bounds.x1) + "," + std::to_string(h.bounds.y1) + " | " + paint_from(h.at) + "\n";
        return out + "hits end";
    }
    if (what == "changed") {
        std::string out;
        for (const PaintLog::Change& c : u.log.changed()) out += "changed " + std::to_string(c.times) + " " + paint_from(c.from) + "\n";
        return out + "changed end";
    }
    if (what == "index")
        return "index " + std::to_string(last.width()) + "x" + std::to_string(last.height()) + " density " + std::to_string(density_) + " ops " + std::to_string(last.ops().size()) + " draws " + std::to_string(last.draws().size()) + " hits " +
               std::to_string(last.hits().size()) + " frames " + std::to_string(u.log.frames()) + " held " + (u.held ? "yes" : "no");
    if (what == "marks") return "marks " + std::to_string(u.marks) + " " + u.footer;
    for (const OverlayDef& o : kOverlays)
        if (what == o.name) return u.overlays ^= o.bit, dirty_ = true, std::string(o.name) + (u.overlays & o.bit ? " on" : " off");
    return "not " + what;
}

// Its own events: the mouse's place, which the interface hears of as well;
// a click, which holds it there; and while it is held, the keys.
bool App::ui_inspect_event(const SDL_Event& e) {
    if (!ui_inspect_ || ui_inspect_->through || ui_inspect_->window != win_on_) return false;
    UiInspect& u = *ui_inspect_;
    auto go = [&](float x, float y) { u.x = static_cast<int>(x * density_), u.y = static_cast<int>(y * density_), u.depth = 0, dirty_ = true; };
    switch (e.type) {
        case SDL_EVENT_MOUSE_MOTION:
            if (!u.held) go(e.motion.x, e.motion.y);
            return false;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            if (const SDL_Keymod mods = SDL_GetModState(); mods & SDL_KMOD_ALT) {  // (the interface's, as if Alt were not held)
                const std::shared_ptr<UiInspect> keep = ui_inspect_;  // (the click may turn this off)
                u.through = true;
                SDL_SetModState(static_cast<SDL_Keymod>(mods & ~SDL_KMOD_ALT));
                handle_event(e);
                SDL_SetModState(mods);
                keep->through = false;
                dirty_ = true;
                return true;
            }
            if (e.button.button != SDL_BUTTON_LEFT) return false;
            go(e.button.x, e.button.y);
            u.held = u.up = true;
            return true;
        }
        case SDL_EVENT_MOUSE_BUTTON_UP: return e.button.button == SDL_BUTTON_LEFT && std::exchange(u.up, false);
        case SDL_EVENT_TEXT_INPUT: return u.held;  // (what its keys would type)
        case SDL_EVENT_KEY_DOWN: break;
        default: return false;
    }
    const SDL_KeyboardEvent& k = e.key;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (k.key == SDLK_ESCAPE) {
        if (u.held) u.held = false, dirty_ = true;
        else ui_inspect_toggle();
        return true;
    }
    if (!u.held) return false;
    const PaintIndex& last = u.log.last();
    const std::vector<int> all = last.stack(u.x, u.y);
    dirty_ = true;
    if (k.key == SDLK_DOWN) {
        if (u.depth + 1 < all.size()) ++u.depth;
    } else if (k.key == SDLK_UP) {
        if (u.depth) --u.depth;
    } else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        std::source_location at;
        if (const int hit = last.click(u.x, u.y); k.mod & SDL_KMOD_SHIFT) {
            if (hit >= 0) at = last.hits()[static_cast<size_t>(hit)].at;
        } else if (!all.empty()) {
            at = last.ops()[static_cast<size_t>(all[std::min(u.depth, all.size() - 1)])].at;
        }
        if (!at.line()) return notify("No source line is known for it", 1), true;
        u.held = false;  // (the keyboard is the file's from here)
        open_place({std::string(BLIT_SOURCE_ROOT) + "/" + std::string(paint_file(at.file_name())), at.line(), 0});
    } else {
        for (const OverlayDef& o : kOverlays)
            if (k.key == o.key) u.overlays ^= o.bit;
    }
    return true;  // (no key types into what is under it while a place is held)
}

// The overlays and its box, over everything else in the frame, and no part of its index.
void App::ui_inspect_layout(int w, int h, FrameDesc& fd) {
    if (!ui_inspect_ || ui_inspect_->window != win_on_ || !font_ || !fd.noting) return;
    UiInspect& u = *ui_inspect_;
    fd.noting->own_from(fd.popup_count, fd.picture_count);
    const PaintIndex& last = u.log.last();
    const Chrome c = chrome();
    // The colours, by the names the code has for them.
    u.roles.clear();
    auto role = [&](const char* name, const float* rgba) {
        PaintRole r{name, {}};
        std::memcpy(r.rgba, rgba, sizeof r.rgba);
        u.roles.push_back(std::move(r));
    };
    role("Theme::bg", theme_.bg), role("Theme::popup_bg", theme_.popup_bg), role("Theme::popup_border", theme_.popup_border);
    role("UiChrome::text", c.text), role("UiChrome::muted", c.muted), role("UiChrome::faint", c.faint), role("UiChrome::accent", c.accent);
    role("UiChrome::chrome", c.chrome), role("UiChrome::toolbar", c.toolbar), role("UiChrome::line", c.line), role("UiChrome::bg", c.bg), role("UiChrome::hover", c.hover), role("UiChrome::active", c.active);
    role("UiChrome::sel", c.sel), role("UiChrome::field", c.field), role("UiChrome::wash", c.wash), role("UiChrome::green", c.green), role("UiChrome::red", c.red), role("UiChrome::amber", c.amber);
    role("UiChrome::blue", c.blue), role("UiChrome::purple", c.purple), role("UiChrome::key", c.key), role("UiChrome::on_accent", c.on_accent);
    for (u32 i = 0; i < 32; ++i) role(("Theme::palette, " + paint_ink_name(i)).c_str(), theme_.palette[i]);

    UiPaint* const ui = ui_ && ui_->ok() ? ui_ : nullptr;
    size_t marks = 0;
    if (ui) ui->over_popups(), ui->unclip();
    auto fill = [&](const PaintRect& r, const float* ink, float opacity) {
        const PaintRect in = r.cut({0, 0, w, h});
        if (in.empty() || ++marks > kMostMarks) return;
        if (ui) return ui->rect(in.x0, in.y0, in.x1 - in.x0, in.y1 - in.y0, ink, 0, opacity);
        if (fd.popup_count + 1 >= std::size(fd.popups)) return;
        static constexpr u32 kNone = 0;
        Popup& p = fd.popups[fd.popup_count++];
        p.x = in.x0, p.y = in.y0, p.w = in.x1 - in.x0, p.h = in.y1 - in.y0;
        p.cols = p.rows = 1, p.cells = &kNone, p.pad_x = p.w;
        p.border_px = 0, p.bg = ink, p.opacity = opacity;
    };
    const int line = std::max(1, pt(1));
    auto outline = [&](const PaintRect& r, const float* ink, int thick, float opacity = 1) {
        if (r.empty()) return;
        fill({r.x0, r.y0, r.x1, r.y0 + thick}, ink, opacity), fill({r.x0, r.y1 - thick, r.x1, r.y1}, ink, opacity);
        fill({r.x0, r.y0 + thick, r.x0 + thick, r.y1 - thick}, ink, opacity), fill({r.x1 - thick, r.y0 + thick, r.x1, r.y1 - thick}, ink, opacity);
    };
    auto number = [&](int n, int cx, int cy, const float* ink) {
        if (!ui) return;
        const std::string s = std::to_string(n);
        const int tw = ui->text_w(s, 10, true), th = pt(13);
        ui->rect(cx - tw / 2 - pt(2), cy - th / 2, tw + pt(4), th, c.bg, 0, 0.9f);
        ui->text_mid(cx, cy - th / 2, th, s, 10, ink, true);
    };
    const std::vector<int> all = u.x < 0 ? std::vector<int>() : last.stack(u.x, u.y);
    const int op = all.empty() ? -1 : all[std::min(u.depth, all.size() - 1)], hit = u.x < 0 ? -1 : last.click(u.x, u.y);

    u32 unseen = 0, covered = 0;
    if (u.overlays & kOverdraw)
        for (const PaintTile& t : last.overdraw_tiles(kTile)) {
            const float* const inks[] = {c.blue, c.green, c.amber, c.red};
            fill(t.at, inks[std::min<u32>(t.count, 5) - 2], 0.35f);
        }
    if (u.overlays & kRedraws)
        for (const PaintLog::Change& r : u.log.changed()) fill(r.at, c.purple, 0.25f), outline(r.at, c.purple, line, 0.8f);
    if (u.overlays & kUnseen)
        for (const PaintHit& p : last.hits()) {
            const HitState s = last.state(p);
            if (s == HitState::kUndrawn) ++unseen, fill(p.shown, c.amber, 0.25f), outline(p.shown, c.amber, line);
            else if (s == HitState::kCovered) ++covered, fill(p.shown, c.red, 0.25f), outline(p.shown, c.red, line);
        }
    if (op >= 0) {
        const PaintOp& o = last.ops()[static_cast<size_t>(op)];
        if (u.overlays & kPadding) {
            // (A box's margin to its cells; anything else's distances from what it is in.)
            PaintRect out = o.bounds, in = o.bounds;
            if (o.kind == PaintKind::kBox && (o.pad_x || o.pad_y)) in = PaintRect{o.grid_x, o.grid_y, o.grid_x + static_cast<int>(o.cols) * o.cell_w, o.grid_y + static_cast<int>(o.rows) * o.cell_h}.cut(o.bounds);
            else if (const int around = last.container(op); around >= 0) out = last.ops()[static_cast<size_t>(around)].bounds;
            if (!in.empty() && out != in) {
                fill({out.x0, out.y0, out.x1, in.y0}, c.green, 0.25f), fill({out.x0, in.y1, out.x1, out.y1}, c.green, 0.25f);
                fill({out.x0, in.y0, in.x0, in.y1}, c.green, 0.25f), fill({in.x1, in.y0, out.x1, in.y1}, c.green, 0.25f);
                const int mx = (in.x0 + in.x1) / 2, my = (in.y0 + in.y1) / 2;
                if (in.x0 > out.x0) number(in.x0 - out.x0, (in.x0 + out.x0) / 2, my, c.green);
                if (out.x1 > in.x1) number(out.x1 - in.x1, (in.x1 + out.x1) / 2, my, c.green);
                if (in.y0 > out.y0) number(in.y0 - out.y0, mx, (in.y0 + out.y0) / 2, c.green);
                if (out.y1 > in.y1) number(out.y1 - in.y1, mx, (in.y1 + out.y1) / 2, c.green);
            }
        }
        if (u.overlays & kAligned) {
            int beside[2] = {};  // (the numbers of lines a few pixels apart, one after the other)
            for (const PaintGuide& g : last.guides(op, std::max(kNearly, pt(kNearly)))) {
                const float* const ink = g.off ? c.red : c.blue;
                if (g.down) fill({g.at, g.from, g.at + line, g.to}, ink, 1);
                else fill({g.from, g.at, g.to, g.at + line}, ink, 1);
                if (!g.off) continue;
                const int at = pt(12) + pt(26) * beside[g.down]++;
                number(g.off, g.down ? g.at : g.from + at, g.down ? g.from + at : g.at, ink);
            }
        }
    }
    if (hit >= 0) outline(last.hits()[static_cast<size_t>(hit)].shown, c.amber, line);
    if (op >= 0) outline(last.ops()[static_cast<size_t>(op)].shown.grown(line), c.accent, 2 * line);

    // Its box, in a corner away from the place asked about.
    u.said = ui_inspect_dump("box");
    std::vector<std::pair<std::string, Ink>> lines;
    for (size_t at = 0; at < u.said.size();) {
        const size_t end = std::min(u.said.find('\n', at), u.said.size());
        std::string l = u.said.substr(at, end - at);
        lines.emplace_back(l, l.starts_with("drawn:") ? ink::kAccent : l.starts_with("click:") ? ink::kWarning : l.starts_with("under:") || l.starts_with("over:") ? ink::kMuted : ink::kText);
        at = end + 1;
    }
    std::string on;
    for (const OverlayDef& o : kOverlays)
        if (u.overlays & o.bit) on += (on.empty() ? "shown: " : ", ") + std::string(o.name);
    if (u.overlays & kUnseen) on += " (" + std::to_string(unseen) + " with nothing drawn, " + std::to_string(covered) + " covered)";
    if (!on.empty()) lines.emplace_back(on, ink::kText);
    u.marks = std::min(marks, kMostMarks), u.footer = on;
    if (u.held) {
        lines.emplace_back("Return opens what drew it, Shift+Return the click's; Up, Down: what else is there", ink::kMuted);
        lines.emplace_back("p padding, a alignment, o overdraw, h unseen targets, r redraws; Esc lets go", ink::kMuted);
    } else {
        lines.emplace_back("A click holds the place, Alt+click is the interface's own; Esc ends this", ink::kMuted);
    }
    const Look lk = look();
    const int cw = font_->cell_w(), ch = font_->cell_h();
    const u32 most = static_cast<u32>(std::max(20, (w - 4 * lk.edge) / std::max(cw, 1))), high = static_cast<u32>(std::max(1, (h - 4 * lk.pad_y) / std::max(ch, 1)));
    if (lines.size() > high) lines.resize(high);
    u32 cols = 0;
    for (const auto& [l, in] : lines) cols = std::max(cols, std::min(width_of(l), most));
    u.box.resize(cols, static_cast<u32>(lines.size()));
    for (size_t r = 0; r < lines.size(); ++r) put(u.box, *font_, static_cast<u32>(r), 0, fit_text(lines[r].first, cols), lines[r].second);
    if (fd.popup_count >= std::size(fd.popups)) return;
    Popup& p = fd.popups[fd.popup_count++];
    p.cols = u.box.cols, p.rows = u.box.rows;
    p.cells = u.box.cells.data();
    p.pad_x = lk.edge, p.pad_y = lk.pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * p.pad_x, p.h = static_cast<int>(p.rows) * ch + 2 * p.pad_y;
    // (Of the window's corners the first from the far one on that hides least of what is outlined, and not the place itself.)
    const int left = lk.edge, right = std::max(0, w - p.w - lk.edge), top = toolbar_px() + lk.edge, low = std::max(0, h - p.h - status_px() - lk.edge);
    const bool on_left = u.x >= 0 && u.x < w / 2, on_top = u.y >= 0 && u.y < h / 2;
    const int across[] = {on_left ? right : left, on_left ? left : right}, down[] = {on_top ? low : top, on_top ? top : low};
    i64 least = -1;
    for (const int y : down)
        for (const int x : across) {
            const PaintRect at{x, y, x + p.w, y + p.h};
            auto hides = [&](const PaintRect& r) {
                const PaintRect both = at.cut(r);
                return static_cast<i64>(both.x1 - both.x0) * (both.y1 - both.y0);
            };
            i64 n = at.has(u.x, u.y) ? i64{1} << 40 : 0;
            if (op >= 0) n += hides(last.ops()[static_cast<size_t>(op)].shown);
            if (hit >= 0) n += hides(last.hits()[static_cast<size_t>(hit)].shown);
            if (least < 0 || n < least) least = n, p.x = x, p.y = y;
        }
    p.border_px = static_cast<float>(lk.hair);
    p.radius = lk.box, p.shadow = lk.shadow;
}

BLIT_COMMANDS(UiInspector, 1915) {
    cmds.own("Inspect blit's interface (on or off)", {}, [this] { ui_inspect_toggle(); }).dev = true;
}

}  // namespace blit
