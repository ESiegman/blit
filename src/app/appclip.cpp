// The clipboard: its history, Linux's PRIMARY selection, and the hand-off
// at quit; and what pasting does to text (paste.hpp).
//
// Each copy (Cmd+C, Cmd+X) and each Vim yank is kept, the newest first, up
// to editor.clipboard_history of them; "Paste from the clipboard history…"
// lists them and puts the one chosen in at the cursor (in Vim's Normal mode
// as p would, the text becoming the "" register's). Right after a paste,
// "Paste the copy before, in its place" (Alt+Y; [y) goes back through them
// where it was made, each moved to where that place is indented, all of it
// one step to undo (App::paste_other).
//
// On Linux, text selected (with the mouse, in a terminal too, or in Visual
// mode) becomes the PRIMARY selection, and a click of the middle button
// pastes PRIMARY there,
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
#include "appterm.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "paste.hpp"
#include "paths.hpp"
#include "picturelink.hpp"
#include "process.hpp"
#include "termtabs.hpp"
#include "utf16.hpp"
#include "utf8.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr size_t kPrimaryMost = 1u << 20;  // (a selection larger than this is not made PRIMARY)

// A short one-line view of a clipping, for the list.
std::string clip_label(const std::string& text) {
    std::string out;
    size_t lines = 1;
    for (const char c : text) lines += c == '\n';
    if (!text.empty() && text.back() == '\n') --lines;
    const std::string_view head = utf8_head(text, 80);
    for (const char c : head) out += c == '\n' || c == '\t' ? ' ' : c;
    if (head.size() < text.size()) out += "\xE2\x80\xA6";
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (lines > 1) out += "  \xC2\xB7 " + std::to_string(lines) + " lines";
    return out;
}

}  // namespace

void App::clip_set(const std::string& text, std::vector<std::string> pieces, bool whole) {
    clip_put(text);
    clip_note(text, !text.empty() && text.back() == '\n');
    if (!clip_hist_.empty() && clip_hist_.front().text == text) clip_hist_.front().pieces = pieces, clip_hist_.front().whole = whole;
    clip_pieces_ = std::move(pieces);
    clip_whole_ = whole;
}

