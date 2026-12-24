// LittleFS 2 (nest.hpp), a microcontroller's flash filesystem: pairs of
// metadata blocks, each a log of commits whose tags are XORed one with the
// next and closed by a CRC, and files as lists linked backwards with skips
// (littlefs's SPEC.md).
#include <zlib.h>

#include <algorithm>
#include <set>

#include "nest.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

struct LfsEntry {
    u32 type = 0;  // 1 a file, 2 a folder, 0xFF the superblock
    std::string name;
    u32 shape = 0;  // how it is kept: 0x200 a folder's pair, 0x201 here, 0x202 in blocks of its own
    std::string data;
};
struct LfsBlock {
    std::vector<LfsEntry> entries;
    u32 revision = 0;
    u32 tail[2] = {~0u, ~0u};
    bool more = false;  // (the folder goes on in `tail`)
};

// One block's log, as its last good commit leaves it.
bool block_read(std::string_view b, LfsBlock* out) {
    PackedBytes r{b};
    out->revision = r.u32_at(0);
    r.little = false;
    LfsBlock now = *out;
    bool good = false;
    u32 before = ~0u;
    u64 at = 4, from = 0;
    uLong crc = 0;  // (zlib's is the same CRC, turned over at both ends)
    for (;;) {
        const u32 raw = r.u32_at(at);
        const u32 tag = raw ^ before;
        if (!r.ok || tag >> 31) break;
        const u32 type = tag >> 20 & 0x7FF, id = tag >> 10 & 0x3FF, len = (tag & 0x3FF) == 0x3FF ? 0 : tag & 0x3FF;
        const bool gone = (tag & 0x3FF) == 0x3FF;
        const std::string_view data = r.cut(at + 4, len);
        if (data.size() != len) break;
        if ((type & 0x780) == 0x500) {  // (the commit's end)
            crc = crc32_z(crc, reinterpret_cast<const Bytef*>(b.data() + from), static_cast<size_t>(at + 4 - from));
            PackedBytes c{data};
            if (c.u32_at(0) != static_cast<u32>(~crc)) break;
            *out = now, good = true;
            before = tag ^ (type & 1) << 31;
            at += 4 + len, from = at, crc = 0;
            continue;
        }
        before = tag;
        at += 4 + len;
        std::vector<LfsEntry>& e = now.entries;
        if (type == 0x401) {
            if (id > e.size()) break;
            e.insert(e.begin() + id, LfsEntry{});
        } else if (type == 0x4FF) {
            if (id < e.size()) e.erase(e.begin() + id);
        } else if (type < 0x100) {
            if (id >= e.size()) e.resize(id + 1);  // (the superblock's, before anything is made)
            e[id].type = type, e[id].name = std::string(data);
        } else if (type >= 0x200 && type < 0x300) {
            if (id >= e.size()) e.resize(id + 1);
            e[id].shape = type, e[id].data = gone ? std::string() : std::string(data);
        } else if (type == 0x600 || type == 0x601) {
            PackedBytes t{data};
            now.tail[0] = t.u32_at(0), now.tail[1] = t.u32_at(4), now.more = type == 0x601;
        }
    }
    return good;
}

struct Lfs {
    std::string_view b;
    std::shared_ptr<const void> held;
    u32 block = 0, blocks = 0, version = 0;
    std::vector<LfsEntry> files;  // (an entry's `at` is its number here)

    bool pair(u32 x, u32 y, LfsBlock* out) const {
        LfsBlock two[2];
        bool good[2] = {};
        for (int i = 0; i < 2; ++i) {
            const u32 n = i ? y : x;
            if (n >= blocks || u64{n} * block >= b.size()) continue;
            good[i] = block_read(b.substr(static_cast<size_t>(u64{n} * block), block), &two[i]);
        }
        if (!good[0] && !good[1]) return false;
        const bool second = !good[0] || (good[1] && static_cast<i32>(two[1].revision - two[0].revision) > 0);
        *out = std::move(two[second]);
        return true;
    }

