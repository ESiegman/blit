// The open files: one tab each along the top of the text area, and the line
// numbers down its left. Both are drawn like the side panel and the popups,
// as a grid of cells of their own laid over the window.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>

#include <SDL3/SDL.h>

#include "amount.hpp"
#include "appeditorconfig.hpp"
#include "app.hpp"
#include "appcommands.hpp"
#include "appbookmarks.hpp"
#include "appcodenotes.hpp"
#include "appdired.hpp"
#include "appdoctor.hpp"
#include "appnoteshere.hpp"
#include "appdebug.hpp"
#include "appplugins.hpp"
#include "applsp.hpp"
#include "appmarkdown.hpp"
#include "appnotelive.hpp"
#include "appemb.hpp"
#include "appgit.hpp"
#include "apprefactor.hpp"
#include "appremote.hpp"
#include "appscriptdocs.hpp"
#include "appscratchpad.hpp"
#include "appshare.hpp"
#include "appprofile.hpp"
#include "appspeed.hpp"
#include "apptest.hpp"
#include "fnv.hpp"
#include "git.hpp"
#include "treehost.hpp"
#include "uipaint.hpp"
#include "tests.hpp"
#include "highlight.hpp"
#include "look.hpp"
#include "paintnote.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "tabbar.hpp"
#include "textbox.hpp"
#include "tree.hpp"

namespace blit {

namespace {

constexpr u32 kMaxLabel = 32;  // columns of a tab's name before it is cut short
constexpr u32 kBlameCols = 32;  // width of the blame column, when it is on

std::string_view name_in(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// "folder/name": told apart from another tab with the same name.
std::string_view with_folder(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string_view::npos || slash == 0) return path;
    const size_t before = path.find_last_of("/\\", slash - 1);
    return before == std::string_view::npos ? path : path.substr(before + 1);
}

}  // namespace

// The window starts as one split with one new file.
void App::tabs_create() {
    pane_ = add_pane();
    split_ = std::make_unique<SplitNode>();
    split_->pane = pane_;
    pane_->doc = add_doc(0);
    pane_->tab = 0;
}

Pane* App::add_pane() {
    auto p = std::make_unique<Pane>();
    p->id = next_pane_id_++;
    p->win = pane_ ? pane_->win : 0;  // (a split made from the one with the keyboard is in its window)
    p->bar = std::make_shared<TabBar>();
    panes_.push_back(std::move(p));
    return panes_.back().get();
}

// ---------------------------------------------------------------- documents

Doc* App::add_doc(size_t at) {
    auto d = std::make_shared<Doc>();
    d->ed.tab_width = cfg_.tab_width;
    d->id = next_doc_id_++;
    Doc* raw = d.get();
    at = std::min(at, pane_->docs.size());
    pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(d));
    if (pane_->doc && at <= pane_->tab) ++pane_->tab;  // the one in front moved along
    return raw;
}

// (The focused split's first: a file it shows is shown there.)
Doc* App::find_doc(u64 id, Pane** pane, size_t* index) {
    auto look = [&](Pane* p) -> Doc* {
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->id == id) {
                if (pane) *pane = p;
                if (index) *index = i;
                return p->docs[i].get();
            }
        return nullptr;
    };
    if (pane_)
        if (Doc* d = look(pane_)) return d;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p.get() != pane_)
            if (Doc* d = look(p.get())) return d;
    return nullptr;
}

bool App::find_open(const std::string& full, Pane** pane, size_t* index) const {
    auto look = [&](Pane* p) {
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (const Doc& d = *p->docs[i]; d.given.empty() ? !d.ed.path.empty() && full_path(d.ed.path) == full : d.given == full) {
                *pane = p;
                *index = i;
                return true;
            }
        return false;
    };
    if (pane_ && look(pane_)) return true;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p.get() != pane_ && look(p.get())) return true;
    return false;
}

// Runs fn once for every open file (once, however many splits show it),
// with that file standing as the one in front of the focused split while
// it runs.
void App::for_each_doc(function_ref<void()> fn) {
    Pane* const focused = pane_;
    std::vector<const Doc*> seen;
    for (const std::unique_ptr<Pane>& p : panes_) {
        Doc* const front = p->doc;
        pane_ = p.get();
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (std::ranges::find(seen, d.get()) != seen.end()) continue;
            seen.push_back(d.get());
            p->doc = d.get();
            fn();
        }
        p->doc = front;
    }
    pane_ = focused;
}

// ---------------------------------------------------------------- two views of one file

int App::views_of(const Doc* d) const {
    int n = 0;
    for (const std::unique_ptr<Pane>& p : panes_)
        n += std::ranges::any_of(p->docs, [d](const std::shared_ptr<Doc>& x) { return x.get() == d; });
    return n;
}

// (Every window's: those a WindowScope has put aside too.)
std::vector<Doc*> App::open_docs() const {
    std::vector<Doc*> out;
    auto take = [&](const Pane& p) {
        for (const std::shared_ptr<Doc>& d : p.docs)
            if (std::ranges::find(out, d.get()) == out.end()) out.push_back(d.get());
    };
    for (const std::unique_ptr<Pane>& p : panes_) take(*p);
    if (scope_)
        for (const auto& [i, p] : scope_->aside) take(*p);
    return out;
}

// A document's editor has one cursor. Shown in several splits, it holds
// the place of the one last drawn or given the keyboard, and the others
// keep theirs (Pane::places) until it is their turn: the one that had it
// leaves its place there, the one that takes it finds its own.
void App::place_view(Pane* p) {
    if (!p || !p->doc) return;
    Doc& d = *p->doc;
    if (d.placed == p->id) return;
    if (d.placed)
        for (const std::unique_ptr<Pane>& q : panes_)
            if (q->id == d.placed) {
                if (std::ranges::any_of(q->docs, [&](const std::shared_ptr<Doc>& x) { return x.get() == &d; })) q->places[d.id].caret = d.ed.caret();
                break;
            }
    if (const auto it = p->places.find(d.id); it != p->places.end()) d.ed.set_caret(it->second.caret);
    d.placed = p->id;
}

Editor::Caret App::caret_in(const Pane& p, const Doc& d) const {
    if (d.placed != p.id)
        if (const auto it = p.places.find(d.id); it != p.places.end()) return it->second.caret;
    return d.ed.caret();
}

void OtherViews::edited(u64 start, u64 old_end, u64 new_end) {
    if (app && doc) app->views_edited(*doc, start, old_end, new_end);
}

// The text changed through one split's place: the others' move with it, as
// marks do (after the change, along by its length; in what went, to its end).
void App::views_edited(Doc& d, u64 start, u64 old_end, u64 new_end) {
    auto move = [&](u64& at) {
        if (at >= old_end) at = at - old_end + new_end;
        else if (at > start) at = std::min(at, new_end);
    };
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (p->id == d.placed) continue;
        if (const auto it = p->places.find(d.id); it != p->places.end()) {
            move(it->second.caret.cursor);
            move(it->second.caret.anchor);
        }
    }
}

// What can show in two splits at once: a file's text. (A terminal, a
// profile, a preview, a picture or a PDF has one view, with state of its own.)
bool App::shareable(const Doc& d) const {
    return d.has_own_text() && !d.gitview && (!d.given.empty() || (d.title.empty() && !d.ed.path.empty()));
}

// Shows, in the focused split, a file another split shows: the same
// document, at the place it has there, in a tab after the one in front (or
// instead of that one, if it is a new file nobody has typed in).
void App::show_also(Pane* from, size_t index) {
    if (!from || from == pane_ || index >= from->docs.size()) return;
    std::shared_ptr<Doc> d = from->docs[index];
    d->others.app = this;
    d->ed.views = &d->others;
    const Editor::Caret there = caret_in(*from, *d);
    from->places[d->id].caret = there;  // (kept there: this split is about to take the editor)
    Pane::Place& here = pane_->places[d->id];
    here.caret = there;
    const bool front = from->doc == d.get();
    const Pane::Place& kept = from->places[d->id];
    here.scroll_x = front ? from->target_x : kept.scrolled ? kept.scroll_x : d->scroll_x;
    here.scroll_y = front ? from->target_y : kept.scrolled ? kept.scroll_y : d->scroll_y;
    here.scrolled = true;
    const Doc& f = *pane_->doc;
    const bool reuse = f.ed.path.empty() && !f.ed.modified() && f.ed.buf.size() == 0 && !f.read_only && f.title.empty() && !f.term && views_of(&f) == 1;
    size_t at = pane_->tab + 1;
    if (reuse) {
        lsp().stop_lsp();
        forget_doc(pane_->doc);
        at = pane_->tab;
        pane_->docs[at] = std::move(d);
        pane_->doc = nullptr;
    } else {
        pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(d));
    }
    tab_show(at);
    pick_theme();
    dirty_ = true;
}

