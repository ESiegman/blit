// The studio frame's sizes and colours, which the rest of the window lays
// itself out by (the toolbar's height, the strips' widths, the side
// panel's header, a point in pixels, the frame's colours from the theme,
// and how well they read), a split's tab bar in the UI face, and the
// tests' dumps of where the frame's parts are. App's: the frame itself
// (the toolbar, the strips, the run chooser) is StudioFeature's
// (appstudio.cpp, appstudio.hpp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <fstream>
#include <regex>
#include <set>
#include <tuple>

#include "app.hpp"
#include "appplugins.hpp"
#include "appleader.hpp"
#include "appserial.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "keymap.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "luma.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "tabbar.hpp"
#include "tree.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

void mix(float* out, const float* a, const float* b, float k) {
    for (int i = 0; i < 3; ++i) out[i] = a[i] + (b[i] - a[i]) * k;
    out[3] = 1;
}
void copy4(float* out, const float* in) { std::memcpy(out, in, 4 * sizeof(float)); }

void lift(float* c, const float* toward, std::initializer_list<const float*> on, float want) {
    auto worst = [&](const float* x) {
        float w = 21;
        for (const float* s : on) w = std::min(w, contrast_ratio(x, s));
        return w;
    };
    if (worst(c) >= want) return;
    float from[4];
    copy4(from, c);
    for (int step = 1; step <= 40; ++step) {
        mix(c, from, toward, static_cast<float>(step) / 40.0f);
        if (worst(c) >= want) return;
    }
}

}  // namespace

// ---------------------------------------------------------------- sizes

bool App::studio_on() const { return font_ && focus_mode_ == kFocusNone && cfg_.tab_bar && cfg_.toolbar; }
// (Times look.ui_scale: the interface bigger or smaller, the text as it is.)
int App::pt(float points) const { return static_cast<int>(std::lround(points * scale_ * cfg_.ui_scale)); }
int App::toolbar_px() const { return studio_on() && chrome_here() ? pt(40) : 0; }
int App::strip_px() const { return studio_on() && chrome_here() ? pt(52) : 0; }
int App::rstrip_px() const { return studio_on() && chrome_here() ? pt(52) : 0; }
int App::head_px() const {
    if (!font_) return 0;
    return std::max(pt(32), font_->cell_h() + look().pad_y);
}
int App::chrome_left() const { return strip_px() + panel_px(); }
int App::panel_x0() const { return strip_px(); }
int App::panel_y0() const {
    if (!studio_on()) return 0;
    return toolbar_px() + head_px() - font_->cell_h() - look().pad_y;
}

App::Chrome App::chrome() const {
    // Every colour of the frame is the theme's (the one the settings pick):
    // its surfaces stepped from its background and its popups', its accent
    // for what is lit (the tool, the tab, the button, the keys), its
    // selection for what is chosen, and its own hues for kinds of thing.
    Chrome c{};
    copy4(c.bg, theme_.bg);
    copy4(c.chrome, theme_.popup_bg);
    copy4(c.line, theme_.popup_border);
    copy4(c.text, theme_.fg);
    copy4(c.muted, theme_.palette[kInkMuted]);
    copy4(c.accent, theme_.palette[kInkAccent]);
    copy4(c.sel, theme_.sel);
    c.dark = is_dark(theme_.bg);
    mix(c.faint, c.chrome, c.muted, 0.55f);
    mix(c.hover, c.chrome, c.text, c.dark ? 0.07f : 0.06f);
    mix(c.active, c.chrome, c.text, c.dark ? 0.12f : 0.10f);
    mix(c.wash, c.chrome, c.accent, c.dark ? 0.16f : 0.14f);
    mix(c.toolbar, c.chrome, c.text, c.dark ? 0.045f : 0.035f);
    if (c.dark) mix(c.field, c.chrome, c.bg, 0.6f);
    else copy4(c.field, c.bg);
    // What is read reads (WCAG): the quieter text 4.5:1 on the frame's
    // surfaces and the text's, the faint (rules, icons at rest, what is
    // off) 3:1; a theme's own that already does is left as it is.
    lift(c.muted, c.text, {c.chrome, c.bg, c.toolbar, c.field}, 4.5f);
    lift(c.faint, c.text, {c.chrome, c.bg, c.toolbar}, 3.0f);
    // Words on the accent: the background or the text, whichever reads better there.
    copy4(c.on_accent, contrast_ratio(theme_.bg, c.accent) >= contrast_ratio(theme_.fg, c.accent) ? theme_.bg : theme_.fg);
    copy4(c.green, theme_.palette[kInkAdded]);
    copy4(c.red, theme_.palette[kInkDiagnostic]);
    copy4(c.amber, theme_.palette[kInkDiagnostic + 1]);
    lift(c.amber, c.text, {c.chrome, c.bg}, 3.0f);  // (a warning's lamp and words: amber on white is pale)
    lift(c.red, c.text, {c.chrome, c.bg}, 4.5f);    // (an error's words)
    copy4(c.blue, theme_.palette[kInkDiagnostic + 2]);
    copy4(c.purple, theme_.palette[kInkDiagnostic + 3]);
    {
        const Rgb k = cfg_.theme(dark()).syntax_color("keyword");
        const float kk[4] = {k.r, k.g, k.b, 1};
        copy4(c.key, kk);
    }
    // A shadow: the background, darker, as the theme says how dark.
    for (int i = 0; i < 3; ++i) c.shadow[i] = theme_.bg[i] * 0.25f;
    c.shadow[3] = theme_.shadow * (c.dark ? 0.8f : 0.6f);
    return c;
}

