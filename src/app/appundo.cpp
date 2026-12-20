// Persistent undo and the undo tree's list (editor.hpp's undo tree).
//
// A file's undo history is kept when its tab closes and when it is saved,
// in blit's cache folder (undo/, a file for each file, named by a hash of
// its path), with a hash of the text it goes with: opened again with that
// same text, the history comes back (u and Cmd+Z go on past the opening);
// opened with any other text (changed elsewhere), the kept history is
// dropped. Each is capped (editor.persistent_undo turns it off).
//
// "Edit: Show the undo tree" lists every state the text has been in, the
// branches an edit after undos left among them; moving through the list
// takes the text to that state (a preview: Esc takes it back), Enter
// leaves it there.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <sys/stat.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "apphistory.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "history.hpp"
#include "vim.hpp"

namespace blit {

namespace {

constexpr size_t kUndoMost = 4u << 20;     // a file's kept history, at most
constexpr u64 kUndoLargest = 16u << 20;    // files larger than this keep none
constexpr u64 kUndoFolderMost = 64u << 20;  // and all of them together: the oldest go

// In blit's cache folder, undo/; for a run with no window (the tests),
// only where BLIT_UNDO_DIR says.
std::string undo_file(const std::string& path, bool window) {
    const char* own = std::getenv("BLIT_UNDO_DIR");
    if (!window && !(own && *own)) return {};
    const std::string dir = own && *own ? std::string(own) : cache_dir().empty() ? std::string() : cache_dir() + "/undo";
    if (dir.empty()) return {};
    char name[32];
    std::snprintf(name, sizeof name, "/%016llx.undo", static_cast<unsigned long long>(history_hash(path)));
    return dir + name;
}

// A document's text's hash, from its pieces (no copy of the text made).
u64 text_hash(const Buffer& b) {
    std::vector<Piece> pieces;
    b.snapshot(&pieces);
    u64 h = history_hash_start();
    for (const Piece& p : pieces) h = history_hash_more(h, std::string_view(p.p, p.len));
    return h;
}

// The folder kept under its cap: the files least lately written go first.
void undo_folder_trim(const std::string& dir) {
    struct Kept {
        std::string path;
        u64 size = 0;
        i64 when = 0;
    };
    std::vector<Kept> all;
    u64 total = 0;
    for (const FsEntry& f : fs_list(dir)) {
        struct stat st;
        const std::string p = dir + "/" + f.name;
        if (f.dir || ::stat(p.c_str(), &st) != 0) continue;
        all.push_back({p, static_cast<u64>(st.st_size), static_cast<i64>(st.st_mtime)});
        total += static_cast<u64>(st.st_size);
    }
    if (total <= kUndoFolderMost) return;
    std::ranges::sort(all, [](const Kept& a, const Kept& b) { return a.when < b.when; });
    for (const Kept& k : all) {
        if (total <= kUndoFolderMost) break;
        std::remove(k.path.c_str());
        total -= std::min(total, k.size);
    }
}

}  // namespace

bool App::undo_wanted(const Doc& d) const {
    return cfg_.persistent_undo && !d.ed.path.empty() && d.title.empty() && !d.read_only && !d.loading && !d.term && !d.nb && !is_remote(d.ed.path) &&
           d.ed.buf.size() <= kUndoLargest;
}

// The document's history kept, if its text is the file's (it is saved).
void App::undo_keep(const Doc& d) {
    if (!undo_wanted(d) || d.ed.modified()) return;
    const std::string file = undo_file(full_path(d.ed.path), win_ != nullptr);
    if (file.empty()) return;
    if (d.ed.undo_states().size() <= 1) return;  // (nothing to keep; one kept before stays, for the text it goes with)
    std::string blob = d.ed.undo_save(kUndoMost);
    if (blob.empty()) return;
    char head[64];
    std::snprintf(head, sizeof head, "%016llx\n", static_cast<unsigned long long>(text_hash(d.ed.buf)));
    std::string out = full_path(d.ed.path) + "\n" + head + blob;
    // (Written, and the folder kept under its cap, on the session's writer:
    // a save, a tab closed or quitting does not wait for the disk, nor for
    // the folder's thousands of files to be looked at, which is done once
    // a minute at most.)
    const bool trim = now_ns() - undo_trimmed_ns_ >= 60'000'000'000ull;
    if (trim) undo_trimmed_ns_ = now_ns();
    state_run([file, out = std::move(out), trim] {
        const std::string dir = parent_of(file);
        std::string err;
        if (fs_kind(dir) == 0 && !fs_mkdirs(dir, &err)) return;
        if (state_file_write(file, out) && trim) undo_folder_trim(dir);
    });
}

// The histories of a session's tabs (undo_later_), a few at a time after
// each frame: each one's, if its tab is still there with the text it came
// back with (nothing undone or typed since: a history kept with that text
// would not be this one's).
void App::undo_later_take() {
    for (int n = 0; n < 4 && !undo_later_.empty(); ++n) {
        const u64 id = undo_later_.front();
        undo_later_.erase(undo_later_.begin());
        if (Doc* d = find_doc(id); d && !d->ed.modified() && d->ed.undo_states().size() <= 1) undo_restore(*d);
    }
    if (!undo_later_.empty()) dirty_ = true;  // (another frame for the rest)
}

// A file just read: its kept history back, if it was kept with this text.
void App::undo_restore(Doc& d) {
    if (!undo_wanted(d)) return;
    const std::string full = full_path(d.ed.path), file = undo_file(full, win_ != nullptr);
    std::string kept;
    if (file.empty() || !fs_read(file, &kept, kUndoMost + 4096)) return;
    const size_t a = kept.find('\n'), b = a == std::string::npos ? a : kept.find('\n', a + 1);
    if (b == std::string::npos || kept.compare(0, a, full) != 0) return;
    char head[32];
    std::snprintf(head, sizeof head, "%016llx", static_cast<unsigned long long>(text_hash(d.ed.buf)));
    if (kept.compare(a + 1, b - a - 1, head) != 0 || !d.ed.undo_load(std::string_view(kept).substr(b + 1))) {
        std::remove(file.c_str());  // (the file has changed since: what was kept is of no use)
        return;
    }
}

namespace {

// The states in the order of the tree: each one's later states under it,
// the one the text is on first, the branches after it a level in.
void undo_order(const std::vector<Editor::UndoState>& all, u64 parent, int depth, std::vector<std::pair<size_t, int>>* out) {
    std::vector<size_t> kids;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].parent == parent && all[i].id != 0) kids.push_back(i);
    std::ranges::sort(kids, [&](size_t x, size_t y) {
        if (all[x].on_path != all[y].on_path) return all[x].on_path;
        return all[x].id < all[y].id;
    });
    for (size_t k = 0; k < kids.size(); ++k) {
        const int d = depth + (k > 0 ? 1 : 0);
        out->push_back({kids[k], d});
        undo_order(all, all[kids[k]].id, d, out);
    }
}

}  // namespace

