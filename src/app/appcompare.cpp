// Comparing outside git: two folders side by side ("Compare two folders…",
// `git difftool -d`), and blit as git's difftool and mergetool (blit --diff
// A B, blit --merge LOCAL REMOTE BASE MERGED: instance.hpp's `compare`).
//
// A folder compare is `diff -rq` over the two (where they are, another
// machine too), in a tab: the files that differ, those only in A and those
// only in B. Enter on a file that differs compares the two; on one only on
// one side, opens it. b copies the row's file (or folder) from A to B, a from B
// to A. r runs it again. With one of them in a commit or an
// image (treehost.hpp), blit compares them itself (foldercmp.hpp).

#include <memory>

#include "appcompare.hpp"
#include "carry.hpp"
#include "doc.hpp"
#include "filetx.hpp"
#include "foldercmp.hpp"
#include "fsio.hpp"
#include "strutil.hpp"
#include "remote.hpp"
#include "git.hpp"
#include "treehost.hpp"

namespace blit {

struct FolderCompare {
    std::string a, b;  // the folders (whole, ssh:// on another machine), no slash at the end
    using Row = FolderDiffRow;  // (foldercmp.hpp)
    std::vector<Row> rows;
    std::vector<i64> row_of_line;  // (each line of the tab's: its row, or -1)
    bool running = false;
    std::string why;  // (why the rows, if any, are not all)
    std::vector<std::string> copying;  // the rows' names being copied to the other side
};

namespace {

std::string leaf_of(const std::string& path) { return std::string(path_base(tree_address(path) ? tree_shown(path) : path)); }

std::string trimmed_dir(std::string p) {
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    return p;
}

// The files git has under a folder or would add: none it ignores.
bool tracked_files(const std::string& folder, std::vector<std::string>* files, std::stop_token stop) {
    const GitRan r = git_ran(folder, {"ls-files", "-z", "--cached", "--others", "--exclude-standard"}, {}, stop);
    if (r.code != 0) return false;
    for (const std::string_view f : str_split(r.out, '\0'))
        if (!f.empty()) files->emplace_back(f);
    std::ranges::sort(*files);  // (one with a conflict is there three times)
    files->erase(std::ranges::unique(*files).begin(), files->end());
    return true;
}

}  // namespace

// A copy from one side to the other, and what came of it.
struct FolderCompareFeature::Copy {
    // The largest file kept as it was, for "Undo the last change to files":
    // one that takes the place of a larger one is asked about instead.
    static constexpr u64 kKept = 64u << 20;
    u64 tab = 0;
    std::string rel, from, to;
    std::string side;     // "A" or "B": where it goes
    bool there = false;   // a file is there already: what is in it is replaced
    bool unsaved = false; // its tab has changes, which are not copied
    bool large = false;   // (the answer: too large to be kept, nothing done yet)
    FileTx tx;            // what was written over, to be undone
    size_t left_out = 0;  // of a commit's or an image's folder: links to folders and the like, not copied
    std::string why;      // "": it was copied

