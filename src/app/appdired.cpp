// "Edit the folder as text": a folder's entries in a tab, a line each, to
// edit as text; saving it does what the edit asks (dired.hpp), once asked.
// The folder is read, and what is asked done, on a thread of their own
// (another machine's through its agent), the tab told when they are done.
#include <algorithm>
#include <thread>

#include "appdired.hpp"
#include "dired.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "mainqueue.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"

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
void DiredFeature::here() {
    const Doc& d = *docs_.front_doc();
    if (d.dired) return open(parent_of(d.dired->dir));  // (in a folder's tab: the one above it)
    if (!d.ed.path.empty() && d.title.empty()) return open(parent_of(full_path(d.ed.path)));
    const std::string* root = workspace_.open_folder();
    open(root ? *root : workspace_.default_workdir());
}

void DiredFeature::open(const std::string& path) {
    std::string dir = full_path(path);
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    if (fs_kind(dir) == 1) dir = parent_of(dir);
    // A tab on it already: brought to the front.
    Pane* in = nullptr;
    size_t at = 0;
    if (layout_.tab_where([&](const Doc& t) { return t.dired && t.dired->dir == dir; }, &in, &at)) return layout_.tab_focus_at(in, at);
    Doc* d = docs_.new_doc();
    d->title = folder_title(dir);
    d->dired = std::make_shared<DirEdit>();
    d->dired->dir = dir;
    docs_.show_doc(d->id);
    panels_.panel_focus(false);
    read(*d);
}

// The folder read again (on the worker): its text takes the tab's place, as
// saved. (Not typed in meanwhile: what was typed would go with it.)
void DiredFeature::read(Doc& d) {
    std::shared_ptr<DirEdit> e = d.dired;
    e->busy = d.read_only = true;
    ++busy_;
    const u64 id = d.id;
    session_.copy_thread([this, e, id](std::stop_token stop) {
        std::string text = dired_text(fs_list(e->dir));
        if (stop.stop_requested()) return;  // (blit is going: nobody to show it to)
        tasks_.main_queue().post([this, e, id, text = std::move(text)] {
            --busy_;
            e->busy = false;
            Doc* t = docs_.find_doc(id);
            if (!t) return;
            t->read_only = false;
            Editor& ed = t->ed;
            const u64 line = ed.buf.line_of(std::min(ed.cursor(), ed.buf.size()));
            ed.open_bytes({}, text);
            e->marks.take(&ed, text);
            ed.mark_saved();
            const u64 last = ed.buf.line_count() ? ed.buf.line_count() - 1 : 0;
            ed.move_to(ed.buf.line_start(std::min(line, last)), false);
            if (t == docs_.front_doc()) docs_.vim_attach();
            status_.redraw();
            if (const auto n = then_.extract(id)) n.mapped()();  // (closing its tab, quitting: `t` may be gone after it)
        });
    });
}

bool DiredFeature::applying(const Doc& d) const { return d.dired && d.dired->busy && d.ed.modified(); }

void DiredFeature::when_applied(const Doc& d, std::function<void()> then) { then_[d.id] = std::move(then); }

void DiredFeature::forget(const Doc& d) {
    then_.erase(d.id);
    if (d.dired) d.dired->marks.let_go();
}

// Saving a folder's tab: what its text asks, said, asked about, and done.
bool DiredFeature::apply(Doc& d) {
    DirEdit& e = *d.dired;
    if (e.busy) return status_.notify("The folder is still being read"), false;
    std::vector<DirOp> ops;
    std::string why;
    if (!dired_plan(e.marks.where(), d.ed.buf.text(0, d.ed.buf.size()), &ops, &why)) return status_.notify(why, 2), false;
    if (ops.empty()) {
        e.marks.take(&d.ed, d.ed.buf.text(0, d.ed.buf.size()));  // (each entry goes by the line it is on now)
        d.ed.mark_saved();
        status_.redraw();
        return true;
    }
    std::string what;
    constexpr size_t kNamed = 12;
    for (size_t i = 0; i < ops.size() && i < kNamed; ++i) what += dired_said(ops[i]) + "\n";
    if (ops.size() > kNamed) what += "and " + std::to_string(ops.size() - kNamed) + " more\n";
    if (!status_.confirm(what + "\nin " + e.dir + "?", ops.size() == 1 ? "Do it" : "Do them")) return false;
    std::shared_ptr<DirEdit> held = d.dired;
    held->busy = d.read_only = true;  // (not typed in until it is done)
    ++busy_;
    const u64 id = d.id;
    // (All of it or none, as one change to files: the renames and what is
    // made first, what goes to the Trash last, so that a failure part way
    // puts back all that was done. "Undo the last change to files" takes
    // all of it back, what went to the Trash too.)
    FileTx tx = filetx_trash_last(dired_tx(held->dir, ops));
    std::vector<std::pair<std::string, std::string>> moves;
    for (const FileStep& s : tx.steps)
        if (s.kind == FileStep::kMove) moves.emplace_back(s.path, s.to);
    // (The language servers asked of what is moved first.)
    refactors_.files_moving(moves, [this, held, id, tx = std::move(tx), total = ops.size()] { apply_now(held, id, tx, total); });
    return true;
}

