// ext2, ext3 and ext4 (nest.hpp): an embedded Linux's root filesystem on an
// SD card or eMMC. Files by extents or by the older block pointers; the
// journal is not replayed, so one taken from a running system is as its
// last checkpoint left it.
#include <algorithm>
#include <set>

#include "nest.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

constexpr u32 k64Bit = 0x80, kEncrypted = 0x10000, kMetaGroups = 0x10;

struct Inode {
    u32 mode = 0, flags = 0;
    u64 size = 0;
    std::string_view block;  // (its 60 bytes of pointers)
};

struct Ext {
    std::string_view b;
    std::shared_ptr<const void> held;
    u32 block = 0, first = 0, per_group = 0, inode_size = 0, incompat = 0, group_size = 32, inodes = 0;
    u64 blocks = 0;

    bool read(std::string_view bytes) {
        b = bytes;
        PackedBytes r{b};
        const u64 s = 1024;
        const u32 log = r.u32_at(s + 24);
        inodes = r.u32_at(s), blocks = r.u32_at(s + 4), first = r.u32_at(s + 20), per_group = r.u32_at(s + 40);
        const u32 rev = r.u32_at(s + 76), in_group = r.u32_at(s + 32);
        inode_size = rev ? r.u16_at(s + 88) : 128u;
        incompat = rev ? r.u32_at(s + 96) : 0u;
        if (incompat & k64Bit) blocks |= u64{r.u32_at(s + 336)} << 32, group_size = r.u16_at(s + 254);
        if (!r.ok || r.u16_at(s + 56) != 0xEF53 || log > 6 || rev > 1) return false;
        block = 1024u << log;
        return inodes && blocks && blocks < u64{1} << 40 && per_group && in_group && in_group <= block * 8 && first == (block == 1024 ? 1u : 0u) && inode_size >= 128 && inode_size <= block && !(inode_size & (inode_size - 1)) &&
               group_size >= 32 && group_size <= 1024;
    }
    std::string_view at_block(u64 n) const {
        if (n >= blocks || n > b.size() / block) return {};
        return b.substr(static_cast<size_t>(std::min<u64>(n * block, b.size())), block);
    }
    bool inode(u32 n, Inode* out) const {
        if (!n || n > inodes) return false;
        PackedBytes r{b};
        const u64 group = u64{first + 1} * block + u64{(n - 1) / per_group} * group_size;
        const u64 table = r.u32_at(group + 8) | (group_size >= 64 ? u64{r.u32_at(group + 40)} << 32 : 0);
        if (!r.ok || table >= blocks) return false;
        const u64 at = table * block + u64{(n - 1) % per_group} * inode_size;
        out->mode = r.u16_at(at), out->size = r.u32_at(at + 4), out->flags = r.u32_at(at + 32);
        if ((out->mode & 0170000) == 0100000) out->size |= u64{r.u32_at(at + 108)} << 32;
        out->block = r.cut(at + 40, 60);
        return r.ok;
    }

    // A piece of a file put where it goes in *out.
    void put(u64 from, u64 where, std::string* out) const {
        const u64 at = where * block;
        if (at >= out->size()) return;
        const std::string_view in = at_block(from);
        std::copy_n(in.data(), std::min<u64>(in.size(), out->size() - at), out->data() + at);
    }
    bool extents(std::string_view node, int depth, u64* left, std::string* out) const {
        PackedBytes r{node};
        const u32 count = r.u16_at(2), below = r.u16_at(6);
        if (r.u16_at(0) != 0xF30A || depth > 5) return false;
        for (u32 i = 0; i < count; ++i) {
            const u64 e = 12 + u64{i} * 12;
            const u32 where = r.u32_at(e);
            if (below) {
                const std::string_view next = at_block(r.u32_at(e + 4) | u64{r.u16_at(e + 8)} << 32);
                if (!r.ok || !(*left)-- || !extents(next, depth + 1, left, out)) return false;
                continue;
            }
            u32 len = r.u16_at(e + 4);
            const u64 from = r.u32_at(e + 8) | u64{r.u16_at(e + 6)} << 32;
            if (!r.ok) return false;
            if (len > 32768) continue;  // (given room, not written: zeroes)
            for (u32 k = 0; k < len; ++k) put(from + k, u64{where} + k, out);
        }
        return true;
    }
    void pointers(std::string_view node, int level, u64* where, std::string* out) const {
        PackedBytes r{node};
        for (u64 i = 0; i + 4 <= node.size() && *where * block < out->size(); i += 4) {
            const u32 p = r.u32_at(i);
            u64 span = 1;
            for (int k = 0; k < level; ++k) span *= block / 4;
            if (!p) *where += span;
            else if (level) pointers(at_block(p), level - 1, where, out);
            else put(p, (*where)++, out);
        }
    }
    bool take(const Inode& n, std::string* out, std::string* why) const {
        if (n.size > kNestMost) return *why = "larger than blit unpacks", false;
        if (n.flags & 0x800) return *why = "encrypted", false;
        if (n.flags & 0x10000000) {  // (so small that it is in its inode)
            if (n.size > 60) return *why = "kept in its inode's attributes, which blit does not read", false;
            return out->assign(n.block.substr(0, static_cast<size_t>(n.size))), true;
        }
        if (n.size / 2048 > b.size()) return *why = "damaged", false;
        out->assign(static_cast<size_t>(n.size), '\0');
        if (n.flags & 0x80000) {
            u64 left = b.size() / block + 1;
            return extents(n.block, 0, &left, out) ? true : (*why = "damaged", false);
        }
        u64 where = 0;
        pointers(n.block.substr(0, 48), 0, &where, out);
        for (int level = 1; level <= 3; ++level) {
            if (where * block >= out->size()) break;
            pointers(n.block.substr(44 + static_cast<size_t>(level) * 4, 4), level, &where, out);
        }
        return true;
    }

