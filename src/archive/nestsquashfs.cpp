// SquashFS 4 (nest.hpp), a router's or an embedded Linux's root filesystem:
// its superblock, inode, directory and fragment tables, each file's blocks
// unpacked by the packing it names (a row of kPackers each).
#include <algorithm>
#include <set>
#include <unordered_map>

#include "nest.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

struct Packer {
    const char* name;
    bool (*unpack)(std::string_view in, u64 most, std::string* out, std::string* why);  // (null: not known)
};
template <bool (*F)(std::string_view, u64, std::string*, u64*, std::string*)>
bool whole(std::string_view in, u64 most, std::string* out, std::string* why) {
    u64 used = 0;
    return F(in, most, out, &used, why);
}
const Packer* packer(u32 id) {  // (by the superblock's number)
    static constexpr Packer kPackers[] = {{"?", nullptr}, {"gzip", whole<unpack_zlib>}, {"lzma", whole<unpack_lzma>}, {"lzo", unpack_lzo_block}, {"xz", whole<unpack_xz>}, {"lz4", unpack_lz4_block}, {"zstd", whole<unpack_zstd>}};
    return &kPackers[id < std::size(kPackers) ? id : 0];
}

struct Inode {
    u32 type = 0;  // 1 a folder, 2 a file, 3 a link
    u64 size = 0, blocks = 0;
    u32 fragment = ~0u, in_fragment = 0;
    std::vector<u32> sizes;
    u32 dir_block = 0, dir_offset = 0;
    std::string link;
};

struct Squash {
    std::string_view b;
    std::shared_ptr<const void> held;
    const Packer* pack = nullptr;
    u32 block = 0;
    u64 inode_table = 0, dir_table = 0;
    // The inode and directory tables unpacked, and where each of their
    // blocks came to.
    std::string inodes, dirs;
    std::unordered_map<u64, u64> inode_at, dir_at;
    struct Fragment {
        u64 at = 0;
        u32 size = 0;
    };
    std::vector<Fragment> fragments;
    std::vector<Inode> files;  // (an entry's `at` is its number here)

    // A block of metadata at *at, stepped over.
    bool meta(u64* at, std::string* out, std::string* why) const {
        PackedBytes r{b};
        const u32 head = static_cast<u32>(r.at(*at, 2)), n = head & 0x7FFF;
        if (!r.ok || !n || !r.has(*at + 2, n)) return *why = "its tables run past its end", false;
        const std::string_view in = r.cut(*at + 2, n);
        *at += 2 + n;
        if (head & 0x8000) return out->append(in), true;
        return pack->unpack(in, 8192, out, why);
    }
    bool table(u64 from, u64 to, std::string* out, std::unordered_map<u64, u64>* where, std::string* why) const {
        for (u64 at = from; at < to;) {
            (*where)[at - from] = out->size();
            if (!meta(&at, out, why)) return false;
            if (out->size() > kNestMost) return *why = "larger than blit unpacks", false;
        }
        return true;
    }

    bool inode(u64 ref, Inode* n) const {
        const auto it = inode_at.find(ref >> 16);
        if (it == inode_at.end()) return false;
        PackedBytes r{inodes};
        u64 p = it->second + (ref & 0xFFFF);
        const u32 type = r.u16_at(p);
        p += 16;
        n->type = type > 7 ? type - 7 : type;
        u64 list = 0;
        switch (type) {
            case 1: n->dir_block = r.u32_at(p), n->size = r.u16_at(p + 8), n->dir_offset = r.u16_at(p + 10); break;
            case 8: n->size = r.u32_at(p + 4), n->dir_block = r.u32_at(p + 8), n->dir_offset = r.u16_at(p + 18); break;
            case 2: n->blocks = r.u32_at(p), n->fragment = r.u32_at(p + 4), n->in_fragment = r.u32_at(p + 8), n->size = r.u32_at(p + 12), list = p + 16; break;
            case 9: n->blocks = r.at(p, 8), n->size = r.at(p + 8, 8), n->fragment = r.u32_at(p + 28), n->in_fragment = r.u32_at(p + 32), list = p + 40; break;
            case 3:
            case 10: n->size = r.u32_at(p + 4), n->link = nest_plain(r.cut(p + 8, std::min<u64>(n->size, 65536)), 65536); break;
            default: break;  // (devices and the like: nothing to open)
        }
        if (list) {
            const u64 count = n->fragment == ~0u ? (n->size + block - 1) / block : n->size / block;
            if (!r.ok || count > inodes.size() / 4 || !r.has(list, count * 4)) return false;
            for (u64 i = 0; i < count; ++i) n->sizes.push_back(r.u32_at(list + i * 4));
        }
        return r.ok;
    }

    bool take(const Inode& n, std::string* out, std::string* why) const {
        PackedBytes r{b};
        if (n.size > kNestMost) return *why = "larger than blit unpacks", false;
        u64 at = n.blocks;
        for (const u32 s : n.sizes) {
            const u32 len = s & 0xFFFFFF;
            const u64 want = std::min<u64>(block, n.size - out->size()), before = out->size();
            if (!len) {  // (a hole)
                out->append(static_cast<size_t>(want), '\0');
                continue;
            }
            if (!r.has(at, len)) return *why = "its blocks run past the end", false;
            if (s & 1 << 24) out->append(r.cut(at, std::min<u64>(len, want)));
            else if (!pack->unpack(r.cut(at, len), block, out, why)) return false;
            if (out->size() - before != want) return *why = "damaged", false;
            at += len;
        }
        if (n.fragment != ~0u && out->size() < n.size) {
            if (n.fragment >= fragments.size()) return *why = "damaged", false;
            const Fragment& f = fragments[n.fragment];
            const u32 len = f.size & 0xFFFFFF;
            if (!r.has(f.at, len)) return *why = "its last piece runs past the end", false;
            std::string piece;
            if (f.size & 1 << 24) piece = r.cut(f.at, len);
            else if (!pack->unpack(r.cut(f.at, len), block, &piece, why)) return false;
            const u64 want = n.size - out->size();
            if (n.in_fragment > piece.size() || want > piece.size() - n.in_fragment) return *why = "damaged", false;
            out->append(piece, n.in_fragment, static_cast<size_t>(want));
        }
        return out->size() == n.size ? true : (*why = "damaged", false);
    }