void DiredFeature::apply_now(const std::shared_ptr<DirEdit>& held, u64 id, FileTx todo, size_t total) {
    session_.copy_thread([this, held, id, total, tx = std::move(todo)](std::stop_token stop) mutable {
        std::vector<std::string> failed;
        DirDisk disk;
        const bool ok = !stop.stop_requested() && filetx_run(tx, TxWay::kDo, disk, &failed);
        if (stop.stop_requested() && failed.empty()) failed.push_back("stopped as blit quit");
        std::vector<std::pair<std::string, std::string>> moved;  // (open files renamed: their tabs go by the new names)
        if (ok)
            for (const FileStep& s : tx.steps)
                if (s.kind == FileStep::kMove && !base_name(s.to).starts_with(".blit-trash-")) moved.emplace_back(s.path, s.to);  // (not one moved aside on its way to the Trash)
        tasks_.main_queue().post([this, held, id, ok, total, failed, moved, tx = std::move(tx)]() mutable {
            --busy_;
            held->busy = false;
            if (!moved.empty()) session_.files_renamed(moved);
            if (!ok) status_.notify("Nothing done, as " + std::to_string(failed.size()) + (failed.size() == 1 ? " cannot be: " : " of them cannot be: ") + session_.files_said(failed), 2);
            else status_.notify(total == 1 ? std::string("Done") : "All " + std::to_string(total) + " done");
            if (ok) session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
            if (!ok) then_.erase(id);  // (what waited for it is called off)
            if (Doc* t = docs_.find_doc(id)) {
                if (ok) read(*t);  // (as it is now)
                else t->read_only = false, status_.redraw();  // (nothing was done: what was typed stays, to be put right and saved again)
            }
            if (!moved.empty()) refactors_.files_moved(std::move(moved));  // (the #includes, imports and links that named them follow, once asked)
        });
    });
}

// Enter on a line (Cmd+Enter, Ctrl+Enter elsewhere; Enter itself in Vim's
// Normal mode): the file opened, or the folder in this tab, its text as
// saved; with changes not saved, in a tab of its own.
bool DiredFeature::key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    const bool primary = (k.mod & kPrimaryMod) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_SHIFT));
    bool plain = !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT));
    if (plain) {
        if (!workspace_.config().modal) return false;  // (Enter types a line break)
        docs_.vim_attach();
        if (!input_.vim_normal_bare()) return false;
    }
    if (!plain && !primary) return false;
    Doc& d = *docs_.front_doc();
    DirEdit& e = *d.dired;
    if (e.busy) {  // (the lines are another folder's still, or are about to be renamed)
        panels_.key_taken();
        return status_.notify("The folder is still being read"), true;
    }
    const u64 line = d.ed.buf.line_of(std::min(d.ed.cursor(), d.ed.buf.size()));
    std::string name = d.ed.buf.text(d.ed.buf.line_start(line), d.ed.line_end(line) - d.ed.buf.line_start(line));
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t' || name.back() == '\r')) name.pop_back();
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(0, 1);
    panels_.key_taken();
    if (name.empty()) return true;
    const bool folder = name.ends_with('/');
    const std::string path = e.dir + "/" + (folder ? name.substr(0, name.size() - 1) : name);
    if (fs_kind(path) == 0) return status_.notify("\"" + name + "\" is not there (yet: save to make it)"), true;
    if (!folder) {
        docs_.open_file(path);
        return true;
    }
    if (d.ed.modified()) return open(path), true;
    e.dir = path;
    d.title = folder_title(path);
    read(d);
    return true;
}

}  // namespace blit
