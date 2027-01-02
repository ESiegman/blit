// Changes to many files at once, as transactions (FilesUndo, filetx.hpp):
// what a change does to the files on disk done all or none, and the whole
// change (those files and the open tabs it changed) kept, to be undone and
// done again as one: "Undo the last change to files", "Redo the last change
// to files", and "Show the changes to files" to go back or on to any of
// them. Replace in files, a rename and every other workspace edit, a
// folder edited as text, the file tree's renames, a patch applied, :cdo and
// :bufdo, the results tab's replace and edits, and blit.fs.edit come here,
// and so does each file written for the user (WriteAccess): asked about where
// one is there already, and kept as a change of its own.
//
// The changes are kept in blit's state (blitstate.hpp: state.db's file_tx
// table, the last 200 and 64 MB), so that they outlast a restart: an open
// tab's part is kept as its texts (when small) and is then undone as a
// file's. Each part is first checked to be as the change left it (or, to
// redo, as it found it): one changed since, and nothing is changed, the
// change let go.
#include <algorithm>
#include <ctime>
#include <iterator>
#include <ranges>

#include "amount.hpp"
#include "app.hpp"
#include "appcommands.hpp"
#include "blitstate.hpp"
#include "doc.hpp"
#include "filewrite.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "remote.hpp"
#include "safewrite.hpp"
#include "scripthooks.hpp"
#include "tree.hpp"

