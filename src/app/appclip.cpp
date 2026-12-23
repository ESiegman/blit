// The clipboard: its history, Linux's PRIMARY selection, and the hand-off
// at quit; and what pasting does to text (paste.hpp).
//
// Each copy (Cmd+C, Cmd+X) and each Vim yank is kept, the newest first, up
// to editor.clipboard_history of them; "Paste from the clipboard history…"
// lists them and puts the one chosen in at the cursor (in Vim's Normal mode
// as p would, the text becoming the "" register's).
//
// On Linux, text selected (with the mouse, or in Visual mode) becomes the
// PRIMARY selection, and a click of the middle button pastes PRIMARY there,
// as X11's programs do (editor.primary_selection; Vim's "* is PRIMARY). An
// X11 or Wayland clipboard belongs to the program that set it and goes
// with it: at quit what blit put there is handed to wl-copy (Wayland) or
// xclip (X11), when one of them is installed, and stays to be pasted.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <unistd.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "apppicturelink.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "paste.hpp"
#include "picturelink.hpp"
#include "process.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr size_t kPrimaryMost = 1u << 20;  // (a selection larger than this is not made PRIMARY)

#if defined(__linux__)
bool on_path(const char* tool) {
    const char* path = std::getenv("PATH");
    if (!path) return false;
    std::string_view p(path);
    while (!p.empty()) {
        const size_t colon = p.find(':');
        const std::string dir(p.substr(0, colon));
        if (!dir.empty() && ::access((dir + "/" + tool).c_str(), X_OK) == 0) return true;
        if (colon == std::string_view::npos) break;
        p.remove_prefix(colon + 1);
    }
    return false;
}
#endif

// A short one-line view of a clipping, for the list.
std::string clip_label(const std::string& text) {
    std::string out;
    size_t lines = 1;
    for (const char c : text) lines += c == '\n';
    if (!text.empty() && text.back() == '\n') --lines;
    for (const char c : text) {
        if (out.size() >= 80) {
            out += "\xE2\x80\xA6";
            break;
        }
        out += c == '\n' ? ' ' : c == '\t' ? ' ' : c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (lines > 1) out += "  \xC2\xB7 " + std::to_string(lines) + " lines";
    return out;
}

}  // namespace

void App::clip_set(const std::string& text) {
    clip_put(text);
    clip_owned_ = text;
    clip_note(text, !text.empty() && text.back() == '\n');
}

// The system's clipboard; a blit with no window (a test's, --offscreen) has
// one of its own, which nothing else reads or writes: the tests run beside
// the user, and several at once.
void App::clip_put(const std::string& text) {
    if (!win_) {
        clip_own_ = text;
        return;
    }
    SDL_SetClipboardText(text.c_str());
}

std::string App::clip_get() {
    if (!win_) return clip_own_;
    char* t = SDL_GetClipboardText();
    std::string s = t ? t : "";
    SDL_free(t);
    return s;
}

std::string App::clip_picture() {
    if (!win_) return clip_own_picture_;
    // (As they are kept best: a PNG has every pixel, a Mac's TIFF is the
    // same without its size; a browser gives several.)
    for (const char* const kind : {"image/png", "image/jpeg", "image/gif", "image/webp", "image/tiff", "image/bmp"}) {
        if (!SDL_HasClipboardData(kind)) continue;
        size_t n = 0;
        void* const data = SDL_GetClipboardData(kind, &n);
        std::string s(static_cast<const char*>(data ? data : ""), data ? n : 0);
        SDL_free(data);
        if (!s.empty()) return s;
    }
    return {};
}

std::string App::clip_file() {
    if (!win_) return clip_own_file_;
    if (!SDL_HasClipboardData("text/uri-list")) return {};
    size_t n = 0;
    void* const data = SDL_GetClipboardData("text/uri-list", &n);
    const std::string s(static_cast<const char*>(data ? data : ""), data ? n : 0);
    SDL_free(data);
    return uri_list_file(s);
}

bool App::picture_dropped(const std::string& file, float x, float y) {
    const int px = static_cast<int>(x * density_), py = static_cast<int>(y * density_);
    Pane* const p = pane_at(px, py);
    if (!p || !p->doc || py < p->text_y || !picture_links().takes(*p->doc, file)) return false;
    if (p != pane_) focus_pane(p);
    picture_links().drop(file, offset_at_point(x, y));
    dirty_ = true;
    return true;
}

void App::clip_note(const std::string& text, bool linewise) {
    const size_t most = static_cast<size_t>(std::max(0.0f, cfg_.clipboard_history));
    if (text.empty() || most == 0 || text.size() > (8u << 20)) return;
    std::erase_if(clip_hist_, [&](const ClipEntry& e) { return e.text == text; });  // (once: the newest copy of it first)
    clip_hist_.insert(clip_hist_.begin(), ClipEntry{text, linewise, static_cast<i64>(std::time(nullptr))});
    if (clip_hist_.size() > most) clip_hist_.resize(most);
}

