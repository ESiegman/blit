#include "foldercmp.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "fsio.hpp"
#include "remote.hpp"
#include "treehost.hpp"
#include "vfs.hpp"

namespace blit {

std::vector<FolderDiffRow> folder_diff_read(std::string_view out, const std::string& a, const std::string& b) {
    std::vector<FolderDiffRow> rows;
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
        FolderDiffRow r;
        if (l.starts_with("Files ") && l.ends_with(" differ")) {
            // (Files A/rel and B/rel differ: rel's length from the line's)
            const size_t fixed = std::string_view("Files  and  differ").size() + a.size() + b.size() + 2;
            if (l.size() < fixed || (l.size() - fixed) % 2) continue;
            const size_t n = (l.size() - fixed) / 2;
            r.rel = std::string(l.substr(6 + a.size() + 1, n));
            r.kind = 0;
        } else if (l.starts_with("Only in ")) {
            // (The folder first, by which of the two it is or is in: either's
            // own path may have a ": " in it. Of two that could be, the longer.)
            const std::string_view rest = l.substr(8);
            std::string rel;
            std::string_view name;
            auto in = [&](const std::string& root) {
                if (!rest.starts_with(root)) return false;
                const size_t colon = rest.find(": ", root.size());
                if (colon == std::string_view::npos || !under(rest.substr(0, colon), root, &rel)) return false;
                name = rest.substr(colon + 2);
                return true;
            };
            const bool a_first = a.size() >= b.size();
            if (in(a_first ? a : b)) r.kind = a_first ? 1 : 2;
            else if (in(a_first ? b : a)) r.kind = a_first ? 2 : 1;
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
    std::ranges::sort(rows, [](const FolderDiffRow& x, const FolderDiffRow& y) { return x.rel < y.rel; });
    return rows;
}

std::string folder_diff_why(int status, std::string_view out, std::string_view err, const std::vector<FolderDiffRow>& rows) {
    const auto first = [](std::string_view s) { return std::string(s.substr(0, s.find('\n'))); };
    if (status == 0) return {};
    if (status == 1) return rows.empty() ? "The folders differ, but what diff said of it could not be read: " + first(out) : std::string();
    const std::string said = first(!err.empty() ? err : rows.empty() ? out : std::string_view());
    return (rows.empty() ? "The folders could not be compared" : "Not everything could be compared") + (said.empty() ? std::string(rows.empty() ? ": diff could not be run" : "") : ": " + said);
}

namespace {

constexpr u64 kComparedMost = 1ull << 30;  // (a file larger than this is said to differ)

// One of the two: its files by their paths from it, and the folders they are in.
struct CompareSide {
    struct File {
        const TreeHost::Entry* entry = nullptr;  // (in a commit or an image)
        bool link = false;
        std::string to;  // (a link's: where it leads)
        u64 size = ~0ull;  // (not known: a commit's, until it is read)
    };
    std::string root, there;
    std::shared_ptr<TreeHost> tree;  // (null: a folder on a disk, here or on another machine)
    bool commit = false;
    std::map<std::string, File> files;
    std::set<std::string, std::less<>> folders;

    void add(const std::string& rel, File f) {
        for (size_t slash = rel.rfind('/'); slash != std::string::npos && slash > 0; slash = rel.rfind('/', slash - 1))
            if (!folders.insert(rel.substr(0, slash)).second) break;
        files.emplace(rel, std::move(f));
    }

    bool open(const std::string& path, std::string* why) {
        root = path;
        if (!tree_address(path)) return true;
        const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
        tree = r ? r->tree() : nullptr;
        if (!tree) return *why = remote_error(path), false;
        TreeAddress a;
        commit = tree_address_read(path, &a) && a.scheme == "git";
        std::vector<RemoteEntry> list;
        if (!tree->list(there, &list)) return *why = "There is no folder " + tree_shown(path), false;
        there = tree->realpath(there);  // (what is under it, by its own path)
        const size_t cut = there == "/" ? 0 : there.size();
        for (const TreeHost::Entry* e : tree->under(there)) {
            File f;
            f.entry = e, f.link = e->kind == TreeHost::kLink, f.to = e->link;
            if (RemoteStat st; !commit && !f.link && tree->stat("/" + e->path, &st)) f.size = st.size;
            add(e->path.substr(cut), std::move(f));
        }
        return true;
    }

    // A disk's folder, `tracked` alone where that can be told.
    bool walk(const FolderTracked& tracked, bool against_commit, std::string* why, const std::stop_token& stop) {
        if (tree) return true;
        const bool far = is_remote(root);
        if (!far && fs_kind(root) != 2) return *why = "There is no folder " + root, false;
        std::vector<std::string> known;
        if (against_commit && tracked && tracked(root, &known, stop)) {
            for (const std::string& rel : known) here(rel, far);
            return true;
        }
        std::vector<std::string> todo{std::string()};
        while (!todo.empty() && !stop.stop_requested()) {
            const std::string dir = std::move(todo.back());
            todo.pop_back();
            for (const FsEntry& e : fs_list(dir.empty() ? root : root + "/" + dir)) {
                if (e.name == ".git" || e.name == "." || e.name == "..") continue;
                const std::string rel = dir.empty() ? e.name : dir + "/" + e.name;
                std::error_code ec;
                if (e.dir && (far || !std::filesystem::is_symlink(root + "/" + rel, ec))) todo.push_back(rel);
                else here(rel, far);
            }
        }
        return true;
    }
    void here(const std::string& rel, bool far) {
        File f;
        const std::string path = root + "/" + rel;
        if (!far) {
            std::error_code ec;
            const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
            if (ec || !std::filesystem::exists(st) || std::filesystem::is_directory(st)) return;  // (deleted, and not committed so; a submodule)
            f.link = std::filesystem::is_symlink(st);
            if (f.link) f.to = std::filesystem::read_symlink(path, ec).string();
            else if (std::filesystem::is_regular_file(st)) f.size = std::filesystem::file_size(path, ec);
            else return;
        }
        add(rel, std::move(f));
    }

    bool read(const std::string& rel, std::string* bytes, const std::stop_token& stop) const {
        std::string why;
        if (tree) return tree->read((there == "/" ? std::string() : there) + "/" + rel, 0, ~0ull, kComparedMost, bytes, stop) == kReadOk;
        return fs_read_whole(root + "/" + rel, bytes, &why, kComparedMost, stop);
    }
};

}  // namespace

bool folder_compare(const std::string& a, const std::string& b, const FolderTracked& tracked, std::vector<FolderDiffRow>* rows, std::string* why, std::stop_token stop) {
    rows->clear();
    CompareSide sa, sb;
    if (!sa.open(a, why) || !sb.open(b, why) || !sa.walk(tracked, sb.commit, why, stop) || !sb.walk(tracked, sa.commit, why, stop)) return false;
    // Those only one has: the highest folder of theirs that the other has not.
    const auto only = [&](const CompareSide& in, const CompareSide& other, int kind) {
        std::set<std::string> said;
        for (const auto& [rel, _] : in.files) {
            if (other.files.contains(rel)) continue;
            std::string row = rel;
            int is = other.folders.contains(rel) ? 3 : kind;
            for (size_t slash = rel.find('/'); slash != std::string::npos && is != 3; slash = rel.find('/', slash + 1)) {
                const std::string dir = rel.substr(0, slash);
                if (other.folders.contains(dir)) continue;
                row = dir;
                if (other.files.contains(dir)) is = 3;
                break;
            }
            if ((is != 3 || kind == 1) && said.insert(row).second) rows->push_back({is, row});
        }
    };
    only(sa, sb, 1);
    only(sb, sa, 2);
    // Those both have: by what can be told without reading them first.
    std::vector<std::string> ask;
    for (const auto& [rel, fa] : sa.files) {
        const auto it = sb.files.find(rel);
        if (it == sb.files.end()) continue;
        const CompareSide::File& fb = it->second;
        // (Another machine's links are not told from what they lead to: read as that.)
        const bool told = !(is_remote(a) && !sa.tree) && !(is_remote(b) && !sb.tree);
        if (told && (fa.link || fb.link)) {
            if (fa.link != fb.link || fa.to != fb.to) rows->push_back({0, rel});
            continue;
        }
        const std::string ma = sa.tree ? sa.tree->mark(*fa.entry) : std::string(), mb = sb.tree ? sb.tree->mark(*fb.entry) : std::string();
        if (!ma.empty() && ma.size() == mb.size()) {
            if (ma != mb) rows->push_back({0, rel});
            continue;
        }
        if (fa.size != ~0ull && fb.size != ~0ull && fa.size != fb.size) {
            rows->push_back({0, rel});
            continue;
        }
        ask.push_back(rel);
    }
    // A commit's against a disk's: as git would tell them apart.
    const CompareSide& tree = sa.commit || !sb.tree ? sa : sb;  // (the commit, whose files come fastest many at a time)
    const CompareSide& other = &tree == &sa ? sb : sa;
    if (tree.commit && !other.tree && !ask.empty())
        if (const std::vector<std::string> marks = tree.tree->marks_of(other.root, ask, stop); marks.size() == ask.size()) {
            for (size_t i = 0; i < ask.size(); ++i)
                if (marks[i] != tree.tree->mark(*tree.files.at(ask[i]).entry)) rows->push_back({0, ask[i]});
            ask.clear();
        }
    // The rest read.
    std::map<const TreeHost::Entry*, std::string> rel_of;
    std::vector<const TreeHost::Entry*> files;
    for (const std::string& rel : ask) files.push_back(tree.files.at(rel).entry), rel_of[files.back()] = rel;
    if (!files.empty())
        tree.tree->take_all(files, kComparedMost, [&](const TreeHost::Entry& e, const std::string* bytes) {
            const std::string& rel = rel_of[&e];
            std::string theirs;
            if (!bytes || !other.read(rel, &theirs, stop) || theirs != *bytes) rows->push_back({0, rel});
            return !stop.stop_requested();
        }, stop);
    std::ranges::sort(*rows, [](const FolderDiffRow& x, const FolderDiffRow& y) { return x.rel < y.rel; });
    return !stop.stop_requested() || (*why = "stopped", false);
}

}  // namespace blit