// Brings a tab to the front. The view of the one that was there is kept for
// when it comes back; the language server moves over to the new one.
void App::tab_show(size_t i) {
    if (i >= pane_->docs.size()) return;
    pane_->bar->reveal = true;
    dirty_ = true;
    if (pane_->doc == pane_->docs[i].get()) {
        pane_->tab = i;
        place_view(pane_);
        return;
    }
    if (pane_->doc) {
        lsp().stop_lsp(true);  // it listens to the document in front; its server may do for the next one
        if (views_of(pane_->doc) > 1) {  // (another split shows it too: its view here is kept here)
            Pane::Place& at = pane_->places[pane_->doc->id];
            at.scroll_x = pane_->target_x, at.scroll_y = pane_->target_y, at.scrolled = true;
        } else {
            pane_->doc->scroll_x = pane_->target_x;
            pane_->doc->scroll_y = pane_->target_y;
            pane_->places.erase(pane_->doc->id);
        }
    }
    pane_->tab = i;
    pane_->doc = pane_->docs[i].get();
    if (const auto at = pane_->places.find(pane_->doc->id); at != pane_->places.end() && at->second.scrolled) {
        pane_->scroll_x = pane_->target_x = at->second.scroll_x;
        pane_->scroll_y = pane_->target_y = at->second.scroll_y;
    } else {
        pane_->scroll_x = pane_->target_x = pane_->doc->scroll_x;
        pane_->scroll_y = pane_->target_y = pane_->doc->scroll_y;
    }
    place_view(pane_);
    dragging_ = dragging_thumb_ = false;
    pane_->cache_rev = ~0ull;
    lsp_pending_ = true;       // after the next frame, like at startup
    grammars_pending_ = true;  // this file's grammar may be one to fetch
    pick_theme();              // the colours of this document's language
    vim_attach();              // and Vim leaves the old document for this one
}

void App::tab_new() {
    add_doc(pane_->tab + 1);
    tab_show(pane_->tab + 1);
    panel_focus(false);
}

void App::tab_step(int by) {
    const int n = static_cast<int>(pane_->docs.size());
    tab_show(static_cast<size_t>(((static_cast<int>(pane_->tab) + by) % n + n) % n));
}

void App::tab_move(size_t from, size_t to) {
    if (from >= pane_->docs.size() || to >= pane_->docs.size() || from == to) return;
    std::shared_ptr<Doc> d = std::move(pane_->docs[from]);
    pane_->docs.erase(pane_->docs.begin() + static_cast<std::ptrdiff_t>(from));
    pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(to), std::move(d));
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == pane_->doc) pane_->tab = i;
    dirty_ = true;
}

// A document's tab closed, where it is now (a folder's, once what its edit
// asked is done).
void App::tab_close_doc(u64 doc) {
    Pane* where = nullptr;
    size_t at = 0;
    if (!find_doc(doc, &where, &at)) return;
    focus_pane(where);
    tab_close(at);
}

// Closes a tab, asking first about changes that are not saved, or about a
// program still running in a terminal. The last tab closed leaves a new,
// empty file behind, and closing that one does nothing: blit quits only
// when asked to (Cmd+Q), or by Vim's :q there (quit_if_last).
bool App::tab_close(size_t i, bool force, bool quit_if_last) {
    if (i >= pane_->docs.size()) return true;
    if (views_of(pane_->docs[i].get()) > 1) {  // another split shows it too: only this view goes, nothing asked
        Doc* d = pane_->docs[i].get();
        pane_->places.erase(d->id);
        if (d->placed == pane_->id) d->placed = 0;  // (whichever split shows it next takes its own place)
        if (pane_->docs.size() == 1 && ((panes_.size() > 1 && !last_split(pane_)) || pane_->win)) {  // (another window's last: it closes)
            lsp().stop_lsp();
            remove_pane(pane_);
            return true;
        }
        const bool front = d == pane_->doc;
        if (front) {
            lsp().stop_lsp(true);
            pane_->doc = nullptr;
        }
        pane_->docs.erase(pane_->docs.begin() + static_cast<std::ptrdiff_t>(i));
        if (pane_->docs.empty()) {  // (the first window's only split, the file in another window's too)
            add_doc(0);
            tab_show(0);
        } else if (front) {
            tab_show(std::min(i, pane_->docs.size() - 1));
        } else {
            for (size_t k = 0; k < pane_->docs.size(); ++k)
                if (pane_->docs[k].get() == pane_->doc) pane_->tab = k;
        }
        pane_->bar->reveal = true;
        dirty_ = true;
        return true;
    }
    if (!force && pane_->docs[i]->term && !term_may_close(i)) return false;  // a program still running there (appterm.cpp)
    if (!force && script_docs().hold_close(*pane_->docs[i])) return false;  // (or a script's document being saved)
    if (!force && i < pane_->docs.size() && remote().hold_close(*pane_->docs[i])) return false;  // a save to another machine under way: closing waits for it (appremote.cpp)
    if (!force && dired().applying(*pane_->docs[i])) return dired().when_applied(*pane_->docs[i], [this, id = pane_->docs[i]->id] { tab_close_doc(id); }), false;  // (a folder's tab, what its edit asks being done)
    scratchpad().save();  // (typed in a moment ago: not asked about)
    if (pane_->docs[i]->ed.modified() && !force && !pane_->docs[i]->for_git() && !sharing().owned(*pane_->docs[i])) {  // (a shared file's copy: the host keeps it)  // (a rebase's to-do or a hunk being edited closed: nothing done, nothing to save)
        tab_show(i);  // what the question is about
        const std::string name = has_file(*pane_->doc) || !pane_->doc->title.empty() ? asked_name(*pane_->doc) : std::string("this new file");
        const std::string what = "Save the changes to " + name + " before closing it?";
        const SDL_MessageBoxButtonData buttons[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Save"},
            {0, 2, "Don't Save"},
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
        };
        SDL_MessageBoxData box{};
        box.flags = SDL_MESSAGEBOX_WARNING;
        box.window = win_;
        box.title = "blit";
        box.message = what.c_str();
        box.numbuttons = 3;
        box.buttons = buttons;
        int hit = 0;
#if BLIT_DEV
        if (!win_) hit = answer_cancel_ ? 0 : answer_save_ ? 1 : 2;  // scripted runs have nobody to ask
        else
#endif
        SDL_ShowMessageBox(&box, &hit);
        if (hit == 0) return false;
        if (hit == 1) {
            if (!has_file(*pane_->doc)) {
                // It needs a name first. The save dialog answers later, and
                // the tab closes then (see the handling of user event 1).
                // (A folder's tab closes once what it asks for is done; the
                // pinned files' and a macro's are saved at once.)
                const u64 id = pane_->doc->id;
                const bool saved = save_unnamed([this, id] { tab_close_doc(id); });
                if (!saved) return close_after_save_ = naming_file(), false;
                if (i >= pane_->docs.size() || pane_->docs[i]->id != id) return false;
            } else {
                save();
            }
            if (i < pane_->docs.size() && (remote().hold_close(*pane_->docs[i]) || script_docs().hold_close(*pane_->docs[i]))) return false;  // (to another machine, or by a script: it closes once that is written)
            if (pane_->doc->ed.modified()) {  // it would not save (or asks first: it closes once saved over what is on disk)
                if (save_would_ask(*pane_->doc)) close_after_ask_ = pane_->doc->id;
                return false;
            }
        }
    }
    const bool front = pane_->docs[i].get() == pane_->doc;
    const u64 notebook = pane_->docs[i]->nb ? pane_->docs[i]->id : 0;  // (a notebook's view goes with it)
    if (pane_->docs.size() == 1 && ((panes_.size() > 1 && !last_split(pane_)) || pane_->win)) {  // its last tab (another window's last: the window goes): the split goes with it
        lsp().stop_lsp();
        remove_pane(pane_);
        if (notebook) markdown().nb_view_close(notebook);
        return true;
    }
    if (pane_->docs.size() == 1) {
        const Doc& d = *pane_->doc;
        if (d.ed.path.empty() && d.ed.buf.size() == 0 && d.has_own_text() && d.title.empty()) {  // (an empty file already)
            if (quit_if_last) running_ = false;
            return true;
        }
        forget_doc(pane_->doc);
        lsp().stop_lsp();
        pane_->doc = nullptr;
        pane_->docs.clear();
        add_doc(0);
        tab_show(0);
        if (notebook) markdown().nb_view_close(notebook);
        return true;
    }
    forget_doc(pane_->docs[i].get());
    if (front) {
        lsp().stop_lsp();
        pane_->doc = nullptr;
    }
    pane_->docs.erase(pane_->docs.begin() + static_cast<std::ptrdiff_t>(i));  // its syntax worker stops with it
    if (front) {
        tab_show(std::min(i, pane_->docs.size() - 1));
    } else {
        for (size_t k = 0; k < pane_->docs.size(); ++k)
            if (pane_->docs[k].get() == pane_->doc) pane_->tab = k;
    }
    pane_->bar->reveal = true;
    if (notebook) markdown().nb_view_close(notebook);
    dirty_ = true;
    return true;
}

// Whether a tab that was asked to close is still there because it closes
// later by itself.
bool App::tab_close_waits(const Doc& d) {
    return close_after_ask_ == d.id || (close_after_save_ && naming_file() && pane_ && pane_->doc == &d) || remote().closing(d.id) || script_docs().closing(d.id) || dired().applying(d);
}

// Several tabs closed. Each is asked about as closing it alone would, and
// Cancel (or a program left running) leaves it and the rest. One that closes
// later (it is being named, or written to another machine) holds up those
// after it until it has gone; if that is called off, they stay too.
void App::tabs_close(std::vector<std::pair<u64, u64>> tabs, u64 keep) {
    closing_ = std::move(tabs);
    closing_asked_ = false;
    closing_keep_ = keep;
    tabs_close_on();
}

void App::tabs_close_on() {
    while (!closing_.empty()) {
        const auto [split, doc] = closing_.front();
        Pane* in = nullptr;
        size_t at = 0;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (size_t i = 0; p->id == split && i < p->docs.size(); ++i)
                if (p->docs[i]->id == doc) in = p.get(), at = i;
        if (in && closing_asked_) {
            if (!tab_close_waits(*in->docs[at])) closing_.clear(), closing_asked_ = false;  // (called off)
            return;
        }
        if (in) {
            focus_pane(in);
            closing_asked_ = true;
            if (!tab_close(at)) continue;  // (looked at again: it waits, or it stays)
        }
        if (!closing_.empty()) closing_.erase(closing_.begin());
        closing_asked_ = false;
    }
    Pane* where = nullptr;
    size_t at = 0;
    if (const u64 keep = std::exchange(closing_keep_, 0); keep && find_doc(keep, &where, &at)) {
        focus_pane(where);
        tab_show(at);
    }
}

