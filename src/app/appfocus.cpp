// Distraction-free and presentation modes: the text alone, the window full
// screen, without the tab bars, the breadcrumbs, the line numbers, the
// status bar, the side panel and the minimap (each as it was again after);
// presentation mode with the text larger too, for showing, the keys pressed
// on show (keyshow.hpp) and the messages nobody asked for held.
#include <algorithm>
#include <cmath>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdebug.hpp"
#include "appleader.hpp"
#include "appmarkdown.hpp"
#include "appmatlab.hpp"
#include "apppdf.hpp"
#include "apptcl.hpp"
#include "notify.hpp"
#include "scripthooks.hpp"
#include "vim.hpp"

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
    if ((focus_mode_ == kFocusShow || was == kFocusShow) && want != pt_) zoom(want - pt_);  // (zoom(0) is the size the settings have)
    // (Presenting, the terminals' split goes: with no tab bar or divider, the
    // build's output read as part of the file. Back as it was after.)
    if (focus_mode_ == kFocusShow && was != kFocusShow) {
        drawer_close();  // (nor is the drawer over what is shown; it comes back with its key)
        focus_dock_ = dock_pane() && !dock_pane()->floating;
        if (focus_dock_) dock_hide();
        // (Nor what was said before by itself: an offer on it stays in the Messages list.)
        if (script_ && cfg_.presentation_quiet)
            for (size_t i = script_->toasts.size(); i-- > 0;)
                if (!script_->toasts[i].asked) toast_drop(i, false);
        held_ = 0;
        command_ns_ = 0;  // (this command has no answer to wait for)
        if (const u64 src = markdown().present()) focus_md_source_ = src;  // (a Markdown file: presented as its preview, slide by slide)
    } else if (was == kFocusShow && focus_mode_ != kFocusShow) {
        keys_show_.clear();
        held_say();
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

// ---------------------------------------------------------------- the keys pressed, on show

// (Text sent as the key that types it goes down comes at once after it: a
// text later than this is another's, an input method's.)
static constexpr u64 kKeysTextNs = 100'000'000;

bool App::keys_secret() {
    return find_secret() || (!find_open_ && pdfs().asks_password());
}

bool App::keys_private() {
    if (keys_secret()) return true;
    if (find_open_ || leader().open() || panel_has_keyboard() || start_shown()) return false;
    const Doc& d = *pane_->doc;
    return d.term || debug().console_doc(d) || tcl().is_tab(d) || matlab().console_doc(d);
}

// A key down. One that types a character is noted by the text it brings
// (what it is on this keyboard, with Shift); any other by its name.
void App::keys_note(const SDL_KeyboardEvent& key) {
    if (focus_mode_ != kFocusShow || !cfg_.presentation_keys) return;
    const SDL_KeyboardEvent k = latin_key(key);
    keys_pass_ns_ = keys_skip_ns_ = 0;
    if ((k.key >= SDLK_LCTRL && k.key <= SDLK_RGUI) || k.key == SDLK_CAPSLOCK || k.key == SDLK_NUMLOCKCLEAR || k.key == SDLK_MODE || k.key == SDLK_UNKNOWN ||
        (k.key & SDLK_EXTENDED_MASK))
        return;  // (held for another key)
    const bool hidden = keys_private(), held = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI);
    const bool pad = (k.key >= SDLK_KP_DIVIDE && k.key <= SDLK_KP_PERIOD && k.key != SDLK_KP_ENTER) && (k.mod & SDL_KMOD_NUM);
    if (!held && (pad || (k.key >= SDLK_SPACE && k.key != SDLK_DELETE && !(k.key & SDLK_SCANCODE_MASK)))) {
        if (!hidden) keys_pass_ns_ = key.timestamp + 1;
        return;
    }
    if (k.mod & SDL_KMOD_ALT) keys_skip_ns_ = key.timestamp + 1;
    if (hidden) return;
    keys_show_.chord(chord_text(k.key, k.mod), now_ns());
    dirty_ = true;
}

void App::keys_note_text(const SDL_TextInputEvent& t) {
    if (focus_mode_ != kFocusShow || !cfg_.presentation_keys || !t.text) return;
    auto just = [&](u64 at) { return at && t.timestamp + 1 >= at && t.timestamp + 1 - at <= kKeysTextNs; };
    const bool pass = just(std::exchange(keys_pass_ns_, 0)), skip = just(std::exchange(keys_skip_ns_, 0));
    if (skip) return;
    // (The key that ran the leader's command over a terminal has shut the
    // menu by now: it was the menu's. A password's box is never so asked.)
    if (keys_secret()) return;
    if (keys_private() && !(pass && width_of(t.text) <= 2)) return;
    const Vim::Mode m = vim_->mode();
    const bool typing = !leader().open() && (find_open_ || !cfg_.modal || m == Vim::kInsert || m == Vim::kReplace || m == Vim::kCommand);
    keys_show_.text(t.text, typing, now_ns());
    dirty_ = true;
}