    void run(bool sure, std::stop_token stop) {
        if (!there) {
            int kind = 0;
            Carried done;
            if (!carry_there(to, &kind, &why, stop)) return;
            if (kind) why = "there is one of that name in " + side + " now (r compares again)";
            else if (tree_address(from) && carry(from, to, &done, &why, stop)) left_out = done.left_out;
            return;
        }
        if (sure) return (void)fs_copy(from, to, &why, stop);
        std::string now, was;
        if (!fs_read_whole(from, &now, &why, kKept, stop) || !fs_read_whole(to, &was, &why, kKept, stop)) {
            const auto over = [&](const std::string& path) {
                std::string past, none;  // (a byte past the most kept)
                return fs_read_range(path, kKept, 1, 1, &past, &none, stop) && !past.empty();
            };
            if (!stop.stop_requested() && (over(from) || over(to))) large = true, why.clear();
            return;
        }
        if (now == was) return;
        tx = FileTx{"the copy to " + side, 0, {}};
        tx.steps.push_back({FileStep::kText, to, {}, std::move(was), std::move(now)});
        FileDisk disk;
        std::vector<std::string> failed;
        if (!filetx_run(tx, TxWay::kDo, disk, &failed)) why = failed.empty() ? "it could not be written" : failed.front();
    }
};

// "Compare two folders…": the first folder, then the second.
void FolderCompareFeature::ask() {
    const std::string* root = workspace_.open_folder();
    status_.ask_folder("Compare the folder", root ? *root + "/" : std::string(), [this](const std::string& a) {
        if (a.empty()) return;
        const std::string first = full_path(a);
        const size_t slash = trimmed_dir(first).find_last_of('/');
        // (A commit or an image being browsed: what the project's folder is most likely held against.)
        std::string with = slash == std::string::npos ? std::string() : first.substr(0, slash + 1);
        const std::string* open = workspace_.open_folder();
        if (tree_address(first)) with = open ? *open + "/" : std::string();
        else if (open && trimmed_dir(first) == *open)
            for (const std::string& e : workspace_.extra_folders())
                if (tree_address(e)) with = e + "/";
        status_.ask_folder("with the folder", with, [this, first](const std::string& b) {
            if (b.empty()) return;
            compare(first, full_path(b));
        });
    });
}

u64 FolderCompareFeature::compare(const std::string& a_in, const std::string& b_in) {
    const std::string a = trimmed_dir(a_in), b = trimmed_dir(b_in);
    std::string ha, hb, ta = a, tb = b;
    split_remote(a, &ha, &ta);
    split_remote(b, &hb, &tb);
    const bool tree = tree_address(a) || tree_address(b);
    if (ha != hb && !tree) return status_.notify("Both folders have to be on the same machine", 1), 0;
    const std::string title = leaf_of(a) + " \xE2\x87\x84 " + leaf_of(b) + " (folders)";
    u64 id = 0;
    for (const auto& [doc, fc] : cmps_)
        if (fc->a == a && fc->b == b && panels_.tab_open(doc)) id = doc;
    Doc* d = panels_.view_open(&id, title.c_str());
    auto& fc = cmps_[id];
    if (!fc) fc = std::make_shared<FolderCompare>();
    fc->a = a, fc->b = b, fc->running = true;
    fill(*d);
    std::erase_if(cmps_, [this](const auto& e) { return !docs_.find_doc(e.first); });
    if (tree) {
        tasks_.job([this, id, a, b](std::stop_token stop) -> std::function<void()> {
            std::vector<FolderDiffRow> rows;
            std::string why;
            folder_compare(a, b, tracked_files, &rows, &why, stop);
            return [this, id, rows = std::move(rows), why] {
                const auto it = cmps_.find(id);
                Doc* tab = docs_.find_doc(id);
                if (it == cmps_.end() || !tab) return;
                it->second->running = false, it->second->why = why, it->second->rows = rows;
                fill(*tab);
                status_.redraw();
            };
        });
        return id;
    }
    tasks_.host_run(ha, {"env", "LC_ALL=C", "diff", "-rq", "-x", ".git", ta, tb}, std::string(), [this, id, ta, tb](int code, const std::string& out, const std::string& err) {
        const auto it = cmps_.find(id);
        Doc* tab = docs_.find_doc(id);
        if (it == cmps_.end() || !tab) return;
        FolderCompare& got = *it->second;
        got.running = false;
        got.rows = folder_diff_read(out, ta, tb);
        got.why = folder_diff_why(code, out, err, got.rows);
        fill(*tab);
        status_.redraw();
    });
    return id;
}

void FolderCompareFeature::copy(u64 tab, FolderCompare& fc, size_t row, bool to_b) {
    const FolderCompare::Row& r = fc.rows[row];
    Copy c;
    c.tab = tab, c.rel = r.rel, c.side = to_b ? "B" : "A";
    c.from = (to_b ? fc.a : fc.b) + "/" + r.rel, c.to = (to_b ? fc.b : fc.a) + "/" + r.rel;
    if (r.kind == 3) return status_.notify(r.rel + " is a file on one side and a folder on the other: neither is copied over the other", 1);
    if (r.kind == (to_b ? 2 : 1)) return status_.notify(r.rel + " is only in " + c.side + ": there is nothing to copy there", 1);
    if (tree_address(c.to)) return status_.notify(c.side + " is only to read: nothing is copied there", 1);
    if (std::ranges::find(fc.copying, r.rel) != fc.copying.end()) return;
    // (An open file's own changes are not lost for it, and what is copied is what is on disk.)
    if (const Doc* d = session_.edit_doc(c.to); d && d->ed.modified()) return status_.notify(r.rel + " in " + c.side + " has changes that are not saved: nothing is copied over it", 1);
    if (const Doc* d = session_.edit_doc(c.from); d && d->ed.modified()) c.unsaved = true;
    c.there = r.kind == 0;
    fc.copying.push_back(r.rel);
    tasks_.job([this, c = std::move(c)](std::stop_token stop) mutable -> std::function<void()> {
        c.run(false, stop);
        return [this, done = std::move(c)] { copy_new(done); };
    });
}

// One only on one side, and not in a commit or an image: cp copies it, where
// both are, so that what may be run still may be, and a link is a link.
void FolderCompareFeature::copy_new(const Copy& c) {
    if (c.there || !c.why.empty() || tree_address(c.from)) return copied(c);
    std::string host, from = c.from, to = c.to;
    split_remote(c.from, &host, &from);
    split_remote(c.to, &host, &to);
    tasks_.host_run(host, {"cp", "-R", from, to}, std::string(), [this, c](int code, const std::string&, const std::string& err) {
        Copy done = c;
        if (code != 0) {
            done.why = std::string(str_trim(std::string_view(err).substr(0, err.find('\n'))));
            if (done.why.empty()) done.why = "cp ended with status " + std::to_string(code);
        }
        copied(done);
    });
}

void FolderCompareFeature::copied(const Copy& c) {
    if (c.large && status_.confirm(c.rel + " is over " + std::to_string(Copy::kKept >> 20) + " MB: the one in " + c.side + " cannot be brought back once it is written over.", "Write over it")) {
        Copy again = c;
        again.large = false;
        tasks_.job([this, again = std::move(again)](std::stop_token stop) mutable -> std::function<void()> {
            again.run(true, stop);
            return [this, done = std::move(again)] { copied(done); };
        });
        return;
    }
    const auto it = cmps_.find(c.tab);
    if (it != cmps_.end()) std::erase(it->second->copying, c.rel);
    if (c.large) return;
    if (!c.why.empty()) return status_.notify(c.rel + " was not copied to " + c.side + ": " + c.why, 2);
    if (!c.tx.empty()) {
        FilesChange change;
        change.tx = c.tx, change.written = true;
        (void)session_.files_apply(change);
        panels_.report_written(c.to, c.tx.steps.front().after);  // (its tab, if it has one, shows it)
    } else if (c.there) {
        session_.reload_changed();
    }
    status_.notify("Copied " + c.rel + " to " + c.side + (c.unsaved ? " as it was last saved" : "") +
                   (c.left_out ? ", but for " + std::to_string(c.left_out) + (c.left_out == 1 ? " link or file" : " links or files") + " of a kind that is not copied" : ""));
    // The same on both sides now: its row goes, and the cursor is on the next.
    Doc* tab = docs_.find_doc(c.tab);
    if (it == cmps_.end() || !tab || c.left_out) return;
    FolderCompare& fc = *it->second;
    std::erase_if(fc.rows, [&](const FolderCompare::Row& r) { return r.rel == c.rel; });
    const i64 line = static_cast<i64>(tab->ed.buf.line_of(tab->ed.cursor()));
    fill(*tab, line);
    status_.redraw();
}

void FolderCompareFeature::fill(Doc& d, i64 at) {
    const auto it = cmps_.find(d.id);
    if (it == cmps_.end()) return;
    FolderCompare& fc = *it->second;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    fc.row_of_line.clear();
    auto line = [&](const std::string& s, u8 st, i64 row) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s + "\n";
        fc.row_of_line.push_back(row);
    };
    size_t n[4] = {};
    for (const FolderCompare::Row& r : fc.rows) ++n[r.kind];
    line("A  " + (tree_address(fc.a) ? tree_shown(fc.a) : fc.a), 3, -1);
    line("B  " + (tree_address(fc.b) ? tree_shown(fc.b) : fc.b), 3, -1);
    if (fc.running) line("comparing\xE2\x80\xA6", 4, -1);
    else if (!fc.why.empty()) line(fc.why, 0, -1);
    else if (fc.rows.empty()) line("The two folders are the same", 0, -1);
    if (!fc.running && !fc.rows.empty())
        line(std::to_string(n[0]) + " differ, " + std::to_string(n[1]) + " only in A, " + std::to_string(n[2]) + " only in B" +
                 (n[3] ? ", " + std::to_string(n[3]) + " a file on one side and a folder on the other" : std::string()) +
                 "  \xC2\xB7 Enter compares or opens, b copies to B, a to A, r again",
             4, -1);
    static const char* const kHead[] = {"Differ", "Only in A", "Only in B", "A file and a folder"};
    for (int k : {0, 1, 2, 3}) {
        if (!n[k]) continue;
        line("", 0, -1);
        line(std::string(kHead[k]) + " (" + std::to_string(n[k]) + ")", 3, -1);
        for (size_t i = 0; i < fc.rows.size(); ++i)
            if (fc.rows[i].kind == k) line("  " + fc.rows[i].rel, 0, static_cast<i64>(i));
    }
    i64 first = -1;
    for (size_t l = 0; l < fc.row_of_line.size() && first < 0; ++l)
        if (fc.row_of_line[l] >= 0) first = static_cast<i64>(l);
    // (Asked to stay on a line, it goes to a row: that one, or the nearest above it.)
    if (at >= 0) {
        at = std::min(at, static_cast<i64>(fc.row_of_line.size()) - 1);
        while (at > 0 && fc.row_of_line[static_cast<size_t>(at)] < 0) --at;
        if (at == 0) at = first;
    }
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), at >= 0 ? at : d.ed.cursor() == 0 ? first : -1, 2);
}