// "Undo in the selection only": the newest edit in what is selected (or
// on the cursor's line) undone, the edits made since elsewhere kept.
void App::undo_region() {
    Doc& d = *pane_->doc;
    if (d.read_only) return notify("The tab in front is not one to edit");
    Editor& ed = d.ed;
    u64 a = ed.sel_min(), b = ed.sel_max();
    const bool sel = ed.has_selection();
    if (!sel) {
        const u64 l = ed.buf.line_of(ed.cursor());
        a = ed.buf.line_start(l), b = ed.line_end(l);
    }
    const int r = ed.undo_in(a, b);
    if (r == 0) return notify(sel ? "No edit to undo in the selection" : "No edit to undo on this line");
    if (r < 0) return notify("The edits here were written over by later ones: undo those first", 1);
    dirty_ = true;
}

void App::undo_tree_show() {
    Doc& d = *pane_->doc;
    if (d.read_only) return notify("The tab in front is not one to edit");
    std::vector<Editor::UndoState> all = d.ed.undo_states();
    if (all.size() <= 1) return notify("Nothing to undo in " + std::string(d.ed.path.empty() ? "this tab" : base_name(d.ed.path)));
    std::vector<std::pair<size_t, int>> order{{0, 0}};
    undo_order(all, 0, 0, &order);
    const i64 now = static_cast<i64>(std::time(nullptr));
    std::vector<std::string> rows;
    auto ids = std::make_shared<std::vector<u64>>();
    size_t at = 0;
    u64 was = 0;
    for (const auto& [i, depth] : order) {
        const Editor::UndoState& s = all[i];
        std::string row(static_cast<size_t>(depth) * 2, ' ');
        row += s.current ? "\xE2\x97\x8F " : s.on_path ? "\xE2\x97\x8B " : "\xE2\x97\x87 ";  // ● the text now, ○ on its branch, ◇ another branch
        if (s.id == 0) {
            row += "as opened";
        } else {
            row += "step " + std::to_string(s.step) + "  \xC2\xB7 " + relative_age(s.when_ms / 1000, now) + "  \xC2\xB7 " + std::to_string(s.bytes) + (s.bytes == 1 ? " byte" : " bytes");
        }
        if (s.saved) row += "  \xC2\xB7 saved";
        if (s.current) at = rows.size(), was = s.id;
        rows.push_back(std::move(row));
        ids->push_back(s.id);
    }
    const u64 doc = d.id;
    auto go = [this, doc, ids](int i) {
        Doc* dd = find_doc(doc);
        if (!dd || i < 0 || static_cast<size_t>(i) >= ids->size()) return;
        if (dd->ed.undo_to((*ids)[static_cast<size_t>(i)])) {
            if (cfg_.modal && dd == pane_->doc) vim_->cancel();
            dd->ed.move_to(std::min(dd->ed.changed_at(), dd->ed.buf.size()), false);
            pane_->cache_rev = ~0ull;
            dirty_ = true;
        }
    };
    find_preview_item("Undo tree of " + std::string(d.ed.path.empty() ? "this tab" : base_name(d.ed.path)) + " (" + std::to_string(d.ed.undo_branches() + 1) + (d.ed.undo_branches() ? " branches)" : " branch)"),
                      std::move(rows), at, go, go, [this, doc, was] {
                          if (Doc* dd = find_doc(doc)) {
                              dd->ed.undo_to(was);
                              dirty_ = true;
                          }
                      });
}

BLIT_COMMANDS(Undo, 420) {
    cmds.own("Show the file's local history", {}, [this] { history().show(); });
    cmds.own("Show the undo tree", {}, [this] { undo_tree_show(); });
    cmds.own("Undo the last change to files (Replace in files, a rename)", {}, [this] { files_undo(); });
    cmds.own("Undo in the selection only (later edits elsewhere kept)", {}, [this] { undo_region(); });
}

}  // namespace blit