// The system's clipboard; a blit with no window (a test's, --offscreen) has
// one of its own, which nothing else reads or writes: the tests run beside
// the user, and several at once. (Everything that copies text comes through
// here, so that it is handed over at quit: clip_handoff.)
void App::clip_put(const std::string& text) {
    clip_owned_ = text;
    clip_pieces_.clear();
    clip_whole_ = false;
    if (!win_) {
        clip_own_html_.clear();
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

std::string App::clip_html() {
    if (!win_) return clip_own_html_;
    if (!SDL_HasClipboardData("text/html")) return {};
    size_t n = 0;
    void* const data = SDL_GetClipboardData("text/html", &n);
    std::string s(static_cast<const char*>(data ? data : ""), data ? n : 0);
    SDL_free(data);
    (void)utf16_to_utf8(&s);  // (some programs on X11 give it as UTF-16, with a mark that says so)
    while (s.ends_with('\0')) s.pop_back();
    return s;
}

// "Paste as Markdown": what a browser copied, its headings, lists, links,
// tables and code written as Markdown; text copied with no HTML beside it
// goes in as it is.
void App::paste_markdown() {
    Doc& d = *pane_->doc;
    if (d.read_only || d.drawn_over()) return notify("The tab in front is not one to type in");
    const std::string html = clip_html();
    std::string text = html.empty() ? std::string() : html_copied(html);
    if (text.empty()) {
        text = clip_get();
        if (text.empty()) return notify("Nothing to paste: no text was copied");
        notify("What was copied has no formatting: pasted as it is");
    }
    if (cfg_.modal) vim_attach();
    const ClipEntry as_it_is{text, false};
    paste_text(d, text, &as_it_is);
    if (cfg_.modal) vim_->adopt_selection(d.ed);
    scroll_to_cursor();
    dirty_ = true;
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

// A picture put on the clipboard, a PNG: SDL asks for it whenever a program
// pastes it, and lets go of it once something else is copied.
void App::clip_put_picture(std::string png) {
    if (!win_) {
        clip_own_picture_ = std::move(png);
        clip_own_.clear(), clip_own_html_.clear(), clip_own_file_.clear();
        return;
    }
    const auto held = std::make_shared<const std::string>(std::move(png));
    const char* kinds[] = {"image/png"};
    auto* const given = new std::shared_ptr<const std::string>(held);
    const bool put = SDL_SetClipboardData(
        [](void* user, const char*, size_t* size) -> const void* {
            const std::string& bytes = **static_cast<std::shared_ptr<const std::string>*>(user);
            *size = bytes.size();
            return bytes.data();
        },
        [](void* user) { delete static_cast<std::shared_ptr<const std::string>*>(user); }, given, kinds, 1);
    if (!put) return notify(std::string("Could not copy: ") + SDL_GetError(), 1);
    clip_owned_.clear();
    clip_owned_picture_ = held;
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

void App::clip_note(const std::string& text, bool linewise, bool blockwise) {
    const size_t most = static_cast<size_t>(std::max(0.0f, cfg_.clipboard_history));
    if (text.empty() || most == 0 || text.size() > (8u << 20)) return;
    std::erase_if(clip_hist_, [&](const ClipEntry& e) { return e.text == text; });  // (once: the newest copy of it first)
    clip_hist_.insert(clip_hist_.begin(), ClipEntry{text, linewise, static_cast<i64>(std::time(nullptr)), blockwise});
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
        clip_note(e.text, e.linewise, e.blockwise);  // (to the front: the newest again)
        if (!clip_hist_.empty() && clip_hist_.front().text == e.text) clip_hist_.front().pieces = e.pieces, clip_hist_.front().whole = e.whole;
        if (cfg_.modal && vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) {
            vim_attach();
            vim_->set_register('"', e.text, e.linewise, e.blockwise);
            vim_->keys(d->ed, "p");
            vim_after(Vim::kHandled);
        } else {
            paste_text(*d, e.text, &e);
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
    clip_primary_set(ed.buf.text(lo, hi - lo));
#endif
}

bool App::clip_primary_set(const std::string& text) {
#if defined(__linux__)
    if (!cfg_.primary_selection) return false;
    if (text.empty() || text.size() > kPrimaryMost) return true;
    // (As it is now: another program may have selected something since.)
    if (std::string now; clip_primary_get(&now) && now == text) return true;
    if (win_) SDL_SetPrimarySelectionText(text.c_str());
    else clip_own_primary_ = text;
    return true;
#else
    (void)text;
    return false;
#endif
}

bool App::clip_primary_get(std::string* text) {
#if defined(__linux__)
    if (!cfg_.primary_selection) return false;
    if (!win_) return *text = clip_own_primary_, true;
    char* t = SDL_GetPrimarySelectionText();
    *text = t ? t : "";
    SDL_free(t);
    return true;
#else
    (void)text;
    return false;
#endif
}

bool App::clip_primary_paste(u64 at) {
#if defined(__linux__)
    std::string text;
    if (!pane_ || !pane_->doc || pane_->doc->read_only || !clip_primary_get(&text)) return false;
    if (!text.empty()) paste_at(at, text);
    return true;
#else
    (void)at;
    return false;
#endif
}

void App::paste_at(u64 at, const std::string& text) {
    Editor& ed = pane_->doc->ed;
    if (cfg_.modal) vim_attach();
    ed.clear_carets();
    ed.move_to(std::min(at, ed.buf.size()), false);
    const ClipEntry as_it_is{text, false};  // (where it was put, though the same text was copied as a whole line)
    paste_text(*pane_->doc, text, &as_it_is);
    if (cfg_.modal) vim_->adopt_selection(ed);
    scroll_to_cursor();
    dirty_ = true;
}

void App::text_dropped(const TextDrop& drop) {
    const int px = static_cast<int>(drop.x * density_), py = static_cast<int>(drop.y * density_);
    Pane* const p = pane_at(px, py);
    if (!p || !p->doc || py < p->text_y) return notify("Text is dropped on a file's text, or on a terminal");
    Doc& d = *p->doc;
    if (d.term) {
        TermView& v = *d.term;
        if (TermTabs::ended(v) || TermTabs::follow(v)) return notify("Nothing reads what is dropped on this terminal");
        focus_pane(p);
        terms().tabs().paste(v, drop.text);  // (as Cmd+V there: several lines asked about first)
        dirty_ = true;
        return;
    }
    if (d.loading) return notify("The file is still being read: nothing dropped in it");
    if (vendor_refuse(d)) return;  // (vendored code or a binary: said why)
    if (d.read_only || d.drawn_over()) return notify("This tab is not one to put text in");
    focus_pane(p);
    paste_at(offset_at_point(drop.x, drop.y), drop.text);
}

void App::clip_handoff() {
#if defined(__linux__)
    if (!win_) return;
    const std::shared_ptr<const std::string> picture = clip_owned_picture_.lock();  // (gone: another program's now)
    if (!picture && (clip_owned_.empty() || clip_get() != clip_owned_)) return;  // (another program's now: not blit's to hand over)
    const bool wayland = std::getenv("WAYLAND_DISPLAY") != nullptr;
    ProcessSpec tool;
    if (wayland && !program_on_path("wl-copy").empty()) tool.argv = picture ? std::vector<std::string>{"wl-copy", "--type", "image/png"} : std::vector<std::string>{"wl-copy"};
    else if (!program_on_path("xclip").empty()) tool.argv = {"xclip", "-selection", "clipboard", "-i"};
    else if (!program_on_path("xsel").empty() && !picture) tool.argv = {"xsel", "--clipboard", "--input"};
    else return;  // (lost with blit, as any X11 program's is without a clipboard manager: the manual says so)
    if (picture && tool.argv[0] == "xclip") tool.argv.insert(tool.argv.end() - 1, {"-t", "image/png"});
    tool.in = Stdio::kPipe, tool.out = tool.err = Stdio::kInherit;
    (void)process_run(tool, nullptr, 5000, {}, picture ? *picture : clip_owned_);  // (they go on in the background, holding it; if not, nothing more can be done as blit quits)
#endif
}

// One step to undo, and the one that "Paste the copy before, in its place" changes.
void App::paste_text(Doc& d, const std::string& text, const ClipEntry* from) {
    Editor& ed = d.ed;
    PasteLast last;
    last.doc = d.id;
    last.point = ed.save_point();
    last.put = [this, at = ed.caret(), others = ed.carets()](Doc& to, const ClipEntry& e, bool fit) {
        to.ed.clear_carets();
        to.ed.set_caret(at);
        if (!others.empty()) to.ed.add_carets(others);
        if (to.ed.multi()) return carets_paste(e, fit);
        std::string t = e.text;
        const bool line = e.whole && !to.ed.has_selection();
        paste_prepare(to, &t, line ? to.ed.buf.line_start(to.ed.buf.line_of(to.ed.cursor())) : to.ed.sel_min(), fit);
        if (line) paste_line(to.ed, std::move(t));
        else to.ed.insert(t);
    };
    ClipEntry entry{text, !text.empty() && text.back() == '\n'};
    if (from) entry.pieces = from->pieces, entry.whole = from->whole;
    else if (text == clip_owned_) entry.pieces = clip_pieces_, entry.whole = clip_whole_;
    else if (const auto it = std::ranges::find(clip_hist_, text, &ClipEntry::text); it != clip_hist_.end()) entry.pieces = it->pieces, entry.whole = it->whole;
    last.was = [e = std::move(entry)] { return e; };
    ed.begin_group();
    last.put(d, last.was(), false);
    ed.end_group();
    last.revision = ed.revision();
    paste_last_ = std::move(last);
}

bool App::paste_other(i64 by) {
    PasteLast& p = paste_last_;
    Doc& d = *pane_->doc;
    if (!p.put || p.doc != d.id || p.revision != d.ed.revision() || d.read_only) {
        notify("Nothing was just pasted here: paste first, then change it for the copies before", 1);
        return false;
    }
    if (p.copies.empty()) {
        p.copies = clip_hist_;
        const ClipEntry was = p.was();
        const auto it = std::ranges::find(p.copies, was.text, &ClipEntry::text);
        p.at = p.first = it == p.copies.end() ? 0 : static_cast<size_t>(it - p.copies.begin());
        if (it == p.copies.end()) p.copies.insert(p.copies.begin(), was);
        else *it = was;  // (whole lines, or not, as it was pasted)
    }
    // (The copies are newest first: the one before is further on.)
    const i64 to = std::clamp<i64>(static_cast<i64>(p.at) - by, 0, static_cast<i64>(p.copies.size()) - 1);
    if (to == static_cast<i64>(p.at)) {
        notify(p.copies.size() == 1 ? "Nothing else was copied" : by < 0 ? "That is the oldest copy kept" : "That is the newest copy");
        return false;
    }
    if (!d.ed.retake(p.point)) {
        notify("What was pasted cannot be changed any more", 1);
        return false;
    }
    p.at = static_cast<size_t>(to);
    p.put(d, p.copies[p.at], p.at != p.first);
    d.ed.end_group();
    p.revision = d.ed.revision();
    const std::string said = "Copy " + std::to_string(p.at + 1) + " of " + std::to_string(p.copies.size());
    if (cfg_.modal) {
        vim_->adopt_selection(d.ed);
        vim_->say(said);
    } else {
        unnotify_starting("Copy ");
        notify(said);
    }
    scroll_to_cursor();
    dirty_ = true;
    return true;
}

void App::paste_prepare(const Doc& d, std::string* text, u64 at, bool fit) {
    paste_clean(d, text);
    paste_fit(d, text, at, fit);
}

void App::paste_clean(const Doc& d, std::string* text) {
    script_pipe("paste", d, text);  // (the scripts' "paste" pipe, blit.pipe: before what blit does to it)
    if (cfg_.paste_strip_prompts) {
        const std::string lang = d.lang.empty() ? Syntax::language_for(d.ed.path, {}, cfg_.grammars) : d.lang;
        paste_strip_prompts(text, lang == "python");
    }
}

void App::paste_fit(const Doc& d, std::string* text, u64 at, bool fit) {
    if ((!cfg_.paste_reindent && !fit) || text->find('\n') == std::string::npos) return;
    // Lines pasted: each moved in or out to where the cursor's line is indented.
    const Editor& ed = d.ed;
    at = std::min(at, ed.buf.size());
    const u64 line = ed.buf.line_of(at), ls = ed.buf.line_start(line), le = ed.line_end(line);
    *text = paste_reindent_at(*text, ed.buf.text(ls, le - ls), static_cast<size_t>(at - ls), ed.tab_width);
}

BLIT_COMMANDS(Clipboard, 430) {
    cmds.own("Show the clipboard history", {}, [this] { clip_history_show(); });
    cmds.own("Paste as Markdown", {}, [this] { paste_markdown(); }).needs |= kNeedText;
    cmds.own("Paste the copy before, in its place", {key(SDLK_Y, kA)}, [this] { (void)paste_other(-1); }).needs |= kNeedText;
    cmds.own("Paste the copy after, in its place", {key(SDLK_Y, kA | kS)}, [this] { (void)paste_other(1); }).needs |= kNeedText;
}

}  // namespace blit
