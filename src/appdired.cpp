// "Edit the folder as text": a folder's entries in a tab, a line each, to
// edit as text; saving it does what the edit asks (dired.hpp), once asked.
// The folder is read, and what is asked done, on a thread of their own
// (another machine's through its agent), the tab told when they are done.
#include <algorithm>
#include <thread>

#include "app.hpp"
#include "applua.hpp"
#include "dired.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct DirEdit {
    std::string dir;     // the folder, whole (ssh://... for another machine's)
    DirMarks marks;      // its entries as last read, and the lines they are on now
    bool busy = false;   // read, or being changed, on the worker
};

namespace {

std::string folder_title(const std::string& dir) {
    const std::string name = base_name(dir);
    return (name.empty() ? dir : name) + "/";
}

}  // namespace

// The folder of the file in front (or, a tab with none, the one worked in).
void App::dired_here() {
    const Doc& d = *pane_->doc;
    if (d.dired) return dired_open(parent_of(d.dired->dir));  // (in a folder's tab: the one above it)
    if (!d.ed.path.empty() && d.title.empty()) return dired_open(parent_of(full_path(d.ed.path)));
    const std::string* root = panel_root();
    dired_open(root ? *root : default_workdir());
}

void App::dired_open(const std::string& path) {
    std::string dir = full_path(path);
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    if (fs_kind(dir) == 1) dir = parent_of(dir);
    // A tab on it already: brought to the front.
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->dired && p->docs[i]->dired->dir == dir) {
                focus_pane(p.get());
                tab_show(i);
                return;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = folder_title(dir);
    d->dired = std::make_shared<DirEdit>();
    d->dired->dir = dir;
    tab_show(pane_->tab + 1);
    panel_focus(false);
    dired_read(*d);
}

// The folder read again (on the worker): its text takes the tab's place, as saved.
void App::dired_read(Doc& d) {
    std::shared_ptr<DirEdit> e = d.dired;
    e->busy = true;
    ++dired_busy_;
    const u64 id = d.id;
    copy_threads_.emplace_back([this, e, id] {
        std::string text = dired_text(fs_list(e->dir));
        {
            std::lock_guard lock(later_mu_);
            later_.push_back([this, e, id, text = std::move(text)] {
                --dired_busy_;
                e->busy = false;
                Doc* t = find_doc(id);
                if (!t) return;
                Editor& ed = t->ed;
                const u64 line = ed.buf.line_of(std::min(ed.cursor(), ed.buf.size()));
                ed.open_bytes({}, text);
                e->marks.take(&ed, text);
                ed.mark_saved();
                const u64 last = ed.buf.line_count() ? ed.buf.line_count() - 1 : 0;
                ed.move_to(ed.buf.line_start(std::min(line, last)), false);
                if (t == pane_->doc) vim_attach();
                dirty_ = true;
            });
        }
        post_wake(Wake::kRemote);
    });
}

void App::dired_forget(const Doc& d) {
    if (d.dired) d.dired->marks.let_go();
}

// Saving a folder's tab: what its text asks, said, asked about, and done.
bool App::dired_apply(Doc& d) {
    DirEdit& e = *d.dired;
    if (e.busy) return notify("The folder is still being read"), false;
    std::vector<DirOp> ops;
    std::string why;
    if (!dired_plan(e.marks.where(), d.ed.buf.text(0, d.ed.buf.size()), &ops, &why)) return notify(why, 2), false;
    if (ops.empty()) {
        d.ed.mark_saved();
        dirty_ = true;
        return true;
    }
    std::string what;
    constexpr size_t kNamed = 12;
    for (size_t i = 0; i < ops.size() && i < kNamed; ++i) what += dired_said(ops[i]) + "\n";
    if (ops.size() > kNamed) what += "and " + std::to_string(ops.size() - kNamed) + " more\n";
    if (!confirm(what + "\nin " + e.dir + "?", ops.size() == 1 ? "Do it" : "Do them")) return false;
    std::shared_ptr<DirEdit> held = d.dired;
    held->busy = true;
    ++dired_busy_;
    const u64 id = d.id;
    copy_threads_.emplace_back([this, held, id, ops = std::move(ops)] {
        size_t done = 0;
        std::string failed;
        for (const DirOp& op : ops) {
            if (!dired_do(held->dir, op, &failed)) {
                failed = dired_said(op) + ": " + failed;
                break;
            }
            ++done;
        }
        {
            std::lock_guard lock(later_mu_);
            later_.push_back([this, held, id, done, total = ops.size(), failed] {
                --dired_busy_;
                held->busy = false;
                if (!failed.empty()) notify(failed + (done ? " (" + std::to_string(done) + " of " + std::to_string(total) + " done before it)" : ""), 2);
                else notify(total == 1 ? std::string("Done") : "All " + std::to_string(total) + " done");
                if (Doc* t = find_doc(id)) dired_read(*t);  // (as it is now: what was done, and the rest of the edit gone)
            });
        }
        post_wake(Wake::kRemote);
    });
    return true;
}

// Enter on a line (Cmd+Enter, Ctrl+Enter elsewhere; Enter itself in Vim's
// Normal mode): the file opened, or the folder in this tab, its text as
// saved; with changes not saved, in a tab of its own.
bool App::dired_key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    const bool primary = (k.mod & kPrimaryMod) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_SHIFT));
    bool plain = !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT));
    if (plain) {
        if (!cfg_.modal) return false;  // (Enter types a line break)
        vim_attach();
        const Vim::Mode m = vim_.mode();
        if (m != Vim::kNormal || vim_.awaiting_char() || !vim_.showcmd().empty()) return false;
    }
    if (!plain && !primary) return false;
    Doc& d = *pane_->doc;
    DirEdit& e = *d.dired;
    const u64 line = d.ed.buf.line_of(std::min(d.ed.cursor(), d.ed.buf.size()));
    std::string name = d.ed.buf.text(d.ed.buf.line_start(line), d.ed.line_end(line) - d.ed.buf.line_start(line));
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t' || name.back() == '\r')) name.pop_back();
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(0, 1);
    term_drop_text_ = true;
    if (name.empty()) return true;
    const bool folder = name.ends_with('/');
    const std::string path = e.dir + "/" + (folder ? name.substr(0, name.size() - 1) : name);
    if (fs_kind(path) == 0) return notify("\"" + name + "\" is not there (yet: save to make it)"), true;
    if (!folder) {
        open_path(path.c_str());
        return true;
    }
    if (d.ed.modified()) return dired_open(path), true;
    e.dir = path;
    d.title = folder_title(path);
    dired_read(d);
    return true;
}

}  // namespace blit