// For the tests: how well the frame's quieter colours read, the worst
// contrast of each on the frame's surfaces (muted, faint, amber, red).
std::string App::contrast_dump() const {
    const Chrome c = chrome();
    auto worst = [&](const float* x) {
        float w = 21;
        for (const float* s : {c.chrome, c.bg, c.toolbar}) w = std::min(w, contrast_ratio(x, s));
        char buf[16];
        std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(w));
        return std::string(buf);
    };
    return "muted " + worst(c.muted) + " faint " + worst(c.faint) + " amber " + worst(c.amber) + " red " + worst(c.red);
}

// The Problems button's badge: the build's and the language servers'
// problems, one both found (the same file, line and severity) counted
// once, as the status bar counts them; worked out again as either changes.
std::pair<u32, u32> App::problem_counts() {
    static u64 seen_lsp = ~0ull, seen_build = ~0ull;
    static u32 lsp_errors = 0, lsp_warnings = 0;
    if (seen_lsp != lsp_->diagnostics_generation() || seen_build != build_counts_.prob_gen) {
        seen_lsp = lsp_->diagnostics_generation(), seen_build = build_counts_.prob_gen;
        lsp_errors = lsp_warnings = 0;
        std::multiset<std::tuple<std::string, u32, u8>> built;
        for (const BuildProblem& p : builds().build_problems()) built.emplace(p.path, p.line, p.severity);
        lsp_->each_problem([&](const std::string& path, u32 line, u8 severity) {  // (not problems(): made and sorted afresh, after each edit)
            if (severity > 2) return;
            if (!built.empty())
                if (const auto b = built.find({path, line + 1, severity}); b != built.end()) return built.erase(b), void();
            ++(severity == 1 ? lsp_errors : lsp_warnings);
        });
    }
    return {build_counts_.errors + lsp_errors, build_counts_.warnings + lsp_warnings};
}

// ---------------------------------------------------------------- a split's tab bar

void App::studio_tabs(FrameDesc& fd, bool focused, bool keys) {
    (void)fd, (void)focused;
    if (!ui_) return;
    UiPaint& ui = *ui_;
    const Chrome c = chrome();
    TabBar& t = *pane_->bar;
    const int bar = std::min(tabs_px(), pane_->y1 - pane_->y0), cw = font_->cell_w(), pad_x = look().edge;
    const int x0 = pane_->x0, y0 = pane_->y0, x1 = pane_->x1;
    const bool dock = pane_ == dock_pane();
    ui.over_popups();
    ui.clip(x0, y0, x1, y0 + bar);
    ui.rect(x0, y0 + bar - std::max(1, pt(1)), x1 - x0, std::max(1, pt(1)), c.line);
    const std::vector<std::string> labels = tab_labels(*pane_);
    auto col_x = [&](int col) { return x0 + pad_x + (col - t.scroll) * cw; };
    ui.clip(x0, y0, x1 - (dock ? pt(64) : 0), y0 + bar);
    for (size_t i = 0; i < pane_->docs.size() && i < t.spans.size(); ++i) {
        const TabBar::Span& sp = t.spans[i];
        const int a = col_x(sp.x0), b = col_x(sp.x1);
        if (b <= x0 || a >= x1) continue;
        const Doc& d = *pane_->docs[i];
        const bool front = i == pane_->tab, under = static_cast<int>(i) == t.hover;
        if (front) {
            ui.rect(a, y0, b - a, bar - std::max(1, pt(1)), c.bg);
            ui.rect(a, y0, b - a, pt(2), keys ? c.accent : c.faint);  // (the tab in front: a rule along its top, in the accent while its split has the keys)
        } else if (under) {
            ui.rect(a, y0 + pt(3), b - a, bar - pt(6), c.hover, pt(5));
        }
        // Its kind's icon, in its file's colour.
        UiIcon icon = UiIcon::kFile;
        const float* ink = c.muted;
        const std::string& name = d.title.empty() ? d.ed.path : d.title;
        if (d.term) {
            const bool built = name.find("Build") != std::string::npos || name.find("build") != std::string::npos || name.find("make") != std::string::npos;
            icon = built ? UiIcon::kHammer : UiIcon::kTerminal;
            ink = built ? c.blue : c.green;
        } else if (d.wave) {
            icon = UiIcon::kWave, ink = c.purple;
        } else if (d.prof || d.trace) {
            icon = UiIcon::kChart, ink = c.amber;
        } else if (d.gitview || d.merge || d.hunk_tab) {
            icon = UiIcon::kBranch, ink = c.purple;
        } else {
            ink = theme_.palette[file_icon(std::string_view(name).substr(name.find_last_of('/') + 1), false, false).ink];
        }
        const int is = std::min(pt(14), cw * 9 / 4);  // (its room before the name is in cells)
        // A tab on another machine: that machine's colour in a rule along
        // its foot (remote.host_colors).
        // (And a server's icon before its name, so that it is told from one here without the colour.)
        float rgb[4] = {0, 0, 0, 1};
        const bool tinted = remote().host_rgb(RemoteFeature::doc_host(d), rgb);
        if (tinted) ui.rect(a + pt(4), y0 + bar - pt(3), b - a - pt(8), pt(2), rgb, static_cast<float>(pt(1)));
        ui.icon(icon, col_x(sp.x0 + 1), y0 + (bar - is) / 2, is, ink);
        if (const int ms = std::min(pt(12), cw * 7 / 4); sp.machine) ui.icon(UiIcon::kServer, col_x(sp.x0 + 4) - cw / 2, y0 + (bar - ms) / 2, ms, tinted ? rgb : c.muted);
        ui.text(col_x(sp.name) - cw / 2, y0, bar, labels[i], 12.5f, front && keys ? c.text : front ? c.text : c.muted, false);
        const int mx = col_x(sp.mark) + cw / 2;
        if (d.ed.modified() && !under) {
            ui.icon(UiIcon::kDot, mx - pt(5), y0 + (bar - pt(10)) / 2, pt(10), c.accent);
        } else if (front || under) {
            ui.icon(UiIcon::kClose, mx - pt(6), y0 + (bar - pt(12)) / 2, pt(12), c.muted);
        }
    }
    // The "+" after the last tab.
    {
        const int px = col_x(t.plus) + cw / 2;
        const int half = t.spans.empty() ? pt(11) : std::clamp(px - col_x(t.spans.back().x1), 0, pt(11));  // (not over the last tab)
        if (t.hover == static_cast<int>(t.spans.size())) ui.rect(px - half, y0 + (bar - pt(22)) / 2, 2 * half, pt(22), c.hover, pt(5));
        ui.icon(UiIcon::kPlus, px - pt(6), y0 + (bar - pt(12)) / 2, pt(12), c.muted);
    }
    ui.unclip();
}
std::string App::ui_cut_dump() {
    std::string out;
    if (ui_)
        for (const std::string& t : ui_->cut()) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "none cut" : out;
}