void App::tabs_close_others() {
    std::vector<std::pair<u64, u64>> tabs;
    for (const std::shared_ptr<Doc>& d : pane_->docs)
        if (d.get() != pane_->doc) tabs.emplace_back(pane_->id, d->id);
    tabs_close(std::move(tabs), pane_->doc->id);
}

void App::tabs_close_all() {
    std::vector<std::pair<u64, u64>> tabs;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->win == pane_->win && !p->floating && p.get() != dock_pane() && p.get() != ref_pane())
            for (const std::shared_ptr<Doc>& d : p->docs) tabs.emplace_back(p->id, d->id);
    tabs_close(std::move(tabs), 0);
}

// A file or folder was renamed (in the side panel): open files under the
// old name go by the new one.
void App::renamed_on_disk(const std::string& from, const std::string& to) {
    bookmarks().renamed(from, to);
    notes_here().renamed(from, to);
    for (const std::unique_ptr<Pane>& p : panes_)
      for (const std::shared_ptr<Doc>& d : p->docs) {
        if (d->ed.path.empty()) continue;
        const std::string full = full_path(d->ed.path);
        if (full != from && !full.starts_with(from + "/")) continue;
        if (d.get() == pane_->doc) {
            lsp().stop_lsp();  // the server knows the file by its name
            lsp_pending_ = true;
        }
        d->ed.path = to + full.substr(from.size());
        editorconfig().renamed(*d);
    }
    dirty_ = true;
}

// ---------------------------------------------------------------- the file's path and name

std::string App::file_front() {
    const Doc& d = *pane_->doc;
    if (d.file().empty() || (!d.title.empty() && d.page_of.empty())) return notify("The tab in front has no file"), std::string();
    return full_path(d.file());
}