void App::clip_history_show() {
    // (What is on the clipboard now, put there by another program, is the first.)
    if (const std::string now = clip_get(); !now.empty() && (clip_hist_.empty() || clip_hist_.front().text != now)) clip_note(now, !now.empty() && now.back() == '\n');
    if (clip_hist_.empty()) return notify("Nothing copied yet");
    std::vector<std::string> rows;
    for (const ClipEntry& e : clip_hist_) rows.push_back(clip_label(e.text));
    const u64 doc = pane_->doc->id;
    find_preview_item("Clipboard history", std::move(rows), 0, nullptr, [this, doc](int i) {
        Doc* d = find_doc(doc);
        if (!d || i < 0 || static_cast<size_t>(i) >= clip_hist_.size() || d != pane_->doc) return;
        if (d->read_only) return notify("The tab in front is not one to type in");
        const ClipEntry e = clip_hist_[static_cast<size_t>(i)];
        clip_note(e.text, e.linewise);  // (to the front: the newest again)
        if (cfg_.modal && vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) {
            vim_attach();
            vim_->set_register('"', e.text, e.linewise);
            vim_->keys(d->ed, "p");
            vim_after(Vim::kHandled);
        } else {
            std::string text = e.text;
            paste_prepare(*d, &text, d->ed.cursor());
            d->ed.insert(text);
            scroll_to_cursor();
        }
        dirty_ = true;
    }, nullptr);
}

void App::clip_primary_note() {
#if defined(__linux__)
    if (!cfg_.primary_selection || !pane_ || !pane_->doc) return;
    u64 lo = 0, hi = 0;
    const Editor& ed = pane_->doc->ed;
    if (!vim_selection(&lo, &hi)) lo = ed.sel_min(), hi = ed.sel_max();
    if (hi <= lo || hi - lo > kPrimaryMost) return;
    std::string text = ed.buf.text(lo, hi - lo);
    if (text == primary_last_) return;
    SDL_SetPrimarySelectionText(text.c_str());
    primary_last_ = std::move(text);
#endif
}

bool App::clip_primary_paste(u64 at) {
#if defined(__linux__)
    if (!cfg_.primary_selection || !pane_ || !pane_->doc || pane_->doc->read_only) return false;
    char* t = SDL_GetPrimarySelectionText();
    std::string text = t ? t : "";
    SDL_free(t);
    if (text.empty()) return true;
    Editor& ed = pane_->doc->ed;
    if (cfg_.modal) vim_attach();
    paste_prepare(*pane_->doc, &text, at);
    ed.clear_carets();
    ed.move_to(std::min(at, ed.buf.size()), false);
    ed.insert(text);
    if (cfg_.modal) vim_->adopt_selection(ed);
    scroll_to_cursor();
    dirty_ = true;
    return true;
#else
    (void)at;
    return false;
#endif
}

void App::clip_handoff() {
#if defined(__linux__)
    if (clip_owned_.empty() || !win_) return;
    if (clip_get() != clip_owned_) return;  // (another program's now: not blit's to hand over)
    const bool wayland = std::getenv("WAYLAND_DISPLAY") != nullptr;
    ProcessSpec tool;
    if (wayland && on_path("wl-copy")) tool.argv = {"wl-copy"};
    else if (on_path("xclip")) tool.argv = {"xclip", "-selection", "clipboard", "-i"};
    else if (on_path("xsel")) tool.argv = {"xsel", "--clipboard", "--input"};
    else return;  // (lost with blit, as any X11 program's is without a clipboard manager: the manual says so)
    tool.in = Stdio::kPipe, tool.out = tool.err = Stdio::kInherit;
    (void)process_run(tool, nullptr, 5000, {}, clip_owned_);  // (they go on in the background, holding it; if not, nothing more can be done as blit quits)
#endif
}

void App::paste_prepare(const Doc& d, std::string* text, u64 at) {
    script_pipe("paste", d, text);  // (the scripts' "paste" pipe, blit.pipe: before what blit does to it)
    if (cfg_.paste_strip_prompts) {
        const std::string lang = d.lang.empty() ? Syntax::language_for(d.ed.path, {}, cfg_.grammars) : d.lang;
        paste_strip_prompts(text, lang == "python");
    }
    if (!cfg_.paste_reindent || text->find('\n') == std::string::npos) return;
    // Lines pasted: each moved in or out to where the cursor's line is
    // indented. The first goes in at the cursor: what is before it on the
    // line already stands in for its indentation (all of it, if the cursor
    // is past it; at the indentation, it is made up to the line's).
    const Editor& ed = d.ed;
    at = std::min(at, ed.buf.size());
    const u64 line = ed.buf.line_of(at), ls = ed.buf.line_start(line), le = ed.line_end(line);
    const std::string whole = ed.buf.text(ls, le - ls);
    size_t blank = 0;
    while (blank < whole.size() && (whole[blank] == ' ' || whole[blank] == '\t')) ++blank;
    const std::string indent = whole.substr(0, blank);
    std::string moved = paste_reindent(*text, indent, ed.tab_width);
    size_t lead = 0;
    while (lead < moved.size() && (moved[lead] == ' ' || moved[lead] == '\t')) ++lead;
    moved.erase(0, lead);
    const size_t col = static_cast<size_t>(at - ls);
    if (col < blank) moved.insert(0, indent.substr(col));
    *text = std::move(moved);
}

BLIT_COMMANDS(Clipboard, 430) {
    cmds.own("Show the clipboard history", {}, [this] { clip_history_show(); });
}

}  // namespace blit
