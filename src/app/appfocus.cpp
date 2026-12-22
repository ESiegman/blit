// Distraction-free and presentation modes: the text alone, the window full
// screen, without the tab bars, the breadcrumbs, the line numbers, the
// status bar, the side panel and the minimap (each as it was again after);
// presentation mode with the text larger too, for showing.
#include <algorithm>
#include <cmath>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "appmarkdown.hpp"

namespace blit {

// The mode turned on (kFocusPlain, kFocusShow) or, if it is the one on, off.
void App::focus_toggle(u8 mode) {
    const u8 was = focus_mode_;
    focus_mode_ = was == mode ? static_cast<u8>(kFocusNone) : mode;
    if (was == kFocusNone && focus_mode_ != kFocusNone) {
        focus_pt_ = pt_;
        focus_full_ = win_ && (SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN);
        if (win_ && !focus_full_) SDL_SetWindowFullscreen(win_, true);
        panel_focus(false);
    }
    // The text's size: larger for showing, as it was otherwise.
    const float want = focus_mode_ == kFocusShow ? (cfg_.presentation_size > 0 ? cfg_.presentation_size : std::round(focus_pt_ * 1.6f)) : focus_pt_;
    if (focus_mode_ == kFocusShow || was == kFocusShow) zoom(want - pt_);
    // (Presenting, the terminals' split goes: with no tab bar or divider, the
    // build's output read as part of the file. Back as it was after.)
    if (focus_mode_ == kFocusShow && was != kFocusShow) {
        focus_dock_ = dock_pane() && !dock_pane()->floating;
        if (focus_dock_) dock_hide();
        if (const u64 src = markdown().present()) focus_md_source_ = src;  // (a Markdown file: presented as its preview, slide by slide)
    } else if (was == kFocusShow && focus_mode_ != kFocusShow) {
        if (std::exchange(focus_dock_, false)) dock_show(pane_);
        // (The Markdown file's own tab in front again, where it is in this split.)
        if (const u64 src = std::exchange(focus_md_source_, 0); src && pane_)
            for (size_t i = 0; i < pane_->docs.size(); ++i)
                if (pane_->docs[i]->id == src) tab_show(i);
    }
    if (focus_mode_ == kFocusNone) {
        if (win_ && !focus_full_) SDL_SetWindowFullscreen(win_, false);
    }
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    place_panes(px_w_, px_h_);
    scroll_to_cursor();
    dirty_ = true;
}

// For the tests: the mode, the text's size, and what the chrome takes.
std::string App::focus_dump() {
    static const char* const kNames[] = {"off", "distraction-free", "presentation"};
    return std::string(kNames[focus_mode_]) + " | " + std::to_string(static_cast<int>(std::lround(pt_))) + "pt | tabs " + std::to_string(tabs_px()) + " status " +
           std::to_string(status_px()) + " gutter " + std::to_string(gutter_px()) + " panel " + std::to_string(panel_px()) + " crumbs " +
           std::to_string(crumbs_px(*pane_));
}

BLIT_COMMANDS(Focus, 520) {
    cmds.own("Distraction-free mode (on or off)", {}, [this] { focus_toggle(kFocusPlain); }).state = [this] { return focus_mode_ == kFocusPlain ? 1 : 0; };
    cmds.renamed("Toggle distraction-free mode", "Distraction-free mode (on or off)");
    cmds.own("Presentation mode (on or off)", {}, [this] { focus_toggle(kFocusShow); }).state = [this] { return focus_mode_ == kFocusShow ? 1 : 0; };
    cmds.renamed("Toggle presentation mode", "Presentation mode (on or off)");
}

}  // namespace blit