// A path as another program wants it: another machine's as it is there
// (for a shell on it); from the folder of the project it is in, if asked
// (one outside every folder open: in full).
std::string App::path_shown(const std::string& path, bool project) {
    if (project) {
        const std::string* in = nullptr;
        std::vector<std::string> tops = panel_tops();
        if (tops.empty()) tops.push_back(default_workdir());  // (no folder open yet: the one that would be)
        for (const std::string& top : tops)
            if (!top.empty() && path.size() > top.size() && path.starts_with(top) && (top.back() == '/' || path[top.size()] == '/') && (!in || top.size() > in->size())) in = &top;
        if (in) return path.substr(in->size() + (in->back() == '/' ? 0 : 1));
    }
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

void App::copy_path(const std::string& path, bool project, u64 line) {
    if (path.empty()) return;
    const std::string text = path_shown(path, project) + (line ? ":" + std::to_string(line) : std::string());
    clip_set(text);
    notify("Copied " + text);
}

// A file renamed that the tree has no row for: outside the folder open, or
// one the tree leaves out. Its new name is asked for in the box.
void App::file_rename_ask(const std::string& path) {
    const std::string name = base_name(path);
    find_choose(kFindInput, "Rename " + name + " to", name, [this, path](const std::string& typed) {
        std::string wanted = typed;
        while (wanted.ends_with(' ')) wanted.pop_back();
        if (wanted.empty() || wanted == base_name(path)) return;
        std::string host, there, machine;
        if (split_remote(path, &host, &there)) machine = path.substr(0, path.size() - there.size());
        else wanted = from_tilde(wanted);
        std::string to = wanted.starts_with('/') ? machine + wanted : parent_of(path) + "/" + wanted;
        if (wanted.ends_with('/')) to += base_name(path);  // (a folder: into it)
        if (machine.empty()) to = plain_path(to);
        if (to != path) lsp().lsp_files_moving({{path, to}}, [this, path, to] { file_move(path, to); });  // (the language servers asked of it first)
    });
}

void App::file_move(const std::string& from, const std::string& to) {
    FileTx tx{"the rename", 0, {}};
    if (!is_remote(to)) {  // (the folders on the way made)
        std::vector<std::string> make;
        for (std::string dir = parent_of(to); dir.size() > 1 && fs_kind(dir) == 0; dir = parent_of(dir)) make.push_back(dir);
        for (size_t i = make.size(); i-- > 0;) tx.steps.push_back({FileStep::kMakeDir, make[i], {}, {}, {}});
    }
    tx.steps.push_back({FileStep::kMove, from, to, {}, {}});
    std::vector<std::string> failed;
    if (!files_do(tx, &failed)) return notify("Not renamed: " + files_said(failed), 2);
    renamed_on_disk(from, to);
    files_keep(FilesUndo{std::move(tx), {}, {}});
    refactors().files_moved({{from, to}});
    notify("Renamed to " + tilde_path(to));
}

// ---------------------------------------------------------------- input

int App::tabs_px() const {
    if (!cfg_.tab_bar || !font_ || focus_mode_) return 0;
    const int ch = font_->cell_h(), bar = ch + 2 * (ch / 4);
    return studio_on() ? std::max(bar, pt(22)) : bar;  // (its pills and the "+" are in points, larger with ui_scale: chrome's studio_tabs)
}

bool App::tabs_key(const SDL_KeyboardEvent& k) {
    const bool cmd = k.mod & kPrimaryMod, shift = k.mod & SDL_KMOD_SHIFT, ctrl = k.mod & SDL_KMOD_CTRL;
    if (ctrl && k.key == SDLK_TAB) {
        tab_step(shift ? -1 : 1);
        return true;
    }
    if (ctrl && (k.key == SDLK_PAGEDOWN || k.key == SDLK_PAGEUP)) {
        tab_step(k.key == SDLK_PAGEDOWN ? 1 : -1);
        return true;
    }
    if (!cmd) return false;
    // (The bracket keys by where they are: with Shift held a Mac reports the brace they type.)
    const int bracket = k.scancode == SDL_SCANCODE_LEFTBRACKET || k.key == SDLK_LEFTBRACKET || k.key == SDLK_LEFTBRACE      ? -1
                        : k.scancode == SDL_SCANCODE_RIGHTBRACKET || k.key == SDLK_RIGHTBRACKET || k.key == SDLK_RIGHTBRACE ? 1
                                                                                                                             : 0;
    if (bracket) {
        if (!shift || (k.mod & SDL_KMOD_ALT)) return false;  // (with Option: the tab moves, appcommands.cpp)
        tab_step(bracket);
        return true;
    }
    switch (k.key) {
        case SDLK_T:
            if (shift) break;  // (a command's: "Reopen the closed tab")
            tab_new();
            return true;
        case SDLK_W: tab_close(pane_->tab); return true;
        case SDLK_F4:  // (where Vim may have Ctrl+W: closing a tab as browsers do too)
            if (!kCtrlShared || shift) break;
            tab_close(pane_->tab);
            return true;
        default: break;
    }
    if (k.key >= SDLK_1 && k.key <= SDLK_9) {  // the first eight tabs by number; 9 is the last
        const size_t n = static_cast<size_t>(k.key - SDLK_1);
        if (k.key == SDLK_9) tab_show(pane_->docs.size() - 1);
        else if (n < pane_->docs.size()) tab_show(n);
        return true;
    }
    return false;
}

bool App::tabs_mouse_down(const SDL_MouseButtonEvent& b) {
    if (script_sign_click(b)) return true;  // a plugin's sign, where no other is drawn over it: SignClick (applua.cpp)
    if (debug().gutter_click(b)) return true;  // the cell for a breakpoint's dot: one set or taken away (appdebug.cpp)
    if (testing().gutter_click(b)) return true;  // a test's mark: it runs (apptest.cpp)
    if (lsp().lens_click(b)) return true;  // a definition's count of references: they are listed (applsp.cpp)
    if (doctor_tools().click(b)) return true;  // an absent program's Install, in the toolchains' report (appdoctor.cpp)
    if (git().gutter_click(b)) return true;  // a change's mark beside the line numbers, or what it offers (appgit.cpp)
    TabBar& t = *pane_->bar;
    const int bar = tabs_px();
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (!bar || py < pane_->y0 || py >= pane_->y0 + bar || px < pane_->x0 || px >= pane_->x1) return false;
    const int cw = font_->cell_w();
    const int col = static_cast<int>(std::floor(static_cast<double>(px - pane_->x0 - look().edge) / cw)) + t.scroll;
    panel_focus(false);
    lsp().lsp_close(LspFeature::kPopAll);
    dirty_ = true;
    for (size_t i = 0; i < t.spans.size() && i < pane_->docs.size(); ++i) {
        const TabBar::Span& s = t.spans[i];
        if (col < s.x0 || col >= s.x1) continue;
        if (b.button == SDL_BUTTON_MIDDLE || (b.button == SDL_BUTTON_LEFT && col >= s.mark - 1 && col <= s.mark + 1)) {
            tab_close(i);
        } else if (b.button == SDL_BUTTON_RIGHT) {  // its menu: to a window of its own (or back), closed
            tab_show(i);
            const u64 pane = pane_->id, doc = pane_->docs[i]->id;
            std::vector<ContextItem> items;
            items.push_back({"Move to a new window", command_keys("Move the tab to a new window"), [this, pane, doc] { window_tear(pane, doc, false, false, 0, 0); }});
            if (pane_->win) items.push_back({"Move to the first window", command_keys("Move the tab to the first window"), [this] { window_tab_home(); }});
            if (const Doc& of = *pane_->docs[i]; !of.file().empty() && (of.title.empty() || !of.page_of.empty())) {  // (what is a file's)
                const std::string file = full_path(of.file());
                items.push_back({});
                items.push_back({"Copy the path", command_keys("Copy the file's path"), [this, file] { copy_path(file, false); }});
                items.push_back({"Copy the path in the project", command_keys("Copy the file's path in the project"), [this, file] { copy_path(file, true); }});
                items.push_back({"Rename\xE2\x80\xA6", command_keys("Rename the file\xE2\x80\xA6"), [this] { file_rename(); }});
                items.push_back({"Duplicate", command_keys("Duplicate the file"), [this] { file_duplicate(); }});
            }
            if (pane_->docs[i]->term) {
                items.push_back({});
                items.push_back({"Rename the terminal\xE2\x80\xA6", command_keys("Rename the terminal\xE2\x80\xA6"), [this] { term_rename(); }});
            }
            items.push_back({});
            items.push_back({"Close the tab", command_keys("Close the tab"), [this, doc] {
                                 Pane* where = nullptr;
                                 size_t at = 0;
                                 if (find_doc(doc, &where, &at) && where == pane_) tab_close(at);
                             }});
            if (pane_->docs.size() > 1) items.push_back({"Close the other tabs", command_keys("Close the other tabs"), [this] { tabs_close_others(); }});
            items.push_back({"Close all tabs", command_keys("Close all tabs"), [this] { tabs_close_all(); }});
            items.push_back({"Reopen the closed tab", command_keys("Reopen the closed tab"), [this] { tab_reopen(); }});
            plugins().context_open("tab", px, py, std::move(items));
        } else if (b.button == SDL_BUTTON_LEFT) {
            tab_show(i);
            // It may be carried off to another split; with Alt held, all
            // the tabs of this split go together.
            const bool all = SDL_GetModState() & SDL_KMOD_ALT;
            drag_arm(all ? kDragGroup : kDragTab, pane_->docs[i]->id, {}, b.x, b.y);
        }
        return true;
    }
    // Past the last tab: the "+", or a double click on the empty part. A
    // press there that turns into a drag carries the whole group of tabs.
    if (b.button == SDL_BUTTON_LEFT && ((col >= t.plus - 1 && col <= t.plus + 1) || b.clicks == 2)) tab_new();
    else if (b.button == SDL_BUTTON_LEFT) drag_arm(kDragGroup, 0, {}, b.x, b.y);
    return true;
}

// A held tab follows the mouse along the bar: it changes places with a
// neighbour when the mouse is past that neighbour's middle. (Past the
// middle, not merely over it: tabs differ in width, and one that swapped as
// soon as it touched a wider one would swap straight back.)
bool App::tabs_mouse_motion(const SDL_MouseMotionEvent& m) {
    TabBar& t = *pane_->bar;
    const int bar = tabs_px();
    if (!bar) return false;
    const int px = static_cast<int>(m.x * density_), py = static_cast<int>(m.y * density_);
    u64 held = 0;
    bool moving = false;
    if (!tab_held(*pane_, &held, &moving)) {  // over a tab bar, anyone's: not the text's business
        const Pane* over = pane_at(px, py);
        return over && py < over->text_y;
    }
    if (!moving) return true;
    size_t from = 0;
    Pane* where = nullptr;
    if (!find_doc(held, &where, &from) || where != pane_ || from >= t.spans.size()) return true;
    const int cw = font_->cell_w();
    const double col = static_cast<double>(px - pane_->x0 - look().edge) / cw + t.scroll;
    size_t to = from;
    while (to + 1 < t.spans.size() && col >= (t.spans[to + 1].x0 + t.spans[to + 1].x1) * 0.5) ++to;
    while (to > 0 && to <= from && col < (t.spans[to - 1].x0 + t.spans[to - 1].x1) * 0.5) --to;
    if (to != from) {
        tab_move(from, to);
        t.reveal = true;
        // The spans are the last frame's. More mouse movement may arrive
        // before the next one, so they are put in the new order here.
        TabBar::Span moved = t.spans[from];
        t.spans.erase(t.spans.begin() + static_cast<std::ptrdiff_t>(from));
        t.spans.insert(t.spans.begin() + static_cast<std::ptrdiff_t>(to), moved);
        int at = 0;
        for (TabBar::Span& s : t.spans) {
            const int width = s.x1 - s.x0, mark = s.mark - s.x0;
            s.x0 = at;
            s.mark = at + mark;
            s.x1 = at += width;
        }
    }
    return true;
}

// The wheel over the bar slides the tabs, whichever way it turns.
bool App::tabs_wheel(const SDL_MouseWheelEvent& w) {
    TabBar& t = *pane_->bar;
    const int bar = tabs_px();
    if (!bar || mouse_x_ < 0) return false;
    const int px = static_cast<int>(mouse_x_ * density_), py = static_cast<int>(mouse_y_ * density_);
    if (py < pane_->y0 || py >= pane_->y0 + bar || px < pane_->x0 || px >= pane_->x1) return false;
    const float d = std::fabs(w.x) > std::fabs(w.y) ? w.x : -w.y;
    t.scroll = std::clamp(t.scroll + static_cast<int>(std::lround(d * 3)), 0, std::max(0, t.width - t.cols));
    t.drawn = 0;
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- drawing

// What each tab of a split says: the file's name, with its folder when two
// tabs would otherwise read the same.
std::vector<std::string> App::tab_labels(const Pane& p) const {
    std::vector<std::string> labels(p.docs.size());
    for (size_t i = 0; i < p.docs.size(); ++i) {
        const std::string& path = p.docs[i]->ed.path;
        if (!p.docs[i]->title.empty()) {  // a diff, a commit: what it was called when it was made
            labels[i] = p.docs[i]->title;
            continue;
        }
        if (path.empty()) {
            labels[i] = "untitled";
            continue;
        }
        const std::string_view name = name_in(path);
        bool twice = false;
        for (size_t k = 0; k < p.docs.size() && !twice; ++k) twice = k != i && name_in(p.docs[k]->ed.path) == name;
        // (A long one cut to its last columns: that is where names differ.)
        labels[i] = fit_text(!twice ? name : tree_address(path) ? tree_shown(path) : with_folder(path), kMaxLabel, true);
        if (p.docs[i]->gone) labels[i] += " (deleted)";
    }
    return labels;
}

std::string App::tabs_dump() {
    std::string out;
    for (const std::string& l : tab_labels(*pane_)) out += (out.empty() ? "" : " | ") + l;
    return out;
}

// Adds the tab bar to a frame. Its cells are made again only when what
// they show has changed: the files, their names, which have unsaved
// changes, which is in front, the room there is, the font.
void App::tabs_layout(int w, int h, FrameDesc& fd, bool focused) {
    TabBar& t = *pane_->bar;
    (void)h;
    const int bar = tabs_px();
    if (!bar || fd.popup_count >= std::size(fd.popups)) return;
    const int cw = font_->cell_w(), ch = font_->cell_h();
    (void)w;
    const Look lk = look();
    const int pad_x = lk.edge, width = std::max(1, pane_->x1 - pane_->x0 - build_reserve(*pane_));  // (the Run button's room taken)
    const u32 cols = static_cast<u32>(std::max(1, (width - 2 * pad_x) / cw));
    // Whether this split has the keyboard: not while the side panel has it.
    const bool keys = focused && !panel_has_keyboard();

    // One number that changes whenever any of that does.
    auto signature = [&] {
        u64 sig = kFnvStart;
        auto mix = [&](u64 v) { sig = fnv1a_step(sig, v); };
        mix(pane_->docs.size());
        mix(pane_->tab);
        mix(cols);
        mix(font_->generation());
        mix(static_cast<u64>(t.scroll));
        mix(t.reveal);
        mix(static_cast<u64>(t.drop + 1));
        mix(static_cast<u64>(t.hover + 1));
        mix(keys);
        mix(ui_ && studio_on() ? 7 : 3);
        mix(cfg_.host_colors);
        for (const std::shared_ptr<Doc>& d : pane_->docs) {
            if (const std::string host = RemoteFeature::doc_host(*d); !host.empty()) {  // (its machine's colour, which the settings may change)
                float rgb[3] = {};
                remote().host_rgb(host, rgb);
                for (const float f : rgb) mix(static_cast<u64>(f * 255));
            }
            mix(d->id);
            mix(d->ed.modified());
            mix(d->gone);
            mix(std::hash<std::string>{}(d->ed.path));
            mix(std::hash<std::string>{}(d->title));
        }
        return sig;
    };
    if (signature() != t.drawn) {
        Font& font = *font_;
        const std::vector<std::string> labels = tab_labels(*pane_);
        // Where each goes: a space, the icon, a space, the name, a space,
        // the close mark, a space.
        t.spans.resize(pane_->docs.size());
        int at = 0;
        const bool studio = ui_ && studio_on();  // (the labels in the UI face, drawn over the bar: as many columns as they take)
        for (size_t i = 0; i < pane_->docs.size(); ++i) {
            TabBar::Span& s = t.spans[i];
            s.x0 = at;
            const int label_cols = studio ? (ui_->text_w(labels[i], 12.5f) + cw - 1) / cw : static_cast<int>(width_of(labels[i]));
            // (One on another machine: its mark and a space before the name, whatever its colour.)
            s.machine = !RemoteFeature::doc_host(*pane_->docs[i]).empty() && !tree_address(pane_->docs[i]->ed.path);
            s.name = at + (s.machine ? 6 : 4);
            s.mark = s.name + label_cols + 1;
            s.x1 = s.mark + 2;
            at = s.x1;
        }
        t.plus = at + 1;
        t.width = at + 3;
        t.cols = static_cast<int>(cols);
        if (t.reveal && pane_->tab < t.spans.size()) {
            // The tab in front, whole, with a little of its neighbours.
            const TabBar::Span& s = t.spans[pane_->tab];
            if (s.x1 + 2 - t.scroll > t.cols) t.scroll = s.x1 + 2 - t.cols;
            if (s.x0 - 2 < t.scroll) t.scroll = s.x0 - 2;
        }
        t.reveal = false;
        t.scroll = std::clamp(t.scroll, 0, std::max(0, t.width - t.cols));

        TextBox& box = t.box;
        box.resize(cols, 1);
        const bool nerd = font.has(0xE5FF) && font.has(0xE61D);  // the font brings file icons of its own
        auto cell = [&](int col) -> u32* {
            const int c = col - t.scroll;
            return c >= 0 && c < static_cast<int>(cols) ? box.cells.data() + c : nullptr;
        };
        auto text = [&](int col, std::string_view s, u32 ink, u32 style) {
            // (A name partly scrolled off the left starts at its first
            // character that shows.)
            const u8* p = reinterpret_cast<const u8*>(s.data());
            size_t i = 0;
            int c = col - t.scroll;
            while (c < 0 && i < s.size()) {
                const Decoded d = decode_utf8(p + i, s.size() - i);
                i += d.len;
                c += static_cast<int>(cp_width(d.cp));
            }
            if (c >= 0 && c < static_cast<int>(cols)) box.put(font, 0, static_cast<u32>(c), s.substr(i), ink, style);
        };
        // The tabs on other machines: each machine's colour behind their
        // icons (remote.host_colors), the bar's tones from 1 (seven machines
        // in one split have one each; more share the last).
        std::vector<std::string> hosts;
        auto tone_of = [&](const Doc& d) -> u32 {
            const std::string host = RemoteFeature::doc_host(d);
            float rgb[3];
            if (host.empty() || !remote().host_rgb(host, rgb)) return 0;
            auto it = std::ranges::find(hosts, host);
            if (it == hosts.end()) {
                if (hosts.size() < 7) hosts.push_back(host);
                it = hosts.end() - 1;
                const size_t k = static_cast<size_t>(it - hosts.begin()) + 1;
                for (int c = 0; c < 3; ++c) t.tones[k][c] = theme_.bg[c] + (rgb[c] - theme_.bg[c]) * 0.55f;
                t.tones[k][3] = 1;
            }
            return static_cast<u32>(it - hosts.begin()) + 1;
        };
        for (size_t i = 0; i < pane_->docs.size() && !studio; ++i) {
            const TabBar::Span& s = t.spans[i];
            if (s.x1 <= t.scroll || s.x0 - t.scroll >= static_cast<int>(cols)) continue;
            const bool front = i == pane_->tab, changed = pane_->docs[i]->ed.modified();
            const FileIcon ic = file_icon(name_in(pane_->docs[i]->title.empty() ? pane_->docs[i]->ed.path : pane_->docs[i]->title), false, false);
            if (u32* a = cell(s.x0 + 1), *b = cell(s.x0 + 2); a && b) {
                if (nerd) {
                    *a = (font.glyph(ic.nerd) & (Font::kWide - 1)) | (ic.ink << kCellInkShift);
                } else {
                    const u32 slot = font.icon(ic.drawn);
                    *a = slot | (ic.ink << kCellInkShift);
                    *b = (slot + 1) | (ic.ink << kCellInkShift);
                }
            }
            // (The tab in front is strong in the split that has the keyboard
            // and muted, like the others, in the rest: that is how to tell
            // which one has it.)
            const Ink name = front && keys ? ink::kStrong : ink::kMuted;
            if (s.machine) text(s.x0 + 4, font.has(0x21C4) ? "\xE2\x87\x84" : "@", ink::kText.ink, 0);
            text(s.name, labels[i], name.ink, name.style);
            // A file with unsaved changes shows a dot; the tab in front and
            // the one under the mouse show the cross that closes them.
            const bool under = static_cast<int>(i) == t.hover;
            if (changed) text(s.mark, "\xE2\x97\x8F", kInkAccent, 0);
            else if (front || under) text(s.mark, "\xC3\x97", kInkMuted, 0);
            if (front || under)
                for (int c = s.x0; c < s.x1; ++c)
                    if (u32* p = cell(c)) *p |= front ? kCellSelected : kCellHover;
            if (const u32 tone = tone_of(*pane_->docs[i]))
                for (int c = s.x0; c < s.x0 + 3; ++c)
                    if (u32* p = cell(c)) *p = (*p & ~(kCellHover | kCellDecoMask)) | kCellSelected | (tone << kCellDecoShift);
        }
        if (!studio) text(t.plus, "+", kInkMuted, 0);
        if (!studio && t.hover == static_cast<int>(t.spans.size()))
            for (int c = t.plus - 1; c <= t.plus + 1; ++c)
                if (u32* p = cell(c)) *p |= kCellHover;
        // Where a tab being dragged in from another split would go.
        if (t.drop >= 0) {
            const int mark = static_cast<size_t>(t.drop) < t.spans.size() ? t.spans[static_cast<size_t>(t.drop)].x0 : (t.spans.empty() ? 0 : t.spans.back().x1);
            text(mark, "\xE2\x94\x82", kInkAccent, 0);
        }
        // A mark at either end says there are more tabs that way.
        if (t.scroll > 0) put(box, font, 0, 0, "\xE2\x80\xB9", ink::kMuted);
        if (t.width - t.scroll > static_cast<int>(cols)) put(box, font, 0, cols - 1, "\xE2\x80\xBA", ink::kMuted);

        t.drawn = signature();  // (after the scroll was settled: it is part of it)
    }

    Popup& p = fd.popups[fd.popup_count++];
    p.x = pane_->x0;
    p.y = pane_->y0;
    p.w = std::max(1, pane_->x1 - pane_->x0);  // (all of it: the Run button, if it is here, is drawn over its end)
    p.h = std::min(bar, pane_->y1 - pane_->y0);
    p.pad_x = pad_x;
    p.pad_y = (bar - ch) / 2;
    p.cols = t.box.cols;
    p.rows = t.box.rows;
    p.cells = t.box.cells.data();
    paint_sites(p, t.box);
    {
        const PaintPart part = part_in(PaintPart::kTabBar);
        const PaintRect whole{pane_->x0, pane_->y0, pane_->x1, pane_->y0 + bar};
        auto col_x = [&](int col) { return pane_->x0 + pad_x + (col - t.scroll) * cw; };
        paint_ground(fd, part, whole, "tab bar");
        for (size_t i = 0; i < t.spans.size() && i < pane_->docs.size(); ++i) {
            const TabBar::Span& s = t.spans[i];
            const Doc& d = *pane_->docs[i];
            paint_hit(fd, part, {col_x(s.x0), pane_->y0, col_x(s.x1), pane_->y0 + bar}, "tab", d.title.empty() ? std::string_view(d.ed.path).substr(d.ed.path.find_last_of('/') + 1) : std::string_view(d.title), whole);
            paint_hit(fd, part, {col_x(s.mark - 1), pane_->y0, col_x(s.mark + 2), pane_->y0 + bar}, "close", {}, whole);
        }
        paint_hit(fd, part, {col_x(t.plus - 1), pane_->y0, col_x(t.plus + 2), pane_->y0 + bar}, "new tab", {}, whole);
    }
    p.border_px = 0;
    p.sel = theme_.bg;  // the tab in front is the colour of the text under it
    p.tones = &t.tones[0][0];
    if (ui_ && studio_on()) {
        studio_tabs(fd, focused, keys);
        return;
    }
    // Each lit tab is a rounded box, a little taller than its letters and
    // with a gap to the next. (Not reaching out into the margin, as a lit
    // row does: a tab has blank cells of its own either side.) And once text
    // has slid up under the bar, the bar casts a shadow on it.
    if (lk.pill > 0) {
        p.pill = lk.pill;
        p.pill_dy = -std::max(0.0f, static_cast<float>(p.pad_y) - std::round(2 * scale_));
        p.pill_dx = std::round(1.5f * scale_);
    }
    if (lk.shadow > 0 && pane_->scroll_y > 0) {
        p.shadow = std::round(lk.shadow * 0.5f);
        p.shadow_dy = std::round(p.shadow * 0.3f);
        p.shadow_alpha = 0.8f * static_cast<float>(std::min(1.0, pane_->scroll_y / (2.0 * ch)));
        p.clip[0] = pane_->x0, p.clip[1] = pane_->y0, p.clip[2] = pane_->x1, p.clip[3] = pane_->y1;
    }
}

// ---------------------------------------------------------------- line numbers

// Room for the number of the last line, and never fewer than three digits,
// so that the text does not shift about in a short file.
//
// After the numbers a cell, blank but for git's bar beside a line changed
// since the last commit; before them the column of signs (a breakpoint and
// where the program stopped, a test's mark, a fold, a fix the language
// server has, a plugin's sign, CubeMX's USER CODE), which takes no room in
// a file that has never had one (editor.quiet_gutter): half a cell of margin
// stands in its place. Once a sign has been drawn beside one of its lines
// (gutter_layout), the file keeps the column until its tab is closed, so
// what comes and goes as it is typed (a fix offered for the line being
// written) moves the text once, not at every key. A click there still sets
// a breakpoint (gutter_line: the gutter's first cell).
bool App::gutter_signs(const Doc& d) const { return !cfg_.quiet_gutter || d.gutter_signs; }

int App::gutter_px() const {
    if (!cfg_.line_numbers || !font_ || focus_mode_ || pane_->doc->no_numbers) return 0;
    u32 digits = 1;
    for (u64 n = pane_->doc->ed.buf.line_count(); n >= 10; n /= 10) ++digits;
    const int cw = text_cw();
    const bool signs = gutter_signs(*pane_->doc);
    // (The column of signs, or half a cell; the numbers; git's cell; with blame on, a column for it on the left, and before it each line's time, where a profile timed the lines.)
    return static_cast<int>(std::max<u32>(digits, 3) + 1 + (signs ? 1 : 0) + (pane_->doc->gutter_debug ? 1 : 0) + (blame_shown(*pane_->doc) ? kBlameCols : 0) + (const_cast<App*>(this)->profiling().prof_line_times(*pane_->doc) ? ProfileFeature::kTimeCols : 0)) * cw + (signs ? 0 : cw / 4 * 2);  // (an even number of pixels: whole points on a Retina screen)
}

// The numbers are a grid one cell row taller than the text area, moved up by
// the same part of a row as the text is scrolled by, so the two stay level.
void App::gutter_layout(int w, int h, FrameDesc& fd) {
    TabBar& t = *pane_->bar;
    (void)w;
    const int gw = pane_->text_x - pane_->x0;
    (void)h;
    if (gw <= 0 || pane_->y1 <= pane_->text_y || fd.popup_count >= std::size(fd.popups)) return;
    const i64 cw = text_cw(), ch = text_ch();
    const i64 sy = std::llround(pane_->scroll_y);
    const i64 first = sy >= 0 ? sy / ch : -((-sy + ch - 1) / ch);  // before line 0 while the view is pulled down
    const u32 cols = static_cast<u32>(std::max<i64>(2, gw / cw)), rows = static_cast<u32>((pane_->y1 - pane_->text_y) / ch + 2);
    const u64 lines = pane_->doc->ed.buf.line_count();
    TextBox& box = t.gutter;
    const Doc& doc = *pane_->doc;
    const bool signs = gutter_signs(doc);  // (the column of signs, first: gutter_px)
    // Blame is shown only while it is the blame of the text as it is.
    const bool shown = blame_shown(doc);
    const GitBlame* blame = shown && doc.blame && doc.blame_rev == doc.ed.revision() ? doc.blame.get() : nullptr;
    const u64 timed = profiling().prof_line_gen(doc);           // (each line's time beside it, as line_profiler had it; 0: none)
    const bool relative = cfg_.relative_numbers && cfg_.modal;  // (counts for j and k are Vim's)
    const Folds* folds = folds_on();  // (lines folded away: each row's line from the map)
    const Wrap* wrap = wrap_on();     // (lines wrapped: the map has a line's rows, its first numbered)
    auto line_at = [&](i64 row) -> i64 {
        if (row < 0) return row;
        if (wrap) return static_cast<u64>(row) < wrap->rows() ? static_cast<i64>(wrap->line_at(static_cast<u64>(row))) : static_cast<i64>(doc.ed.buf.line_count());
        return !folds ? row : static_cast<i64>(folds->line_at(static_cast<u64>(row)));
    };
    auto row_at = [&](u64 line) -> i64 { return static_cast<i64>(wrap ? wrap->row_of(line) : folds ? folds->row_of(line) : line); };
    auto shown_at = [&](u64 line) -> i64 { return static_cast<i64>(folds ? folds->row_of(line) : line); };  // (lines on show: what j and k count)
    const u64 git_key = (((((doc.id * 1000003 + doc.hunks_gen) * 1000003 + doc.blame_gen) * 4 + (shown ? 2 : 0) + (blame ? 1 : 0)) * 2 + (relative ? 1 : 0)) ^ debug_gen_ * 0x9E3779B97F4A7C15ull ^ lsp().marks_gen() * 0xC2B2AE3D27D4EB4Full) +
                        (folds ? (folds->generation() + doc.ed.revision()) * 0x632BE59BD9B4E019ull : 0) + testing().shown_gen() * 0x2545F4914F6CDD1Dull + bookmarks().gen() * 0x8CB92BA72F3D8DD7ull + code_notes().gen() * 0xBF58476D1CE4E5B9ull + script_gutter_gen() * 0xD6E8FEB86659FD93ull + speed().gen(doc) * 0x9E6C63D0876A9A47ull + embedded().cubemx_gutter(doc, ~0ull) * 0xA24BAED4963EE407ull +
                        (wrap ? (wrap->rows() * 31 + wrap->width() + doc.ed.revision()) * 0x9FB21C651E98DF25ull : 0) + (wrap && wrap->look() ? note_live().gen(pane_->id) * 0x8CF92BA72F3D8DD7ull : 0) + timed * 0xD1B54A32D192ED03ull;
    const bool same_rows = first == t.g_first && lines == t.g_lines && font_->generation() == t.g_font && box.cols == cols && box.rows == rows && git_key == t.g_git;
    const FileCoverage* cov = testing().coverage(doc);  // (the lines a run with coverage ran and missed: their numbers coloured)
    if (same_rows && pane_->cur_line != t.g_current && !blame && !relative && !cov) {
        // Only the cursor has gone to another line: the number of the line
        // it left and of the one it is on change colour, nothing else.
        auto ink_row = [&](u64 line, u32 ink) {
            const i64 r = row_at(line) - first;
            if (r < 0 || r >= static_cast<i64>(rows) || line >= lines) return;
            u32* const start = box.cells.data() + static_cast<size_t>(r) * cols;
            u32* c = start + cols - 1;  // (the last cell, with the mark in it, is not a digit)
            for (u64 n = line + 1; n > 0 && c > start; n /= 10) {
                --c;
                *c = (*c & ~(0x1Fu << kCellInkShift)) | ink;
            }
        };
        ink_row(t.g_current, kInkMuted << kCellInkShift);
        ink_row(pane_->cur_line, 0);
        t.g_current = pane_->cur_line;
    } else if (!same_rows || pane_->cur_line != t.g_current) {
        t.g_first = first;
        t.g_current = pane_->cur_line;
        t.g_lines = lines;
        t.g_font = font_->generation();
        t.g_git = git_key;
        box.resize(cols, rows);
        Font& font = *font_;
        const std::vector<GitHunk>& hunks = doc.hunks;
        const i64 today = static_cast<i64>(std::time(nullptr));
        // Relative numbers: the cursor's line's own number starts where the
        // widest number does (as Vim has it), the others end at the right.
        const u64 cur = pane_->cur_line;
        u32 widest = 1;
        for (u64 n = lines; n >= 10; n /= 10) ++widest;
        widest = std::max<u32>(widest, 3);
        for (u32 r = 0; r < rows; ++r) {
            const i64 line = line_at(first + r);
            if (line < 0 || static_cast<u64>(line) >= lines) continue;
            const u64 at = static_cast<u64>(line);
            const bool head = !wrap || (wrap->look() ? first + r == static_cast<i64>(wrap->row_of(at)) : wrap->start_col(first + r) == 0);  // (a wrapped line's first row: its number)
            // In that last cell, a bar beside lines added or changed since
            // the last commit (beside each of a wrapped line's rows), and a
            // dash where lines were taken out.
            if (!hunks.empty()) {
                auto it = std::upper_bound(hunks.begin(), hunks.end(), at, [](u64 l, const GitHunk& k) { return l < k.line; });
                u32 mark = 0;
                // (Lines taken from the very end are marked under the last line, by its last row.)
                if (at + 1 == lines && hunks.back().kind == GitHunk::kDeleted && hunks.back().line >= lines && (!wrap || wrap->end_col(first + r) == ~0u))
                    mark = (font.glyph(0x2581) & (Font::kWide - 1)) | (kInkDiagnostic << kCellInkShift);
                if (it != hunks.begin()) {
                    const GitHunk& k = *std::prev(it);
                    // (A change that is staged as it is: a thinner bar, and a
                    // removal staged, in the quiet ink.)
                    if (k.kind == GitHunk::kDeleted && k.line == at) {
                        if (head) mark = (font.glyph(0x2594) & (Font::kWide - 1)) | ((k.staged ? kInkMuted : kInkDiagnostic) << kCellInkShift);
                    } else if (k.kind != GitHunk::kDeleted && at < u64(k.line) + k.count) {
                        mark = (font.glyph(k.staged ? 0x258F : 0x258E) & (Font::kWide - 1)) | ((k.kind == GitHunk::kAdded ? kInkAdded : kInkChanged) << kCellInkShift);
                    }
                }
                if (mark) box.cells[static_cast<size_t>(r + 1) * cols - 1] = mark;
            } else if (at < doc.line_signs.size() && doc.line_signs[at]) {  // (a diff tab's line of code added, or taken away)
                box.cells[static_cast<size_t>(r + 1) * cols - 1] = (font.glyph(0x258E) & (Font::kWide - 1)) | ((doc.line_signs[at] == 1 ? kInkAdded : kInkDiagnostic) << kCellInkShift);
            }
            if (!head) continue;  // (a wrapped line's later row: no number)
            // Digits are their own glyph slots; the cursor's line stands out.
            u32 ink = static_cast<u64>(line) == pane_->cur_line ? 0 : kInkMuted << kCellInkShift;
            if (cov && !cov->heat.empty()) {  // (a fault located: how suspect each line is; a test's own lines)
                const u32 n = static_cast<u32>(line) + 1;
                if (const auto at_n = std::ranges::lower_bound(cov->hit, n); at_n != cov->hit.end() && *at_n == n) {
                    const u8 level = cov->heat[static_cast<size_t>(at_n - cov->hit.begin())];
                    ink = (level == 4 ? kInkAccent : level == 3 ? kInkDiagnostic : level == 2 ? kInkDiagnostic + 1 : kInkDiagnostic + 2) << kCellInkShift;
                }
            } else if (cov) {
                const u32 n = static_cast<u32>(line) + 1;
                if (std::ranges::binary_search(cov->hit, n)) ink = kInkAdded << kCellInkShift;
                else if (std::ranges::binary_search(cov->missed, n)) ink = kInkDiagnostic << kCellInkShift;
            }
            u32* const row = box.cells.data() + static_cast<size_t>(r) * cols;
            u32* end = row + cols - 1;  // the last cell stays blank
            const i64 rel = shown_at(at) - shown_at(cur);  // (in lines on show: a fold counts as one, as j and k take it)
            const u64 number = !relative || at == cur ? at + 1 : static_cast<u64>(rel < 0 ? -rel : rel);
            if (relative && at == cur) {
                u32 digits = 1;
                for (u64 n = number; n >= 10; n /= 10) ++digits;
                if (cols > widest + 1 && digits <= widest) end = row + (cols - 1 - widest) + digits;
            }
            for (u64 n = number; n > 0 && end > row; n /= 10) *--end = static_cast<u32>('0' + n % 10) | ink;
            const u32 sign = gutter_sign(doc, at, font);
            if (sign && signs) row[0] = sign;
            else if (sign && !doc.gutter_signs) {  // (its column is made from the next frame on, and kept: gutter_px)
                pane_->doc->gutter_signs = true;
                dirty_ = true;
            }
            if (const u32 bug = testing().gutter_debug(doc, at); bug && doc.gutter_debug) row[signs ? 1 : 0] = bug;  // (its own column, made and kept as that of the signs is)
            else if (bug) pane_->doc->gutter_debug = pane_->doc->gutter_signs = true, dirty_ = true;
            // The line's time (line_profiler's), at the right of its column.
            const u32 marks = (signs ? 1 : 0) + (doc.gutter_debug ? 1 : 0);
            if (timed && cols > ProfileFeature::kTimeCols + marks) {
                u32 heat = 0;
                if (const std::string time = profiling().prof_line_time(doc, at, &heat); !time.empty()) {
                    TextBox cell;
                    cell.resize(ProfileFeature::kTimeCols - 1, 1);
                    const u32 need = width_of(time);
                    cell.put(font, 0, need < ProfileFeature::kTimeCols - 1 ? ProfileFeature::kTimeCols - 1 - need : 0, time, heat);
                    std::ranges::copy(cell.cells, row + marks);
                }
            }
            // Blame: who and when, on the first line of each run of lines
            // from one commit (and on the top row, whatever it is).
            if (blame && static_cast<u64>(line) < blame->lines.size() && cols > kBlameCols) {
                const u32 which = blame->lines[static_cast<size_t>(line)];
                if (r == 0 || line == 0 || blame->lines[static_cast<size_t>(line) - 1] != which) {
                    const GitBlame::Commit& c = blame->commits[which];
                    std::string who = c.time ? c.hash.substr(0, 7) + " " + c.author : std::string("\xC2\xB7 not committed");
                    TextBox cell;  // (cut to the column's width)
                    cell.resize(kBlameCols - 2, 1);
                    const u32 end_col = cell.put(font, 0, 0, who, kInkMuted);
                    if (c.time) {
                        const std::string age = ago_text(today - c.time);
                        const u32 need = width_of(age);
                        if (need + 2 <= kBlameCols - 2) {
                            // (at the column's right; a long name gives way to it)
                            const u32 start = kBlameCols - 2 - need;
                            (void)end_col;
                            for (u32 k = start > 0 ? start - 1 : 0; k < kBlameCols - 2; ++k) cell.cells[k] = 0;
                            cell.put(font, 0, start, age, kInkMuted);
                        }
                    }
                    std::copy(cell.cells.begin(), cell.cells.end(), box.cells.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(r) * cols + marks + (timed ? ProfileFeature::kTimeCols : 0)));
                }
            }
        }
    }
    Popup& p = fd.popups[fd.popup_count++];
    p.x = pane_->x0;
    p.y = pane_->text_y;
    p.w = gw;
    p.h = pane_->y1 - pane_->text_y;
    p.pad_x = gw - static_cast<int>(cols * cw);
    p.pad_y = -static_cast<int>(sy - first * ch);
    p.cols = cols;
    p.rows = rows;
    p.cells = box.cells.data();
    paint_sites(p, box);
    paint_hit(fd, part_in(PaintPart::kText), {p.x, p.y, p.x + p.w, p.y + p.h}, "line numbers");
    // (A breakpoint set or taken away: DebugFeature::gutter_click. Nothing is drawn there until there is one.)
    if (gutter_px() && !pane_->doc->ed.path.empty() && !pane_->doc->drawn_over()) paint_hit(fd, part_in(PaintPart::kTabBar), {p.x, p.y, p.x + static_cast<int>(cw) + look().edge, p.y + p.h}, "breakpoint column", {}, {p.x, p.y, p.x + p.w, p.y + p.h});
    p.border_px = 0;
    p.bg = theme_.bg;
    p.font = pane_->font;  // (a zoomed split's: in its font, its rows the text's)
    // Once text has slid left under the numbers, they cast a shadow on it.
    const Look lk = look();
    if (lk.shadow > 0 && pane_->scroll_x > 0) {
        p.shadow = std::round(lk.shadow * 0.5f);
        p.shadow_dx = std::round(p.shadow * 0.3f);
        p.shadow_alpha = 0.8f * static_cast<float>(std::min(1.0, pane_->scroll_x / (2.0 * static_cast<double>(cw))));
        p.clip[0] = pane_->x0, p.clip[1] = pane_->text_y, p.clip[2] = pane_->x1, p.clip[3] = pane_->y1;
    }
}

// The sign beside a line of the split in front, 0 for none: the first there
// is of these. *script: it is a plugin's, whose click is SignClick (a click
// is for what is drawn: script_sign_click).
u32 App::gutter_sign(const Doc& doc, u64 line, Font& font, bool* script) {
    if (script) *script = false;
    if (const u32 mark = debug().gutter(doc, line)) return mark;                // a breakpoint, or where the program has stopped
    if (const u32 test = testing().gutter(doc, line)) return test;              // a test defined here, as its last run went
    if (const u32 star = bookmarks().gutter(doc, line, font)) return star;      // a bookmark
    if (const u32 noted = code_notes().gutter(doc, line, font)) return noted;   // a comment that is in a note
    if (const Folds* folds = folds_on(); folds && folds->header(line)) return (font.glyph(0x203A) & (Font::kWide - 1)) | (kInkAccent << kCellInkShift);  // lines folded under it
    if (const u32 fix = lsp().lsp_gutter(doc, line)) return fix;                // a problem the language server has a fix for
    if (const u32 slow = speed().gutter(doc, line)) return slow;                // a loop not vectorized whole, a field that shares a cache line
    if (const u32 plug = script_gutter(doc, line)) {                            // a plugin's sign (blit.mark)
        if (script) *script = true;
        return plug;
    }
    return embedded().cubemx_gutter(doc, line);  // a line of CubeMX's USER CODE blocks (appemb.cpp)
}

// For the tests: "marks LINE:COL-COL=KIND ... | notes LINE:TEXT ... | signs ROW ...", each
// from 1, the kinds as grid.hpp has them (1 an error's underline).
void App::line_marks_read(const FrameDesc& fd) {
    const GridSpec& g = fd.views[focus_view_].grid;
    std::string& out = *line_marks_to_;
    out = "marks";
    for (const GridDeco& m : g.decos) out += " " + std::to_string(m.line + 1) + ":" + std::to_string(m.col0 + 1) + "-" + std::to_string(m.col1) + "=" + std::to_string(m.kind);
    out += " | notes";
    for (const GridNote& n : g.notes) {
        if (n.row >= 0) continue;  // (the scroll bar's)
        out += " " + std::to_string(n.line + 1) + ":";
        for (u32 i = 0; i < n.count; ++i)
            if (const u32 slot = n.cells[i] & (Font::kWide - 1); slot) out += slot < Font::kFaces * 128 ? static_cast<char>(slot & 127) : '#';
    }
    if (const u32 boxes = lsp().lsp_popups_open()) out += " | boxes " + std::to_string(boxes);
    out += " | signs";
    if (const auto& bar = pane_->bar; bar && pane_->doc->gutter_signs && gutter_px())
        for (u32 r = 0; r < bar->gutter.rows; ++r)
            if (bar->gutter.cells[static_cast<size_t>(r) * bar->gutter.cols]) out += " " + std::to_string(r + 1);
}

std::string App::line_marks_dump() {
    std::string said;
    line_marks_to_ = &said;
    frame();
    line_marks_to_ = nullptr;
    return said;
}

// For the tests: the line numbers of the split in front as last drawn, a
// row each: its number (none on a wrapped line's later rows), then its
// change mark (+ added, ~ changed, - lines taken out), or "." for neither.
std::string App::gutter_dump() {
    if (gutter_px() == 0) return "gutter none";  // (none drawn: the box is the last one's)
    const TextBox& box = pane_->bar->gutter;
    std::string out = "gutter";
    // (Each line's time, where the profile shown has them: "7(312ms!)", with
    // ! where it is most of its function's and * where it is much of it.)
    const bool timed = profiling().prof_line_times(*pane_->doc);
    const u32 time0 = (gutter_signs(*pane_->doc) ? 1 : 0) + (pane_->doc->gutter_debug ? 1 : 0), time1 = timed ? time0 + ProfileFeature::kTimeCols : time0;
    for (u32 r = 0; r < box.rows; ++r) {
        const u32* row = box.cells.data() + static_cast<size_t>(r) * box.cols;
        std::string one, time;
        u32 heat = 0;
        for (u32 c = time0; c < time1 && c < box.cols; ++c)
            if (const u32 ch = row[c] & (Font::kWide - 1); ch && ch != ' ') time += ch < 0x80 ? static_cast<char>(ch) : 'u', heat = (row[c] >> kCellInkShift) & 0x1F;
        for (u32 c = time1; c + 1 < box.cols; ++c)
            if (const u32 ch = row[c] & (Font::kWide - 1); ch >= '0' && ch <= '9') one += static_cast<char>(ch);
        if (const u32 mark = row[box.cols - 1]) {
            const u32 ink = (mark >> kCellInkShift) & 0x1F;
            one += ink == kInkAdded ? '+' : ink == kInkChanged ? '~' : '-';
        }
        if (!time.empty()) one += "(" + time + (heat == kInkDiagnostic ? "!" : heat == kInkDiagnostic + 1 ? "*" : "") + ")";
        out += " " + (one.empty() ? std::string(".") : one);
    }
    return out;
}

// A tab that was to show a file's text given to `fresh` in its place (a
// capture's waves, another machine's table): another split showing that
// text too lets it go (such a tab is shown in one split).
bool App::doc_in_place(Pane* in, size_t in_at, std::shared_ptr<Doc> fresh) {
    const u64 was = in->docs[in_at]->id;
    Pane* const focused = pane_;
    for (bool again = true; again;) {
        again = false;
        // (Closing the view may remove its split: looked for again from the start.)
        for (size_t k = 0; k < panes_.size() && !again; ++k) {
            Pane* const p = panes_[k].get();
            for (size_t i = 0; p != in && i < p->docs.size(); ++i)
                if (p->docs[i]->id == was) {
                    pane_ = p;
                    tab_close(i, true);
                    again = true;
                    break;
                }
        }
    }
    pane_ = std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == focused; }) ? focused : in;
    Doc* const old = in->docs[in_at].get();
    const bool front = in->doc == old;
    forget_doc(old);
    in->docs[in_at] = std::move(fresh);
    if (front) {
        in->doc = in->docs[in_at].get();
        in->scroll_x = in->scroll_y = in->target_x = in->target_y = 0;
        in->cache_rev = ~0ull;
    }
    pick_theme();
    dirty_ = true;
    return true;
}