    void list(u32 number, const std::string& path, int depth, std::set<u32>* seen, Archive* out) const {
        Inode dir;
        std::string bytes, why;
        if (depth > 64 || !seen->insert(number).second || !inode(number, &dir) || dir.size > (u64{64} << 20) || !take(dir, &bytes, &why)) return;
        PackedBytes r{bytes};
        for (u64 at = dir.flags & 0x10000000 ? 4 : 0; at + 8 <= bytes.size() && out->entries.size() < kNestFiles;) {
            const u32 n = r.u32_at(at), len = r.u16_at(at + 4);
            const std::string_view name = r.cut(at + 8, r.at(at + 6, 1));
            if (len < 8) return;
            at += len;
            Inode f;
            if (!n || !nest_name_ok(name) || !inode(n, &f)) continue;
            const u32 type = f.mode & 0170000;
            if (type != 0040000 && type != 0100000 && type != 0120000) continue;
            ArchiveEntry e;
            e.path = path + std::string(name), e.dir = type == 0040000, e.at = n;
            if (type == 0100000) e.size = f.size;
            if (type == 0120000) {
                std::string to;
                if (f.size < 60 && !(f.flags & 0x80000)) to = f.block.substr(0, static_cast<size_t>(f.size));
                else if (f.size <= 4096) take(f, &to, &why);
                e.link = nest_plain(to, 4096);
                if (e.link.empty()) e.link = "?";
            }
            const std::string under = e.path + "/";
            const bool into = e.dir;
            out->entries.push_back(std::move(e));
            if (into) list(n, under, depth + 1, seen, out);
        }
    }
};

bool here(std::string_view all, u64 at, NestFound* f) {
    Ext e;
    if (!e.read(all.substr(static_cast<size_t>(at)))) return false;
    PackedBytes r{e.b};
    if (r.u16_at(1024 + 90)) return false;  // (a copy of the superblock, of a later group)
    f->size = e.blocks * e.block;
    const std::string label = nest_plain(r.cut(1024 + 120, 16), 16);
    const bool journal = r.u32_at(1024 + 92) & 4;
    f->what = std::string(e.incompat & 0x2C0 ? "ext4" : journal ? "ext3" : "ext2") + (label.empty() ? "" : ", \"" + label + "\"") + (e.incompat & 4 ? ", its journal not replayed" : "") + (f->size > e.b.size() ? ", cut short" : "");
    return true;
}

bool open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string* why) {
    const auto e = std::make_shared<Ext>();
    if (!e->read(b)) return *why = "damaged", false;
    if (e->incompat & kMetaGroups) return *why = "its groups are kept in a way blit does not read (meta_bg)", false;
    if (e->incompat & kEncrypted && b.size() < 2048) return *why = "encrypted", false;
    e->held = std::move(held);
    std::set<u32> seen;
    e->list(2, "", 0, &seen, out);
    out->take = [e](const ArchiveEntry& f, std::string* bytes, std::string* no) {
        Inode n;
        return e->inode(static_cast<u32>(f.at), &n) ? e->take(n, bytes, no) : (*no = "damaged", false);
    };
    return true;
}

}  // namespace

const NestKind kNestExt = {"ext", NestKind::kFilesystem, ".img", {"\x53\xEF"sv}, 1080, here, open, ""};

}  // namespace blit