bool FolderCompareFeature::key(const SDL_KeyboardEvent& k) {
    const auto it = cmps_.find(docs_.front_doc()->id);
    if (it == cmps_.end()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    const std::shared_ptr<FolderCompare> fc = it->second;
    const u64 line = docs_.front_cursor_line();
    const i64 row = line < fc->row_of_line.size() ? fc->row_of_line[line] : -1;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (row < 0) return true;
            const FolderCompare::Row& r = fc->rows[static_cast<size_t>(row)];
            const std::string pa = fc->a + "/" + r.rel, pb = fc->b + "/" + r.rel;
            if (r.kind == 0) views_.hexdiff_files(pa, pb, "A/" + r.rel, "B/" + r.rel);
            else if (r.kind == 1 || r.kind == 2) {
                const std::string& path = r.kind == 1 ? pa : pb;
                if (fs_kind(path) == 2) status_.notify(r.rel + " is a folder, only in " + (r.kind == 1 ? "A" : "B") + ": there is nothing to compare it with");
                else docs_.open_file(path, true);
            }
            return true;
        }
        case SDLK_B:
        case SDLK_A:
            panels_.key_taken();
            if (row >= 0) copy(it->first, *fc, static_cast<size_t>(row), k.key == SDLK_B);
            return true;
        case SDLK_R:
            compare(fc->a, fc->b);
            panels_.key_taken();
            return true;
        default: return false;
    }
}

// (The tests.) The folder compare in front: its rows, each "kind rel"
// (go:REL: the cursor on that one first).
std::string FolderCompareFeature::dump(const std::string& what) {
    const auto it = cmps_.find(docs_.front_doc()->id);
    if (it == cmps_.end()) return "no folder compare";
    if (what.starts_with("go:"))
        for (size_t l = 0; l < it->second->row_of_line.size(); ++l)
            if (const i64 r = it->second->row_of_line[l]; r >= 0 && it->second->rows[static_cast<size_t>(r)].rel == what.substr(3)) {
                fill(*docs_.front_doc(), static_cast<i64>(l));
                break;
            }
    static const char* const kKind[] = {"differ", "a-only", "b-only", "kind"};
    std::string out = it->second->running || !it->second->copying.empty() ? "running" : it->second->why;
    for (const FolderCompare::Row& r : it->second->rows) out += (out.empty() ? "" : " | ") + std::string(kKind[r.kind]) + " " + r.rel;
    return out.empty() ? "same" : out;
}

}  // namespace blit