    // A folder's entries, and what is in them.
    void list(const Inode& dir, const std::string& path, int depth, std::set<std::pair<u32, u32>>* seen, Archive* out) {
        if (dir.size <= 3 || depth > 64 || !seen->emplace(dir.dir_block, dir.dir_offset).second) return;
        const auto it = dir_at.find(dir.dir_block);
        if (it == dir_at.end()) return;
        PackedBytes r{dirs};
        u64 p = it->second + dir.dir_offset;
        const u64 end = p + dir.size - 3;
        while (p + 12 <= end && r.ok) {
            const u32 count = r.u32_at(p), start = r.u32_at(p + 4);
            p += 12;
            if (count >= 256) return;
            for (u32 i = 0; i <= count && r.ok && p < end; ++i) {
                const u32 offset = r.u16_at(p), len = r.u16_at(p + 6) + 1u;
                const std::string_view name = r.cut(p + 8, len);
                p += 8 + len;
                Inode n;
                if (!nest_name_ok(name) || out->entries.size() >= kNestFiles || !inode(u64{start} << 16 | offset, &n) || n.type < 1 || n.type > 3) continue;
                ArchiveEntry e;
                e.path = path + std::string(name), e.dir = n.type == 1, e.link = n.link;
                e.size = n.type == 2 ? n.size : 0;
                if (n.type == 2) e.at = files.size(), files.push_back(n);
                const std::string under = e.path + "/";
                out->entries.push_back(std::move(e));
                if (n.type == 1) list(n, under, depth + 1, seen, out);
            }
        }
    }
};

bool here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    const u32 block = r.u32_at(12), log = r.u16_at(22), pack = r.u16_at(20);
    const u64 used = r.at(40, 8);
    if (!r.ok || r.u16_at(28) != 4 || log < 12 || log > 20 || block != 1u << log || used < 96 || used > (u64{1} << 40) || !pack || pack > 6) return false;
    f->size = (used + 4095) / 4096 * 4096;  // (as its maker pads it)
    if (f->size > r.b.size()) f->size = std::max<u64>(used, 96);
    const u32 inodes = r.u32_at(4);
    f->what = "4." + std::to_string(r.u16_at(30)) + ", packed by " + packer(pack)->name + ", " + std::to_string(inodes) + (inodes == 1 ? " file or folder" : " files and folders") + (used > r.b.size() ? ", cut short" : "");
    return true;
}

bool open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string* why) {
    const auto s = std::make_shared<Squash>();
    s->b = b, s->held = std::move(held);
    PackedBytes r{b};
    s->block = r.u32_at(12);
    if (s->block < 4096 || s->block > 1u << 20) return *why = "damaged", false;
    s->pack = packer(r.u16_at(20));
    if (!s->pack->unpack) return *why = "packed in a way blit does not unpack", false;
    const u32 pieces = r.u32_at(16);
    const u64 root = r.at(32, 8), ids = r.at(48, 8), fragments = r.at(80, 8), exports = r.at(88, 8);
    s->inode_table = r.at(64, 8), s->dir_table = r.at(72, 8);
    if (!r.ok || s->inode_table > s->dir_table || s->dir_table > b.size()) return *why = "damaged", false;
    // (A table of pointers ends where the first block it points to begins.)
    u64 dirs_end = b.size();
    for (const u64 t : {fragments, exports, ids}) {
        if (t == ~0ull || !r.has(t, 8)) continue;
        for (const u64 end : {t, r.at(t, 8)})
            if (end > s->dir_table) dirs_end = std::min(dirs_end, end);
    }
    if (!s->table(s->inode_table, s->dir_table, &s->inodes, &s->inode_at, why)) return false;
    if (!s->table(s->dir_table, dirs_end, &s->dirs, &s->dir_at, why)) return false;
    if (pieces && fragments != ~0ull) {
        std::string all;
        for (u64 i = 0; i < (u64{pieces} + 511) / 512; ++i) {
            u64 at = r.at(fragments + i * 8, 8);
            if (!r.ok || !s->meta(&at, &all, why)) return *why = "damaged", false;
        }
        PackedBytes t{all};
        for (u64 i = 0; i < pieces; ++i) s->fragments.push_back({t.at(i * 16, 8), t.u32_at(i * 16 + 8)});
        if (!t.ok) return *why = "damaged", false;
    }
    Inode top;
    if (!s->inode(root, &top) || top.type != 1) return *why = "its first folder is not there", false;
    std::set<std::pair<u32, u32>> seen;
    s->list(top, "", 0, &seen, out);
    out->take = [s](const ArchiveEntry& e, std::string* bytes, std::string* no) { return s->take(s->files[static_cast<size_t>(e.at)], bytes, no); };
    return true;
}

}  // namespace

const NestKind kNestSquashfs = {"SquashFS", NestKind::kFilesystem, ".squashfs", {"hsqs"sv}, 0, here, open, ""};

}  // namespace blit