namespace blit {

namespace {

constexpr u64 kOpenTextMost = 4u << 20;  // an open tab's texts kept, if no larger (else that change lasts the session only)
constexpr size_t kKeptMost = 200;        // changes kept, at most (blit's state caps its own the same)
constexpr u64 kKeptBytes = 64u << 20;

std::string whole(const std::string& path) { return is_remote(path) ? path : full_path(path); }

bool has_state(const Doc& d, u64 id) {
    for (const Editor::UndoState& s : d.ed.undo_states())
        if (s.id == id) return true;
    return false;
}

// What is kept of it in blit's state: its steps, and each open tab's texts
// as a file's (false: a tab's are too large, so it is kept for the session only).
bool kept_form(const FilesUndo& u, FileTx* out) {
    *out = u.tx;
    for (const FilesUndo::Open& o : u.open) {
        if (!o.texts) return false;
        out->steps.push_back({FileStep::kText, o.path, {}, o.text_before, o.text_after});
    }
    return out->bytes() <= kKeptBytes / 4;
}

// How a change is said: its files on disk and its open tabs.
std::string said_of(const FilesUndo& u) {
    FileTx all = u.tx;
    for (const FilesUndo::Open& o : u.open) all.steps.push_back({FileStep::kText, o.path, {}, {}, {}});
    return filetx_said(all);
}

u64 cost(const FilesUndo& u) {
    u64 n = u.tx.bytes();
    for (const FilesUndo::Open& o : u.open) n += o.text_before.size() + o.text_after.size() + 64;
    return n;
}

// An open tab about to be changed as part of one: its undo state, and its text when small.
FilesUndo::Open files_open_before(Doc& d) {
    FilesUndo::Open o;
    o.doc = d.id;
    o.before = d.ed.save_point();
    o.path = d.ed.path.empty() ? std::string() : whole(d.ed.path);
    o.texts = !o.path.empty() && d.ed.buf.size() <= kOpenTextMost;
    if (o.texts) o.text_before = d.ed.buf.text(0, d.ed.buf.size());
    return o;
}

// And once it has been (saved: saved after, too).
void files_open_after(FilesUndo::Open& o, Doc& d, bool saved = false) {
    o.after = d.ed.save_point();
    o.saved = saved;
    if (o.texts && d.ed.buf.size() <= kOpenTextMost) o.text_after = d.ed.buf.text(0, d.ed.buf.size());
    else o.texts = false, o.text_before.clear();
}

}  // namespace

void FilesChange::tab(const Doc& d, const std::string& name, std::function<u64(Doc&)> change) {
    if (const char* no = d.kept_as_is()) failed.push_back(name + " (" + no + ")");
    else tabs.push_back({d.id, std::move(change)});
}

std::string App::files_said(const std::vector<std::string>& names) {
    std::string out;
    const size_t shown = std::min<size_t>(names.size(), 5);
    for (size_t i = 0; i < shown; ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    if (names.size() > shown) out += " and " + std::to_string(names.size() - shown) + " more";
    return out;
}

// The files as a change sees them: a file open in a tab with changes not
// saved is in the way; one written is read again into its tab; a file
// moved takes its tabs with it; one sent to the Trash goes to the system's
// (another machine's, there).
struct App::FilesDisk final : FileDisk {
    App& a;
    explicit FilesDisk(App& app) : a(app) {}

    Doc* tab(const std::string& path, Pane** where) {
        size_t at = 0;
        return a.find_open(whole(path), where, &at) ? (*where)->docs[at].get() : nullptr;
    }
    bool read(const std::string& path, std::string* text, std::string* why) override {
        Pane* where = nullptr;
        if (Doc* d = tab(path, &where)) {  // (its text is the file's unless it has changes: the file is read, in case the tab is not read again yet)
            if (d->loading) return *why = "still loading", false;
            if (d->ed.modified()) return *why = "has changes not saved", false;
        }
        return FileDisk::read(path, text, why);
    }
    bool write(const std::string& path, const std::string& text, std::string* why) override {
        if (!FileDisk::write(path, text, why)) return false;
        Pane* where = nullptr;
        if (Doc* d = tab(path, &where)) {
            a.reread(*where, *d, &text);
            d->disk_stamp = fs_stamp(d->ed.path);
        }
        return true;
    }
    bool move(const std::string& from, const std::string& to, std::string* why) override {
        if (!FileDisk::move(from, to, why)) return false;
        a.renamed_on_disk(whole(from), whole(to));
        return true;
    }
    bool trash(const std::string& path, std::string* into, std::string* why) override {
        if (is_remote(path)) return FileDisk::trash(path, into, why);  // (that machine's, through its agent)
        return trash_here(path, fs_kind(path) == 2, why, into);
    }
};

bool App::files_do(FileTx& tx, std::vector<std::string>* failed) {
    FilesDisk disk(*this);
    const bool ok = filetx_run(tx, TxWay::kDo, disk, failed);
    if (std::ranges::any_of(tx.steps, [](const FileStep& s) { return s.kind != FileStep::kText; })) {
        watch_files();  // (moved and made files watched by their new names)
        find_stale();
    }
    return ok;
}

// The changes kept in blit's state, read the first time they are wanted.
void App::files_load() {
    if (files_loaded_) return;
    files_loaded_ = true;
    StateDb* db = blit_state();
    if (!db) return;
    std::vector<FilesUndo> undone;
    (void)db->query("SELECT id, undone, tx FROM file_tx ORDER BY id", {}, [&](const StateRow& r) {
        FilesUndo u;
        if (!filetx_decode(r[2].text(), &u.tx)) return true;
        u.row = std::make_shared<i64>(r[0].integer());
        (r[1].integer() ? undone : files_done_).push_back(std::move(u));
        return true;
    });
    std::ranges::reverse(undone);  // (the next to redo last: the first undone of them)
    for (FilesUndo& u : undone) files_undone_.push_back(std::move(u));
}

void App::files_keep(FilesUndo undo) {
    if (undo.empty()) return;
    files_load();
    if (undo.tx.when == 0) undo.tx.when = static_cast<i64>(std::time(nullptr));
    // (A new change: those undone can no longer be done again.)
    const bool had_undone = !files_undone_.empty();
    files_undone_.clear();
    FileTx kept;
    const bool keep = blit_state() && kept_form(undo, &kept);
    if (keep) undo.row = std::make_shared<i64>(0);
    if (had_undone || keep)
        state_run([row = undo.row, had_undone, bytes = keep ? filetx_encode(kept) : std::string(), what = undo.tx.what, when = undo.tx.when] {
            StateDb* db = blit_state();
            if (!db) return;
            if (had_undone) (void)db->exec("DELETE FROM file_tx WHERE undone = 1");
            if (!row) return;
            (void)db->query("INSERT INTO file_tx(made, undone, what, tx) VALUES (?, 0, ?, ?) RETURNING id", {StateValue(when), StateValue(what), StateValue::blob(bytes)},
                            [&](const StateRow& r) {
                                *row = r[0].integer();
                                return false;
                            });
            db->trim();
        });
    files_done_.push_back(std::move(undo));
    // (The oldest let go past the caps, as blit's state lets its own go.)
    u64 total = 0;
    for (const FilesUndo& u : files_done_) total += cost(u);
    while (files_done_.size() > 1 && (files_done_.size() > kKeptMost || total > kKeptBytes)) {
        total -= std::min(total, cost(files_done_.front()));
        files_done_.erase(files_done_.begin());
    }
}

// A change kept that belongs to a move made before it (its #includes made
// right): one with the last change, when that is the move; else on its own.
void App::files_join(FilesUndo undo, const std::string& from, const std::string& to) {
    if (undo.empty()) return;
    files_load();
    const bool last = !files_done_.empty() && files_undone_.empty() && files_done_.back().open.empty() &&
                      std::ranges::any_of(files_done_.back().tx.steps, [&](const FileStep& s) { return s.kind == FileStep::kMove && s.path == from && s.to == to; });
    if (last) {
        FilesUndo move = std::move(files_done_.back());
        files_done_.pop_back();
        if (move.row)
            state_run([row = move.row] {
                if (StateDb* db = blit_state(); db && *row) (void)db->exec("DELETE FROM file_tx WHERE id = ?", {StateValue(*row)});
            });
        move.tx.steps.insert(move.tx.steps.end(), std::make_move_iterator(undo.tx.steps.begin()), std::make_move_iterator(undo.tx.steps.end()));
        undo.tx = std::move(move.tx);
        undo.tx.when = 0;
    }
    files_keep(std::move(undo));
}

// The last change undone (back) or the last undone done again: each open
// tab it changed still in the state it left (or found) it in, and each
// file on disk as it left (or found) it; then all of it, or nothing.
bool App::files_step(bool back, bool quiet) {
    files_load();
    std::vector<FilesUndo>& from = back ? files_done_ : files_undone_;
    std::vector<FilesUndo>& to = back ? files_undone_ : files_done_;
    if (from.empty()) {
        if (!quiet) notify(back ? "No change to files to undo" : "No change to files to redo", 1);
        return false;
    }
    FilesUndo u = std::move(from.back());
    from.pop_back();
    FileTx tx = u.tx;
    std::vector<std::string> since, failed;
    std::vector<std::pair<Doc*, const FilesUndo::Open*>> tabs;
    for (const FilesUndo::Open& o : u.open) {
        Doc* d = o.doc ? find_doc(o.doc) : nullptr;
        if (d && (o.path.empty() || (!d->ed.path.empty() && whole(d->ed.path) == o.path))) {
            const u64 want = back ? o.after : o.before, go = back ? o.before : o.after;
            if (d->loading || d->ed.save_point() != want || !has_state(*d, go)) since.push_back(std::string(base_name(d->ed.path.empty() ? std::string("a tab") : d->ed.path)) + " (changed since)");
            else tabs.emplace_back(d, &o);
        } else if (o.texts) {
            tx.steps.push_back({FileStep::kText, o.path, {}, o.text_before, o.text_after});  // (its tab closed since: as a file)
        } else {
            since.push_back(std::string(base_name(o.path)) + " (closed since)");
        }
    }
    if (since.empty()) {
        FilesDisk disk(*this);
        if (filetx_run(tx, back ? TxWay::kUndo : TxWay::kRedo, disk, &failed))
            for (size_t i = 0; i < u.tx.steps.size(); ++i) u.tx.steps[i].to = tx.steps[i].to;  // (where what went to the Trash is now)
        if (std::ranges::any_of(tx.steps, [](const FileStep& s) { return s.kind != FileStep::kText; })) watch_files();
    }
    const std::string said = said_of(u);
    if (!since.empty() || !failed.empty()) {
        for (std::string& f : failed) since.push_back(std::move(f));
        if (u.row)
            state_run([row = u.row] {
                if (StateDb* db = blit_state(); db && *row) (void)db->exec("DELETE FROM file_tx WHERE id = ?", {StateValue(*row)});
            });
        notify(std::string("Nothing ") + (back ? "undone" : "redone") + " (" + said + "), and it is let go: " + files_said(since), 1);
        find_stale();
        dirty_ = true;
        return false;
    }
    std::vector<u64> save;
    for (const auto& [d, o] : tabs) {
        (void)d->ed.undo_to(back ? o->before : o->after);
        if (o->saved) save.push_back(d->id);
    }
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    save_docs(save);
    if (cfg_.modal) vim_attach();
    find_stale();
    dirty_ = true;
    FileTx kept;
    const bool trash = std::ranges::any_of(u.tx.steps, [](const FileStep& s) { return s.kind == FileStep::kTrash; });
    if (u.row)
        state_run([row = u.row, back, bytes = trash && kept_form(u, &kept) ? filetx_encode(kept) : std::string()] {
            StateDb* db = blit_state();
            if (!db || !*row) return;
            if (bytes.empty()) (void)db->exec("UPDATE file_tx SET undone = ? WHERE id = ?", {StateValue(back ? 1 : 0), StateValue(*row)});
            else (void)db->exec("UPDATE file_tx SET undone = ?, tx = ? WHERE id = ?", {StateValue(back ? 1 : 0), StateValue::blob(bytes), StateValue(*row)});  // (and where in the Trash its things are now)
        });
    // (What went to the Trash where it is not known where, as an older agent
    // on another machine leaves it. It stays there, and that is said.)
    std::vector<std::string> kept_there;
    bool here = false;  // (one of them on this machine)
    if (back)
        for (const FileStep& s : u.tx.steps)
            if (s.kind == FileStep::kTrash && s.to.empty()) kept_there.push_back(std::string(base_name(s.path))), here = here || !is_remote(s.path);
    to.push_back(std::move(u));
    std::string stays;
    if (here)
        stays = " (" + files_said(kept_there) + (kept_there.size() == 1 ? " stays" : " stay") + " in the Trash: where in it is not known)";
    else if (!kept_there.empty())
        stays = " (" + files_said(kept_there) + (kept_there.size() == 1 ? " stays" : " stay") + " in the Trash there: blit's agent on that machine is an older one, which did not say where it put " +
                (kept_there.size() == 1 ? "it)" : "them)");
    if (!quiet) notify(std::string(back ? "Undone: " : "Redone: ") + said + stays, stays.empty() ? 0 : 1);
    return true;
}

// The one way a change goes to files on disk and open ones together: none
// if one of them cannot be changed; else its steps done, the tabs changed,
// saved unless they had changes of their own, and all of it kept as one.
bool App::files_apply(FilesChange& c) {
    if (c.failed.empty() && !c.written) (void)files_do(c.tx, &c.failed);
    if (!c.failed.empty()) {
        c.why = "as " + std::to_string(c.failed.size()) + (c.failed.size() == 1 ? " file cannot be changed: " : " files cannot be changed: ") + files_said(c.failed);
        return false;
    }
    if (c.wrote) c.wrote(c.tx);
    FilesUndo undo{std::move(c.tx), {}, {}};
    std::vector<u64> clean, dirty;  // (the tabs changed: saved after, unless they had changes of their own)
    for (const FilesChange::Tab& t : c.tabs) {
        Doc* d = find_doc(t.doc);
        if (!d) continue;
        const bool had_changes = d->ed.modified();
        FilesUndo::Open o = files_open_before(*d);
        const u64 n = t.change(*d);
        if (!n) continue;
        if (c.save) (had_changes ? dirty : clean).push_back(d->id);
        files_open_after(o, *d, c.save && !had_changes);
        undo.open.push_back(std::move(o));
        c.places += n;
        ++c.files;
    }
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    if (c.save) c.unsaved = save_changed(clean, dirty);
    for (FilesUndo::Open& o : undo.open)
        if (const Doc* d = o.saved ? find_doc(o.doc) : nullptr; d && d->ed.modified()) o.saved = false;  // (not saved after all: a question, a failure)
    if (c.keep || !undo.tx.empty() || undo.open.size() > 1) {
        if (c.moved_from.empty()) files_keep(std::move(undo));
        else files_join(std::move(undo), c.moved_from, c.moved_to);
    }
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- one file written for the user (writeaccess.hpp)

static bool to_trash(const std::string& path, std::string* into, std::string* why) { return is_remote(path) ? FileDisk().trash(path, into, why) : trash_here(path, false, why, into); }

// Something saved by a writer of its own, `save` (false: it was not): what
// it took the place of kept to be undone.
bool App::write_over(FileWrite w, const std::function<bool()>& save) {
    std::string why;
    w.path = whole(w.path), w.trash = to_trash;
    const bool held = w.look(&why) && w.there == 1 && w.hold(&why);
    const bool saved = save();
    if (held) w.held(saved);
    if (held && saved) write_kept(std::move(w));
    else if (saved && w.there == 1) notify(std::string(base_name(w.path)) + " is saved, but the file that was there could not be kept to be undone: " + why, 1);
    return saved;
}

// Whose the file there is: by its seal, else by the last change kept that
// wrote it, else by its mark alone.
FileOrigin App::write_origin(const FileWrite& w) {
    if (!w.called.empty()) return FileOrigin::kOurs;  // (a thing of blit's own, no file of the user's)
    files_load();
    const std::string* last = nullptr;
    for (auto u = files_done_.rbegin(); u != files_done_.rend() && !last; ++u)
        for (const FileStep& s : u->tx.steps)
            if (s.path == w.path && (s.kind == FileStep::kText || s.kind == FileStep::kMake)) last = &s.after;
    std::string text, why;
    if (w.sealed) {
        if (!fs_read_whole(w.path, &text, &why, 64u << 20, {})) return FileOrigin::kUnknown;
        if (const FileOrigin by = file_seal_origin(text); by != FileOrigin::kUnknown) return by;
    } else if (w.marked) {
        constexpr u64 kHead = 64 * 1024;  // (a mark is near the start)
        if (!fs_read_range(w.path, 0, kHead, kHead, &text, &why, {})) return FileOrigin::kUnknown;
        if (!w.marked(text)) return FileOrigin::kNotOurs;
    }
    if (!last) return w.marked ? FileOrigin::kOurs : FileOrigin::kUnknown;
    if (last->size() != w.size) return FileOrigin::kEdited;
    return fs_read_whole(w.path, &text, &why, last->size() + 1, {}) && text == *last ? FileOrigin::kOurs : FileOrigin::kEdited;
}

// What is there looked at: whether it may be written, and has to be asked about first.
App::WriteLook App::write_look(FileWrite& w, FileOrigin* origin, std::string* why) {
    w.path = whole(w.path);
    const std::string name(base_name(w.path));
    if (!w.look(why)) return WriteLook::kNo;
    w.trash = to_trash;
    if (w.there == 2) return *why = name + " is a folder: type a file's name", WriteLook::kNo;
    Pane* where = nullptr;
    size_t at = 0;
    if (find_open(w.path, &where, &at) && where->docs[at]->id != w.tab && where->docs[at]->ed.modified()) return *why = name + " has changes not saved", WriteLook::kNo;
    if (!w.there) return WriteLook::kGo;
    if (!is_remote(w.path) && file_read_only(w.path)) return *why = name + " is read-only", WriteLook::kNo;
    *origin = write_origin(w);
    return w.ask == FileWrite::kChanged && *origin == FileOrigin::kOurs ? WriteLook::kGo : WriteLook::kAsk;
}

bool App::write_ask(FileWrite& w, std::string* why) {
    why->clear();
    FileOrigin origin = FileOrigin::kUnknown;
    const WriteLook look = write_look(w, &origin, why);
    if (look != WriteLook::kAsk) return look == WriteLook::kGo;
    return confirm(file_taken_question({w.called.empty() ? std::string(base_name(w.path)) : w.called}, origin), "Write over it");
}

void App::write_kept(FileWrite w) {
    const bool made = !w.there;
    FilesUndo undo;
    undo.tx = std::move(w.tx);
    files_keep(std::move(undo));
    reload_changed();
    if (made) watch_files(), find_stale();
    dirty_ = true;
}

WriteAccess::Wrote App::write_files(const std::string& what, std::vector<FileWrite> files, std::string* why) {
    why->clear();
    FileTx tx{what, 0, {}};
    std::vector<std::string> asked;
    FileOrigin worst = FileOrigin::kOurs;
    for (FileWrite& w : files) {
        FileOrigin origin = FileOrigin::kUnknown;
        const WriteLook look = write_look(w, &origin, why);
        if (look == WriteLook::kNo) return WriteAccess::kFailed;
        std::string was;
        if (w.there && !fs_read_whole(w.path, &was, why, 64u << 20, {})) return *why = std::string(base_name(w.path)) + " cannot be read: " + *why, WriteAccess::kFailed;
        // (One blit chose that says so already is not asked about: nothing of it would change.)
        if (w.there && w.ask == FileWrite::kChanged && (was == w.text || (w.sealed && file_unsealed(was) == file_unsealed(w.text)))) continue;
        if (look == WriteLook::kAsk) asked.push_back(w.called.empty() ? std::string(base_name(w.path)) : w.called), worst = std::max(worst, origin);
        std::vector<std::string> folders;  // (those to be made for it, the innermost first)
        for (std::string dir = parent_of(w.path); w.folder && !dir.empty() && fs_kind(dir) == 0; dir = parent_of(dir)) folders.push_back(dir);
        for (std::string& dir : std::views::reverse(folders))
            if (std::ranges::none_of(tx.steps, [&](const FileStep& s) { return s.path == dir; })) tx.steps.push_back({FileStep::kMakeDir, std::move(dir), {}, {}, {}});
        std::string text = w.sealed ? file_sealed(w.text) : std::move(w.text);
        tx.steps.push_back({w.there ? FileStep::kText : FileStep::kMake, w.path, {}, std::move(was), std::move(text)});
    }
    if (!asked.empty() && !confirm(file_taken_question(asked, worst), asked.size() == 1 ? "Write over it" : "Write over them")) return WriteAccess::kLeft;
    if (tx.empty()) return WriteAccess::kSame;
    std::vector<std::string> failed;
    if (!files_do(tx, &failed)) return *why = files_said(failed), WriteAccess::kFailed;
    FilesUndo undo;
    undo.tx = std::move(tx);
    files_keep(std::move(undo));
    dirty_ = true;
    return WriteAccess::kWrote;
}

void App::files_touch(std::vector<FilesUndo::Open>* touched, Doc& d) {
    if (std::ranges::none_of(*touched, [&](const FilesUndo::Open& o) { return o.doc == d.id; })) touched->push_back(files_open_before(d));
}

void App::files_ran(const std::string& what, std::vector<FilesUndo::Open> touched, bool stopped) {
    FilesUndo undo{FileTx{what, 0, {}}, {}, {}};
    for (FilesUndo::Open& o : touched) {
        Doc* d = find_doc(o.doc);
        if (!d || d->ed.save_point() == o.before) continue;
        if (stopped) {
            (void)d->ed.undo_to(o.before);
            continue;
        }
        files_open_after(o, *d);
        undo.open.push_back(std::move(o));
    }
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    files_keep(std::move(undo));
}

// blit.fs.edit: files' texts set, all or none (a file not there made), as
// one change to files; an open file's in its tab, in one undo step.
bool App::files_edit(const std::vector<std::pair<std::string, std::string>>& texts, const std::string& what, std::string* why) {
    FilesChange c;
    c.tx.what = what.empty() ? std::string("a plugin's edit") : what;
    c.save = false;
    for (const auto& [path, text] : texts) {
        const std::string full = whole(path), name(base_name(full));
        Pane* where = nullptr;
        size_t at = 0;
        if (find_open(full, &where, &at)) {
            c.tab(*where->docs[at], name, [&text](Doc& d) -> u64 {
                const std::string now = d.ed.buf.text(0, d.ed.buf.size());
                if (now == text) return 0;
                // (Only what differs replaced: the cursor and the rest stay put.)
                size_t head = 0, tail = 0;
                while (head < now.size() && head < text.size() && now[head] == text[head]) ++head;
                while (tail < now.size() - head && tail < text.size() - head && now[now.size() - 1 - tail] == text[text.size() - 1 - tail]) ++tail;
                d.ed.begin_group();
                d.ed.replace(head, now.size() - tail, text.substr(head, text.size() - head - tail));
                d.ed.end_group();
                return 1;
            });
            continue;
        }
        std::string before;
        if (fs_kind(full) == 0) c.tx.steps.push_back({FileStep::kMake, full, {}, {}, text});
        else if (!fs_read(full, &before, 256u << 20)) c.failed.push_back(name + " (cannot be read)");
        else if (before != text) c.tx.steps.push_back({FileStep::kText, full, {}, std::move(before), text});
    }
    if (files_apply(c)) return true;
    *why = "nothing changed, " + c.why;
    return false;
}

void App::files_undo() { (void)files_step(true); }
void App::files_redo() { (void)files_step(false); }

// "Show the changes to files": those to redo (the next one nearest) above
// those to undo, the latest first; Enter on one undoes back to it and it,
// or redoes on to it.
void App::files_list() {
    files_load();
    if (files_done_.empty() && files_undone_.empty()) return notify("No change to files kept");
    const i64 now = static_cast<i64>(std::time(nullptr));
    std::vector<std::string> rows;
    std::vector<std::pair<bool, size_t>> what;  // (undone?, how many steps to it)
    for (size_t i = 0; i < files_undone_.size(); ++i) {
        const FilesUndo& u = files_undone_[i];
        rows.push_back("\xE2\x86\xB7 " + said_of(u) + "  \xC2\xB7 undone  \xC2\xB7 " + ago_text(now - u.tx.when));
        what.emplace_back(true, files_undone_.size() - i);
    }
    for (size_t i = files_done_.size(); i-- > 0;) {
        const FilesUndo& u = files_done_[i];
        rows.push_back("\xE2\x86\xB6 " + said_of(u) + "  \xC2\xB7 " + ago_text(now - u.tx.when));
        what.emplace_back(false, files_done_.size() - i);
    }
    find_choose_item("Changes to files (Enter: undo back to it, or redo on to it)", std::move(rows), [this, what](int i) {
        if (i < 0 || static_cast<size_t>(i) >= what.size()) return;
        const auto [undone, n] = what[static_cast<size_t>(i)];
        size_t done = 0;
        while (done < n && files_step(!undone, true)) ++done;
        if (done == n) notify(std::string(undone ? "Redone " : "Undone ") + std::to_string(n) + (n == 1 ? " change to files" : " changes to files"));
    });
}

BLIT_COMMANDS(FilesTx, 425) {
    cmds.own("Undo the last change to files", {}, [this] { files_undo(); });
    cmds.renamed("Undo the last change to files (Replace in files, a rename)", "Undo the last change to files");
    cmds.own("Redo the last change to files", {}, [this] { files_redo(); });
    cmds.own("Show the changes to files", {}, [this] { files_list(); });
}

}  // namespace blit
