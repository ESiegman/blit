// Comparing outside git: two folders side by side ("Compare two folders…",
// `git difftool -d`), and blit as git's difftool and mergetool (blit --diff
// A B, blit --merge LOCAL REMOTE BASE MERGED: instance.hpp's `compare`).
//
// A folder compare is `diff -rq` over the two (where they are, another
// machine too), in a tab: the files that differ, those only in A and those
// only in B. Enter on a file that differs compares the two; on one only on
// one side, opens it. r runs it again.

#include <sys/stat.h>

#include "app.hpp"
#include "remote.hpp"

namespace blit {

struct FolderCompare {
    std::string a, b;  // the folders (whole, ssh:// on another machine), no slash at the end
    struct Row {
        int kind = 0;  // 0 differ, 1 only in A, 2 only in B, 3 a file on one side and a folder on the other
        std::string rel;
    };
    std::vector<Row> rows;
    std::vector<i64> row_of_line;  // (each line of the tab's: its row, or -1)
    bool running = false;
    std::string why;  // (diff could not run)
};

namespace {

// `diff -rq A B`'s lines, read knowing A and B ("Files A/x and B/x differ",
// "Only in A/dir: x", "File A/x is a directory while file B/x is a regular
// file"): what is under each.
std::vector<FolderCompare::Row> folder_rows(std::string_view out, const std::string& a, const std::string& b) {
    std::vector<FolderCompare::Row> rows;
    auto under = [](std::string_view p, const std::string& root, std::string* rel) {
        if (p == root) return *rel = std::string(), true;
        if (p.size() <= root.size() || !p.starts_with(root) || p[root.size()] != '/') return false;
        *rel = std::string(p.substr(root.size() + 1));
        return true;
    };
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        const std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        FolderCompare::Row r;
        if (l.starts_with("Files ") && l.ends_with(" differ")) {
            // (Files A/rel and B/rel differ: rel's length from the line's)
            const size_t fixed = std::string_view("Files  and  differ").size() + a.size() + b.size() + 2;
            if (l.size() < fixed || (l.size() - fixed) % 2) continue;
            const size_t n = (l.size() - fixed) / 2;
            r.rel = std::string(l.substr(6 + a.size() + 1, n));
            r.kind = 0;
        } else if (l.starts_with("Only in ")) {
            const size_t colon = l.find(": ", 8);
            if (colon == std::string_view::npos) continue;
            const std::string_view dir = l.substr(8, colon - 8), name = l.substr(colon + 2);
            std::string rel;
            if (under(dir, a, &rel)) r.kind = 1;
            else if (under(dir, b, &rel)) r.kind = 2;
            else continue;
            r.rel = rel.empty() ? std::string(name) : rel + "/" + std::string(name);
        } else if (l.starts_with("File ") && l.find(" while file ") != std::string_view::npos) {
            const std::string_view p = l.substr(5, l.find(" is a ") - 5);
            if (!under(p, a, &r.rel)) continue;
            r.kind = 3;
        } else {
            continue;
        }
        rows.push_back(std::move(r));
    }
    std::ranges::sort(rows, [](const FolderCompare::Row& x, const FolderCompare::Row& y) { return x.rel < y.rel; });
    return rows;
}

std::string leaf_of(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string trimmed_dir(std::string p) {
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    return p;
}

bool is_dir(const std::string& p) {
    struct stat st;
    return !is_remote(p) && ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

}  // namespace

// "Compare two folders…": the first folder, then the second.
void App::folder_compare_ask() {
    const std::string* root = panel_root();
    find_choose(kFindFolder, "Compare the folder", root ? *root + "/" : std::string(), [this](const std::string& a) {
        if (a.empty()) return;
        const std::string first = is_remote(a) ? a : full_path(a);
        const size_t slash = trimmed_dir(first).find_last_of('/');
        find_choose(kFindFolder, "with the folder", slash == std::string::npos ? std::string() : first.substr(0, slash + 1), [this, first](const std::string& b) {
            if (b.empty()) return;
            folder_compare(first, is_remote(b) ? b : full_path(b));
        });
    });
}

u64 App::folder_compare(const std::string& a_in, const std::string& b_in) {
    const std::string a = trimmed_dir(a_in), b = trimmed_dir(b_in);
    std::string ha, hb, ta = a, tb = b;
    split_remote(a, &ha, &ta);
    split_remote(b, &hb, &tb);
    if (ha != hb) return notify("Both folders have to be on the same machine", 1), 0;
    const std::string title = leaf_of(a) + " \xE2\x87\x84 " + leaf_of(b) + " (folders)";
    u64 id = 0;
    for (const auto& [doc, fc] : folder_cmps_)
        if (fc->a == a && fc->b == b && find_doc(doc)) id = doc;
    Doc* d = debug_tab(id, title.c_str());
    auto& fc = folder_cmps_[id];
    if (!fc) fc = std::make_shared<FolderCompare>();
    fc->a = a, fc->b = b, fc->running = true;
    folder_compare_fill(*d);
    std::erase_if(folder_cmps_, [this](const auto& e) { return !find_doc(e.first); });
    host_run(ha, {"diff", "-rq", "-x", ".git", ta, tb}, std::string(), [this, id, ta, tb](int code, const std::string& out, const std::string& err) {
        const auto it = folder_cmps_.find(id);
        Doc* tab = find_doc(id);
        if (it == folder_cmps_.end() || !tab) return;
        FolderCompare& got = *it->second;
        got.running = false;
        got.why = code > 1 && out.empty() ? (err.empty() ? std::string("diff failed") : err) : std::string();
        got.rows = folder_rows(out, ta, tb);
        folder_compare_fill(*tab);
        dirty_ = true;
    });
    return id;
}

void App::folder_compare_fill(Doc& d) {
    const auto it = folder_cmps_.find(d.id);
    if (it == folder_cmps_.end()) return;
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
    line("A  " + fc.a, 3, -1);
    line("B  " + fc.b, 3, -1);
    if (fc.running) line("comparing\xE2\x80\xA6", 4, -1);
    else if (!fc.why.empty()) line(fc.why, 0, -1);
    else if (fc.rows.empty()) line("The two folders are the same", 0, -1);
    else
        line(std::to_string(n[0]) + " differ, " + std::to_string(n[1]) + " only in A, " + std::to_string(n[2]) + " only in B" +
                 (n[3] ? ", " + std::to_string(n[3]) + " a file on one side and a folder on the other" : std::string()) +
                 "  \xC2\xB7 Enter compares or opens, r again",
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
    debug_tab_fill(d, std::move(text), std::move(off), std::move(style), d.ed.cursor() == 0 ? first : -1, 2);
}

bool App::folder_compare_key(const SDL_KeyboardEvent& k) {
    const auto it = folder_cmps_.find(pane_->doc->id);
    if (it == folder_cmps_.end()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    const std::shared_ptr<FolderCompare> fc = it->second;
    const u64 line = pane_->doc->ed.buf.line_of(pane_->doc->ed.cursor());
    const i64 row = line < fc->row_of_line.size() ? fc->row_of_line[line] : -1;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (row < 0) return true;
            const FolderCompare::Row& r = fc->rows[static_cast<size_t>(row)];
            const std::string pa = fc->a + "/" + r.rel, pb = fc->b + "/" + r.rel;
            if (r.kind == 0) hexdiff_files(pa, pb, "A/" + r.rel, "B/" + r.rel);
            else if (r.kind == 1) open_path(pa.c_str());
            else if (r.kind == 2) open_path(pb.c_str());
            return true;
        }
        case SDLK_R:
            folder_compare(fc->a, fc->b);
            term_drop_text_ = true;
            return true;
        default: return false;
    }
}

// (The tests.) The folder compare in front: its rows, each "kind rel".
std::string App::folder_compare_dump() {
    const auto it = folder_cmps_.find(pane_->doc->id);
    if (it == folder_cmps_.end()) return "no folder compare";
    static const char* const kKind[] = {"differ", "a-only", "b-only", "kind"};
    std::string out = it->second->running ? "running" : "";
    for (const FolderCompare::Row& r : it->second->rows) out += (out.empty() ? "" : " | ") + std::string(kKind[r.kind]) + " " + r.rel;
    return out.empty() ? "same" : out;
}

// blit --diff A B and blit --merge LOCAL REMOTE BASE MERGED (and git
// difftool -d's two folders): the tab made, whose closing ends the wait
// (0: none made).
u64 App::compare_open(const std::string& how, const std::vector<std::string>& files) {
    if (how == "diff" && (files.size() == 2 || files.size() == 3)) {
        if (is_dir(files[0]) && is_dir(files[1])) return folder_compare(files[0], files[1]);
        // (git difftool's temporary files: the file's own name for both sides, where git gives it: blit --diff "$LOCAL" "$REMOTE" "$MERGED")
        const std::string name = files.size() == 3 ? leaf_of(files[2]) : std::string();
        return hexdiff_files(files[0], files[1], name.empty() ? std::string() : name + " (A)", name.empty() ? std::string() : name + " (B)");
    }
    if (how == "merge" && files.size() == 4) return merge_files(files[0], files[1], files[2], files[3]);
    notify("blit --diff takes two files or folders; blit --merge takes LOCAL REMOTE BASE MERGED", 1);
    return 0;
}

}  // namespace blit
