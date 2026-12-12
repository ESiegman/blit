// "Edit the folder as text": a folder's entries in a tab, a line each, to
// edit as text; saving it does what the edit asks (dired.hpp), once asked.
// The folder is read, and what is asked done, on a thread of their own
// (another machine's through its agent), the tab told when they are done.
#include <algorithm>
#include <thread>

#include "app.hpp"
#include "scripthooks.hpp"
#include "dired.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "pyimports.hpp"
#include "remote.hpp"
#include "vim.hpp"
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
    copy_thread([this, e, id](std::stop_token stop) {
        std::string text = dired_text(fs_list(e->dir));
        if (stop.stop_requested()) return;  // (blit is going: nobody to show it to)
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

// A Python project's folder, for a folder in it: the nearest one up with
// pyproject.toml, setup.py, setup.cfg or .git; else the one its packages
// (folders with __init__.py) are in.
static std::string python_project_root(const std::string& dir) {
    std::string d = dir;
    while (d.size() > 1 && d.back() == '/') d.pop_back();
    for (std::string at = d; !at.empty();) {
        for (const char* mark : {"/pyproject.toml", "/setup.py", "/setup.cfg", "/.git"})
            if (fs_kind(at + mark) != 0) return at;
        const size_t slash = at.rfind('/');
        if (slash == std::string::npos || slash == 0) break;
        at.resize(slash);
    }
    while (fs_kind(d + "/__init__.py") != 0 && d.rfind('/') > 0) d.resize(d.rfind('/'));
    return d;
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
    // (A Python module renamed: its imports in the project's other modules
    // follow, once asked. The project's root: its Python's, else the folder worked in.)
    std::string py_root;
    if (!is_remote(e.dir)) {
        if (const std::optional<PyFound> py = py_known(e.dir); py && !py->root.empty()) py_root = py->root;
        else py_root = python_project_root(e.dir);
    }
    copy_thread([this, held, id, ops = std::move(ops), py_root](std::stop_token stop) {
        size_t done = 0;
        std::string failed;
        for (const DirOp& op : ops) {
            if (stop.stop_requested()) {  // (blit is going: the rest not done)
                failed = "stopped as blit quit";
                break;
            }
            if (!dired_do(held->dir, op, &failed)) {
                failed = dired_said(op) + ": " + failed;
                break;
            }
            ++done;
        }
        {  // (Open files renamed: their tabs go by the new names, before the watcher tells of the old ones gone.)
            std::vector<std::pair<std::string, std::string>> moved;
            for (size_t i = 0; i < done; ++i)
                if (ops[i].kind == DirOp::kRename) {
                    auto full = [&](std::string name) {
                        while (!name.empty() && name.back() == '/') name.pop_back();
                        return held->dir + (held->dir.ends_with('/') ? "" : "/") + name;
                    };
                    moved.emplace_back(full(ops[i].from), full(ops[i].to));
                }
            if (!moved.empty()) {
                std::lock_guard lock(later_mu_);
                later_.push_back([this, moved] {
                    for (const auto& [from, to] : moved) renamed_on_disk(from, to);
                    watch_files();  // (watched by their new names)
                });
                post_wake(Wake::kRemote);
            }
        }
        std::shared_ptr<LspWorkspaceEdit> imports;
        if (failed.empty() && !py_root.empty()) imports = py_renamed_imports(py_root, held->dir, ops);
        {
            std::lock_guard lock(later_mu_);
            later_.push_back([this, held, id, done, total = ops.size(), failed, imports] {
                --dired_busy_;
                held->busy = false;
                if (!failed.empty()) notify(failed + (done ? " (" + std::to_string(done) + " of " + std::to_string(total) + " done before it)" : ""), 2);
                else notify(total == 1 ? std::string("Done") : "All " + std::to_string(total) + " done");
                if (Doc* t = find_doc(id)) dired_read(*t);  // (as it is now: what was done, and the rest of the edit gone)
                if (imports && !imports->empty()) py_offer_imports(imports);
            });
        }
        post_wake(Wake::kRemote);
    });
    return true;
}

// The imports of the Python modules renamed (in `dir`, under the project's
// `root`) in the project's other .py files (not a venv's, nor a cache's: the
// first 5000 looked at), as edits to make. Null: none renamed was a module.
std::shared_ptr<LspWorkspaceEdit> App::py_renamed_imports(const std::string& root, const std::string& dir, const std::vector<DirOp>& ops) {
    std::vector<std::pair<std::string, std::string>> moved;  // (each module's name before and after)
    for (const DirOp& op : ops) {
        if (op.kind != DirOp::kRename) continue;
        const bool folder = op.from.ends_with("/") && op.to.ends_with("/");
        if (!folder && !(op.from.ends_with(".py") && op.to.ends_with(".py"))) continue;
        const std::string a = python_module_name(root, dir + "/" + op.from), b = python_module_name(root, dir + "/" + op.to);
        if (!a.empty() && !b.empty() && a != b) moved.emplace_back(a, b);
    }
    if (moved.empty()) return nullptr;
    auto edit = std::make_shared<LspWorkspaceEdit>();
    edit->utf16 = false;
    size_t looked = 0;
    std::vector<std::string> todo = {root};
    while (!todo.empty() && looked < 5000) {
        const std::string d = std::move(todo.back());
        todo.pop_back();
        for (const FsEntry& e : fs_list(d)) {
            if (e.dir) {
                if (e.name.starts_with(".") || e.name == "venv" || e.name == "__pycache__" || e.name == "node_modules" || e.name == "site-packages" || e.name == "build") continue;
                todo.push_back(d + "/" + e.name);
                continue;
            }
            if (!e.name.ends_with(".py") || ++looked > 5000) continue;
            const std::string path = d + "/" + e.name;
            std::string text;
            if (!fs_read(path, &text, 4u << 20)) continue;
            LspFileEdit f;
            f.path = path;
            const std::string self = python_module_name(root, path);
            for (const auto& [a, b] : moved)
                for (const PyImportEdit& x : python_import_edits(text, self, a, b)) f.edits.push_back({x.line, x.col, x.line, x.col + x.len, x.text});
            if (!f.edits.empty()) edit->files.push_back(std::move(f));
        }
    }
    std::ranges::sort(edit->files, {}, &LspFileEdit::path);
    return edit;
}

std::string shown_name(const std::string& path, const std::string* root);  // (applsp.cpp)

// Those edits offered, file by file: Enter makes them (the open files saved
// with them, unless they had changes of their own).
void App::py_offer_imports(std::shared_ptr<LspWorkspaceEdit> edit) {
    size_t edits = 0;
    for (const LspFileEdit& f : edit->files) edits += f.edits.size();
    std::vector<std::string> items;
    items.push_back("Update the imports: " + std::to_string(edits) + (edits == 1 ? " edit in " : " edits in ") + std::to_string(edit->files.size()) + (edit->files.size() == 1 ? " file" : " files"));
    const std::string* root = panel_root();
    for (const LspFileEdit& f : edit->files) items.push_back(shown_name(f.path, root) + "  " + std::to_string(f.edits.size()) + (f.edits.size() == 1 ? " edit" : " edits"));
    find_choose_item("The module was renamed", std::move(items), [this, edit](int) {
        std::vector<u64> clean, dirty;
        std::vector<std::pair<u64, u64>> revs;
        for (const LspFileEdit& f : edit->files)
            if (const Doc* d = lsp_edit_doc(f.path)) {
                (d->ed.modified() ? dirty : clean).push_back(d->id);
                revs.emplace_back(d->id, d->ed.revision());
            }
        std::string said;
        lsp_apply(*edit, &said);
        auto unchanged = [&](u64 id) {
            const Doc* d = find_doc(id);
            return !d || std::ranges::count(revs, std::pair<u64, u64>{id, d->ed.revision()}) > 0;
        };
        std::erase_if(clean, unchanged);
        std::erase_if(dirty, unchanged);
        said += save_changed(clean, dirty);
        notify("Imports updated: " + said);
    });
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
        const Vim::Mode m = vim_->mode();
        if (m != Vim::kNormal || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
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