// A plugin's document (blit.doc.new, through the plugins' part): a tab in
// the split in front, a split to the right or below, or the dock.
u64 App::doc_open_where(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus) {
    Pane* const editing = pane_;
    Pane* into = where == "right" ? split_pane(editing, kEdgeRight) : where == "below" ? split_pane(editing, kEdgeBottom) : where == "bottom" ? dock_show(editing) : editing;
    if (!into) into = editing;  // (no room for another split)
    pane_ = into;
    Doc* d = add_doc(into->docs.empty() ? 0 : into->tab + 1);
    d->title = title;
    d->read_only = read_only;
    d->lang = lang;
    d->ed.open_bytes({}, std::string(text));
    d->ed.mark_saved();
    const u64 id = d->id;
    for (size_t i = 0; i < into->docs.size(); ++i)
        if (into->docs[i].get() == d) tab_show(i);
    if (!lang.empty()) start_syntax(0);
    bool editing_still = false;
    for (const std::unique_ptr<Pane>& p : panes_) editing_still |= p.get() == editing;
    focus_pane(focus ? into : editing_still ? editing : panes_.front().get());
    dirty_ = true;
    return id;
}

// Its tab in front (the dock shown again, if it is there and hidden).
bool App::doc_show_tab(u64 id, bool focus) {
    Pane* p = nullptr;
    size_t at = 0;
    if (!find_doc(id, &p, &at)) return false;
    Pane* const editing = pane_;
    pane_ = p;
    tab_show(at);
    focus_pane(focus ? p : editing);
    dirty_ = true;
    return true;
}