    // From the superblock, its name eight bytes in.
    bool read(std::string_view bytes) {
        b = bytes;
        // (Its block's size is in what is to be read: the first commit is
        // read with the whole block's room, then again by its own.)
        LfsBlock first;
        for (const u32 room : {4096u, 65536u, u32{1} << 20}) {
            if (block_read(b.substr(0, room), &first) && !first.entries.empty()) break;
            first = {};
        }
        if (first.entries.empty()) return false;
        const LfsEntry& s = first.entries[0];
        PackedBytes r{s.data};
        version = r.u32_at(0), block = r.u32_at(4), blocks = r.u32_at(8);
        return r.ok && s.type == 0xFF && s.name == "littlefs" && version >> 16 == 2 && block >= 128 && block <= 1u << 24 && blocks >= 2 && u64{block} * blocks <= u64{1} << 32;
    }

    void list(u32 x, u32 y, const std::string& path, int depth, std::set<u32>* seen, Archive* out) {
        for (bool more = depth < 64; more;) {
            LfsBlock d;
            if (!seen->insert(x).second || !pair(x, y, &d)) return;
            for (LfsEntry& e : d.entries) {
                if ((e.type != 1 && e.type != 2) || !nest_name_ok(e.name) || out->entries.size() >= kNestFiles) continue;
                ArchiveEntry a;
                a.path = path + e.name, a.dir = e.type == 2;
                PackedBytes r{e.data};
                const std::string under = a.path + "/";
                const u32 to[2] = {r.u32_at(0), r.u32_at(4)};
                const bool ok = r.ok;
                if (!a.dir) a.at = files.size(), a.size = e.shape == 0x202 ? to[1] : e.data.size(), files.push_back(std::move(e));
                const bool into = a.dir && ok;
                out->entries.push_back(std::move(a));
                if (into) list(to[0], to[1], under, depth + 1, seen, out);
            }
            more = d.more, x = d.tail[0], y = d.tail[1];
        }
    }

    bool take(const LfsEntry& e, std::string* out, std::string* why) const {
        if (e.shape != 0x202) return *out = e.data, true;
        PackedBytes r{e.data}, all{b};
        u32 at = r.u32_at(0);
        const u32 size = r.u32_at(4);
        if (size > b.size()) return *why = "damaged", false;
        if (!size) return true;
        // Each block but the first starts with pointers back: one to the
        // block before it, and as many more as its number has zero bits at its end.
        const auto pointers = [](u32 n) { return n ? 4 * (static_cast<u32>(__builtin_ctz(n)) + 1) : 0; };
        std::vector<u64> starts{0};  // (where in the file each block's bytes are)
        for (u32 n = 0; starts.back() + block - pointers(n) < size; ++n) {
            if (block <= pointers(n) + 4) return *why = "damaged", false;
            starts.push_back(starts.back() + block - pointers(n));
        }
        out->assign(size, '\0');
        for (u32 n = static_cast<u32>(starts.size()); n-- > 0;) {
            const u64 from = u64{at} * block + pointers(n), len = std::min<u64>(block - pointers(n), size - starts[n]);
            if (at >= blocks || !all.has(from, len)) return *why = "damaged: its blocks run past the end", false;
            std::copy_n(b.data() + from, len, out->data() + starts[n]);
            at = n ? all.u32_at(u64{at} * block) : 0;
        }
        return true;
    }
};

bool here(std::string_view all, u64 at, NestFound* f) {
    Lfs l;
    if (!l.read(all.substr(static_cast<size_t>(at)))) return false;
    f->size = u64{l.block} * l.blocks;
    f->what = "2." + std::to_string(l.version & 0xFFFF) + ", " + std::to_string(l.blocks) + " blocks of " + std::to_string(l.block) + (f->size > l.b.size() ? ", cut short" : "");
    return true;
}

bool open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string* why) {
    const auto l = std::make_shared<Lfs>();
    if (!l->read(b)) return *why = "damaged", false;
    l->held = std::move(held);
    std::set<u32> seen;
    l->list(0, 1, "", 0, &seen, out);
    out->take = [l](const ArchiveEntry& e, std::string* bytes, std::string* no) { return l->take(l->files[static_cast<size_t>(e.at)], bytes, no); };
    return true;
}

}  // namespace

const NestKind kNestLittlefs = {"LittleFS", NestKind::kFilesystem, ".littlefs", {"littlefs"sv}, 8, here, open, "littlefs"};

}  // namespace blit