std::string App::layout_dump() {
    auto w = [&](int px) { return std::to_string(static_cast<int>(std::lround(px / density_))); };
    std::string out = "window " + w(px_w_) + "x" + w(px_h_) + " | toolbar 0-" + w(toolbar_px()) + " | strip 0-" + w(strip_px()) + " | right " + w(px_w_ - right_px()) + "-" + w(px_w_) +
                      " | panel " + (panel_px() > 0 ? w(panel_x0()) + "-" + w(panel_x0() + panel_px()) + " from " + w(panel_y0()) : std::string("none"));
    for (const std::unique_ptr<Pane>& up : panes_) {
        const Pane& p = *up;
        out += "\n" + std::string(&p == pane_ ? "*" : "") + "split " + w(p.x0) + "," + w(p.y0) + "-" + w(p.x1) + "," + w(p.y1) + " text " + w(p.text_x) + "," + w(p.text_y);
        out += " cell " + std::to_string(pane_font(p).cell_w()) + "x" + std::to_string(pane_font(p).cell_h());  // (its text's cell, in pixels: a zoomed split's own)
        const int bar = tabs_px() ? std::min(tabs_px(), p.y1 - p.y0) : 0;
        if (bar && p.bar) {
            const TabBar& t = *p.bar;
            const int cw = font_->cell_w(), pad_x = studio_on() ? look().edge : 0;
            auto col_x = [&](int col) { return p.x0 + pad_x + (col - t.scroll) * cw; };
            out += " bar " + w(p.y0) + "-" + w(p.y0 + bar) + " tabs";
            const std::vector<std::string> labels = tab_labels(p);
            for (size_t i = 0; i < t.spans.size() && i < labels.size(); ++i)  // (each tab's left and right edges, and its close mark's middle)
                out += " " + labels[i] + "@" + w(col_x(t.spans[i].x0)) + "-" + w(col_x(t.spans[i].x1)) + "~" + w(col_x(t.spans[i].mark) + cw / 2);
            out += " +@" + w(col_x(t.plus) + cw / 2);
            for (size_t i = 0; i < t.spans.size() && i < p.docs.size(); ++i)  // (the tabs marked as another machine's, by their number)
                if (t.spans[i].machine) out += " there " + std::to_string(i + 1) + "=" + RemoteFeature::doc_host(*p.docs[i]);
        }
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, lp = 0;
        double top = 0;
        if (minimap_place(p, &x0, &y0, &x1, &y1, &top, &lp)) out += " map " + w(x0) + "," + w(y0) + "-" + w(x1) + "," + w(y1);
    }
    return out;
}

}  // namespace blit