// A view's tab, the debugger's or a feature's (by its document's id, which is set when it is
// made) brought to the front; made, beside the one in front, if it is not open.
Doc* App::view_tab(u64& id, const char* title) {
    Pane* p = nullptr;
    size_t at = 0;
    if (Doc* d = id ? find_doc(id, &p, &at) : nullptr) {
        focus_pane(p);
        tab_show(at);
        panel_focus(false);
        return d;
    }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = true;
    d->no_numbers = true;  // (a view, not a file: no line numbers; nor a place and a language in the status bar)
    id = d->id;
    tab_show(std::min(pane_->tab + 1, pane_->docs.size() - 1));  // (a split made for it: its first)
    panel_focus(false);
    return d;
}
// Such a tab given its text, coloured in runs (from off[i] on, style[i]: 3 the
// accent, 4 quieter), its cursor on `line` (where it was, for -1), `col` along it.
void App::view_tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col_at) {
    const u64 was = d.ed.buf.line_of(d.ed.cursor()), col = d.ed.cursor() - d.ed.buf.line_start(was);
    if (!text.empty() && text.back() == '\n') text.pop_back();
    d.measurer = {};  // (it may be reading the text that goes)
    d.ed.open_bytes({}, text);
    d.ed.mark_saved();
    auto h = std::make_unique<Highlights>();
    h->base = 0;
    h->end = text.size();
    h->off = std::move(off);
    h->style = std::move(style);
    h->seal();
    d.marks = std::move(h);
    d.style_bits[3] = kInkAccent << kCellInkShift;
    d.style_bits[4] = kInkMuted << kCellInkShift;
    d.widest_rev = d.indent_rev = ~0ull;
    const u64 to = std::min<u64>(line >= 0 ? static_cast<u64>(line) : was, d.ed.buf.line_count() - 1);
    const u64 start = d.ed.buf.line_start(to);
    d.ed.move_to(std::min<u64>(start + (line >= 0 ? col_at : col), d.ed.line_end(to)), false);
    Pane* where = nullptr;
    find_doc(d.id, &where);
    if (where) {
        where->cache_rev = ~0ull;
        if (where->doc == &d) {
            Pane* const keep = pane_;
            pane_ = where;
            scroll_to_cursor(line >= 0);  // (a line it was sent to: with what follows it in view)
            pane_ = keep;
        }
    }
    ++debug_gen_;
    dirty_ = true;
}

