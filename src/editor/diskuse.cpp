// The disk use of a folder (diskuse.hpp).
#include "diskuse.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <set>
#include <unordered_map>
#include <utility>

#include "amount.hpp"
#include "squarify.hpp"

namespace blit {

DiskTree::DiskTree() {
    DiskNode r;
    r.dir = true;
    nodes.push_back(std::move(r));
}

u32 DiskTree::add(u32 parent, std::string name, bool dir, u64 own) {
    const u32 n = static_cast<u32>(nodes.size());
    DiskNode x;
    x.name = std::move(name), x.dir = dir, x.own = own, x.parent = parent;
    nodes.push_back(std::move(x));
    nodes[parent].kids.push_back(n);
    return n;
}

std::string DiskTree::rel(u32 n) const {
    std::string p;
    while (n != 0 && n < nodes.size()) {
        p = nodes[n].name + (p.empty() ? "" : "/" + p);
        n = nodes[n].parent;
    }
    return p;
}

u32 DiskTree::folder_at(std::string_view rel) const {
    u32 at = 0;
    for (size_t p = 0; p < rel.size();) {
        const size_t end = std::min(rel.find('/', p), rel.size());
        const std::string_view name = rel.substr(p, end - p);
        const auto k = std::ranges::find_if(nodes[at].kids, [&](u32 n) { return nodes[n].dir && nodes[n].name == name; });
        if (k == nodes[at].kids.end()) break;
        at = *k;
        p = end + 1;
    }
    return at;
}

void DiskTree::take_out(u32 n) {
    if (n == 0 || n >= nodes.size()) return;
    auto by_size = [&](u32 a, u32 b) {
        const DiskNode &x = nodes[a], &y = nodes[b];
        return x.size != y.size ? x.size > y.size : x.name < y.name;
    };
    const u64 size = nodes[n].size, files = nodes[n].files;
    if (!std::erase(nodes[nodes[n].parent].kids, n)) return;  // (out already)
    for (u32 at = nodes[n].parent;; at = nodes[at].parent) {
        nodes[at].size -= size, nodes[at].files -= files;
        if (at == 0) return;
        std::ranges::sort(nodes[nodes[at].parent].kids, by_size);  // (smaller now: its place among the others)
    }
}

std::string DiskTree::path(u32 n) const {
    const std::string r = rel(n);
    return r.empty() ? root : root + (root.ends_with('/') ? "" : "/") + r;
}

DiskTree disk_tree(std::string root, const std::vector<DiskEntry>& entries) {
    DiskTree t;
    t.root = std::move(root);
    std::unordered_map<std::string, u32> dirs = {{"", 0}};
    // (A folder by its path, made, with those above it, where it is not yet.)
    auto dir_of = [&](auto&& self, const std::string& rel) -> u32 {
        if (const auto it = dirs.find(rel); it != dirs.end()) return it->second;
        const size_t slash = rel.rfind('/');
        const u32 up = self(self, slash == std::string::npos ? std::string() : rel.substr(0, slash));
        const u32 n = t.add(up, slash == std::string::npos ? rel : rel.substr(slash + 1), true, 0);
        dirs[rel] = n;
        return n;
    };
    for (const DiskEntry& e : entries) {
        if (e.rel.empty()) {
            t.nodes[0].own += e.own;
            continue;
        }
        if (e.dir) {
            t.nodes[dir_of(dir_of, e.rel)].own += e.own;
            continue;
        }
        const size_t slash = e.rel.rfind('/');
        const u32 up = dir_of(dir_of, slash == std::string::npos ? std::string() : e.rel.substr(0, slash));
        t.add(up, slash == std::string::npos ? e.rel : e.rel.substr(slash + 1), false, e.own);
    }
    disk_sum(&t);
    return t;
}

void disk_sum(DiskTree* t) {
    // (Children come after their parents: summed from the last node back.)
    for (DiskNode& n : t->nodes) n.size = n.own, n.files = n.dir ? 0 : 1;
    for (size_t i = t->nodes.size(); i-- > 1;) {
        DiskNode& n = t->nodes[i];
        t->nodes[n.parent].size += n.size;
        t->nodes[n.parent].files += n.files;
    }
    for (DiskNode& n : t->nodes)
        std::ranges::sort(n.kids, [&](u32 a, u32 b) {
            const DiskNode &x = t->nodes[a], &y = t->nodes[b];
            return x.size != y.size ? x.size > y.size : x.name < y.name;
        });
}

bool disk_scan(const std::string& root, std::stop_token stop, DiskTree* out, std::string* why) {
    *out = DiskTree();
    out->root = root;
    struct stat st{};
    // (The folder asked for may be a link to one; a link in it is never followed.)
    if (::stat(root.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return *why = root + " is not a folder that can be read", false;
    const dev_t dev = st.st_dev;
    out->nodes[0].own = static_cast<u64>(st.st_blocks) * 512;
    std::set<std::pair<dev_t, ino_t>> linked;  // (files with more than one name: counted at the first)
    std::vector<std::pair<u32, std::string>> todo = {{0, root}};
    u64 seen = 0;
    while (!todo.empty()) {
        if (stop.stop_requested()) return *why = "stopped", false;
        auto [node, dir] = std::move(todo.back());
        todo.pop_back();
        const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | (node ? O_NOFOLLOW : 0) | O_CLOEXEC);
        DIR* d = fd >= 0 ? ::fdopendir(fd) : nullptr;
        if (!d) {
            if (fd >= 0) ::close(fd);
            ++out->unread;
            continue;
        }
        while (const dirent* e = ::readdir(d)) {
            const char* name = e->d_name;
            if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) continue;
            if ((++seen & 1023) == 0 && stop.stop_requested()) break;
            struct stat s{};
            if (::fstatat(::dirfd(d), name, &s, AT_SYMLINK_NOFOLLOW) != 0) continue;
            if (out->nodes.size() >= DiskTree::kMost) {
                out->cut = true;
                break;
            }
            const bool is_dir = S_ISDIR(s.st_mode);
            if (is_dir && s.st_dev != dev) continue;  // (another disk mounted here)
            if (!is_dir && s.st_nlink > 1 && !linked.insert({s.st_dev, s.st_ino}).second) continue;
            const u32 n = out->add(node, name, is_dir, static_cast<u64>(s.st_blocks) * 512);
            if (is_dir) todo.push_back({n, dir + (dir.ends_with('/') ? "" : "/") + name});
        }
        ::closedir(d);
        if (out->cut) break;
    }
    if (stop.stop_requested()) return *why = "stopped", false;
    disk_sum(out);
    return true;
}

std::vector<DiskBox> disk_treemap(const DiskTree& t, u32 node, float x, float y, float w, float h, int depth, float pad, float top, size_t most) {
    std::vector<DiskBox> out;
    if (node >= t.nodes.size()) return out;
    most = std::max<size_t>(most, 1);
    // (Its children, largest first (disk_sum); past `most` of them the rest as one.)
    const auto size = [&](u32 of, size_t k) {
        const std::vector<u32>& kids = t.nodes[of].kids;
        if (k < most) return t.nodes[kids[k]].size;
        u64 rest = 0;
        for (; k < kids.size(); ++k) rest += t.nodes[kids[k]].size;
        return rest;
    };
    SquareNest nest;
    nest.depth = depth, nest.pad = pad, nest.top = top;
    nest.sizes = [&](u32 of, int) {
        std::vector<double> sizes(std::min(t.nodes[of].kids.size(), most + 1));
        for (size_t k = 0; k < sizes.size(); ++k) sizes[k] = static_cast<double>(size(of, k));
        return sizes;
    };
    nest.take = [&](u32 of, const SquareBox& s, int level) {
        const u32 n = s.item < most ? t.nodes[of].kids[s.item] : DiskBox::kRest;
        out.push_back({n, of, size(of, s.item), s.x, s.y, s.w, s.h, level});
        return n == DiskBox::kRest || t.nodes[n].kids.empty() ? SquareNest::kLeaf : n;
    };
    squarify_nested(nest, node, x, y, w, h);
    return out;
}

}  // namespace blit