int App::keys_wait_ms() const { return keys_show_.wait_ms(now_ns()); }

// The line fades, or is gone: drawn so, and then nothing more is.
void App::keys_tick() {
    if (keys_show_.empty()) return;
    const float s = keys_show_.strength(now_ns());
    if (s >= 1) return;
    if (s <= 0) keys_show_.clear();
    else if (!fx_live_ || !animations_on()) return;  // (nothing fades: whole until it goes)
    dirty_ = true;
}

void App::keys_layout(int w, int h, FrameDesc& fd) {
    if (focus_mode_ != kFocusShow || !cfg_.presentation_keys) keys_show_.clear();
    if (keys_show_.empty()) {
        keys_line_.clear();
        return;
    }
    const float strength = keys_show_.strength(now_ns());
    if (strength <= 0 || fd.popup_count >= kMaxPopups) return;
    Font& font = *font_;
    const int cw = font.cell_w(), ch = font.cell_h(), pad_x = cw, pad_y = ch / 4;
    keys_line_ = keys_show_.line(static_cast<u32>(std::clamp((w / 2 - 2 * pad_x) / cw, 8, 48)));
    keys_box_.resize(std::max<u32>(1, width_of(keys_line_)), 1);
    keys_box_.put(font, 0, 0, keys_line_, 0, Font::kBold);
    Popup& p = fd.popups[fd.popup_count++];
    p.cols = keys_box_.cols;
    p.rows = 1;
    p.cells = keys_box_.cells.data();
    p.pad_x = pad_x;
    p.pad_y = pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * pad_x;
    p.h = ch + 2 * pad_y;
    // (At the bottom, in the middle, over Vim's line; on it while the command menu is open, which comes down almost so far.)
    p.x = std::max(0, (w - p.w) / 2);
    p.y = std::max(0, leader().open() ? h - p.h : h - vim_px() - status_px() - ch / 2 - p.h);
    p.border_px = std::max(1.0f, std::round(scale_));
    fx_float(p, kFxKeys);
    if (fx_live_ && animations_on() && strength < 1) {
        p.opacity *= strength;
        fx_kick();
    }
}

// ---------------------------------------------------------------- what nobody asked for, held

// Whether what an event says answers the user: a key, a click, a file
// dropped, and the inboxes of work that only a command starts. The others
// (a terminal, the watcher, the network, a server, a plugin's timer) speak
// by themselves; a job started by a command says so itself (carry_asked).
bool App::event_asked(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_DROP_FILE:
        case SDL_EVENT_DROP_TEXT:
        case SDL_EVENT_QUIT:
            return true;
        default: break;
    }
    if (e.type != SDL_EVENT_USER) return false;
    switch (static_cast<Wake>(e.user.code)) {
        case Wake::kMenu:
        case Wake::kLsp:  // (but for what a server says by itself: sync_lsp)
        case Wake::kFind:
        case Wake::kShell:
        case Wake::kDocs:
        case Wake::kDebug:
        case Wake::kNotebook:
        case Wake::kProfile:
        case Wake::kAsm:
        case Wake::kTable:
        case Wake::kPcap:
        case Wake::kCompare:
        case Wake::kSchematic:
        case Wake::kDesktop:
        case Wake::kInstall:
        case Wake::kBoardAction:
        case Wake::kKconfig:
        case Wake::kProbes:
        case Wake::kFlash:
        case Wake::kCapture:
        case Wake::kSerialPorts:
        case Wake::kFirmware:
            return true;
        default: return false;
    }
}

bool App::message_hold(int level) {
    static constexpr u64 kAnswerNs = 10'000'000'000;
    if (focus_mode_ != kFocusShow || !cfg_.presentation_quiet || user_asked_) return false;
    // (A warning or an error soon after a command, from an inbox that does
    // not say whose it is, may well be its answer: shown rather than lost.)
    if (level >= kWarn && command_ns_ && now_ns() - command_ns_ < kAnswerNs) return false;
    ++held_;
    return true;
}

// One of the system's notifications, over the slides: kept as a message is.
void App::system_say(const std::string& title, const std::string& body, u64 doc) {
    if (focus_mode_ != kFocusShow || !cfg_.presentation_quiet) return system_notify(title, body, doc);
    keep_message(body.empty() ? title : title + ": " + body);
    ++held_;
}

void App::held_say() {
    if (const u32 n = std::exchange(held_, 0))
        notify_act(std::to_string(n) + (n == 1 ? " message was" : " messages were") + " held while presenting", kInfo, "Show", [this] {
            if (!studio_on() || right_tool() != kRightMessages) progress_show();
        });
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