// The text from line `from` on replaced, the rest left as it is, with what
// is selected in it and the view's place. (A console's, which only grows.)
void App::view_tab_tail(Doc& d, u64 from, const std::string& text, const std::vector<u32>& off, const std::vector<u8>& style, i64 line, u64 col) {
    Editor& ed = d.ed;
    const u64 at = ed.buf.line_start(from);
    d.measurer = {};  // (it may be reading the text that goes)
    std::unique_ptr<Highlights> h = std::move(d.marks);
    h->cut(at);
    ed.apply_remote(at, ed.buf.size() - at, text);
    ed.mark_saved();
    for (size_t i = 0; i < off.size(); ++i) {
        h->off.push_back(static_cast<u32>(at - h->base + off[i]));
        h->style.push_back(style[i]);
    }
    h->end = ed.buf.size();
    h->seal();
    d.marks = std::move(h);
    d.widest_rev = d.indent_rev = ~0ull;
    Pane* where = nullptr;
    find_doc(d.id, &where);
    if (where) where->cache_rev = ~0ull;
    if (line >= 0) {
        const u64 to = std::min<u64>(static_cast<u64>(line), ed.buf.line_count() - 1);
        ed.move_to(std::min<u64>(ed.buf.line_start(to) + col, ed.line_end(to)), false);
        if (where && where->doc == &d) {
            Pane* const keep = pane_;
            pane_ = where;
            scroll_to_cursor(true);
            pane_ = keep;
        }
    }
    ++debug_gen_;
    dirty_ = true;
}

BLIT_COMMANDS(Tabs, 600) {
    cmds.sent("Go to the next tab", also({key(SDLK_TAB, kC), key(SDLK_RIGHTBRACKET, kP | kS)}, {key(SDLK_PAGEDOWN, kC)}));
    cmds.sent("Go to the previous tab", also({key(SDLK_TAB, kC | kS), key(SDLK_LEFTBRACKET, kP | kS)}, {key(SDLK_PAGEUP, kC)}));
    cmds.sent("Go to the last tab", {key(SDLK_9, kP)});
    for (int n = 1; n <= 8; ++n) cmds.sent("Go to tab " + std::to_string(n), {key(static_cast<SDL_Keycode>(SDLK_0 + n), kP)});
    // (Keys a MacBook has first: it has no Page Up or Page Down.)
    cmds.own("Move the tab left", {key(SDLK_LEFTBRACKET, kP | kA | kS), key(SDLK_PAGEUP, kC | kS)}, [this] { tab_shift(-1); });
    cmds.own("Move the tab right", {key(SDLK_RIGHTBRACKET, kP | kA | kS), key(SDLK_PAGEDOWN, kC | kS)}, [this] { tab_shift(1); });
    cmds.own("Close the other tabs", {}, [this] { tabs_close_others(); });
    cmds.own("Close all tabs", {}, [this] { tabs_close_all(); });
    cmds.own("Reopen the closed tab", {key(SDLK_T, kP | kS)}, [this] { tab_reopen(); });
    cmds.own("New scratch tab", {}, [this] { tab_new(); });
    cmds.own("Copy the file's path", {}, [this] { copy_path(file_front(), false); });
    cmds.own("Copy the file's path in the project", {}, [this] { copy_path(file_front(), true); });
    cmds.own("Copy the file's path and line", {}, [this] {
        const Editor& ed = pane_->doc->ed;
        copy_path(file_front(), true, ed.path.empty() ? 0 : ed.buf.line_of(ed.cursor()) + 1);  // (a page of a file's has no lines of it)
    });
    cmds.own("Duplicate the file", {}, [this] { file_duplicate(); });
    cmds.own("Rename the file\xE2\x80\xA6", {}, [this] { file_rename(); });
}

}  // namespace blit
