// FAT12, FAT16 and FAT32 (nest.hpp): an SD card's, a UF2 bootloader's, an
// ESP-IDF partition's (its wear levelling's first sector is stepped over by
// the search, which finds the boot sector after it). Long names as Windows
// 95 keeps them.
#include <algorithm>
#include <set>

#include "nest.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

struct Fat {
    std::string_view b;
    std::shared_ptr<const void> held;
    u32 sector = 0, cluster = 0;  // bytes
    u64 fat = 0, root = 0, data = 0, whole = 0;
    u32 root_entries = 0, root_cluster = 0, clusters = 0, bits = 0;

    bool read(std::string_view bytes) {
        b = bytes;
        PackedBytes r{b};
        sector = r.u16_at(11);
        const u32 per = static_cast<u32>(r.at(13, 1)), reserved = r.u16_at(14), copies = static_cast<u32>(r.at(16, 1)), media = static_cast<u32>(r.at(21, 1));
        root_entries = r.u16_at(17);
        const u64 total = r.u16_at(19) ? r.u16_at(19) : r.u32_at(32), each = r.u16_at(22) ? r.u16_at(22) : r.u32_at(36);
        root_cluster = r.u32_at(44);
        const u32 first = static_cast<u32>(r.at(0, 1));
        if (!r.ok || r.u16_at(510) != 0xAA55 || (first != 0xEB && first != 0xE9)) return false;
        if ((sector != 512 && sector != 1024 && sector != 2048 && sector != 4096) || !per || (per & (per - 1)) || !reserved || !copies || copies > 2 || (media != 0xF0 && media < 0xF8) || !each || !total) return false;
        cluster = sector * per;
        fat = u64{reserved} * sector;
        root = fat + copies * each * sector;
        data = root + (u64{root_entries} * 32 + sector - 1) / sector * sector;
        whole = total * sector;
        if (data >= whole) return false;
        const u64 n = (whole - data) / cluster;
        if (n > 0x0FFFFFF0) return false;
        clusters = static_cast<u32>(n);
        bits = !r.u16_at(22) ? 32 : clusters < 4085 ? 12 : 16;
        return r.u16_at(22) ? root_entries > 0 : root_entries == 0;
    }
    u32 next(u32 c) const {
        PackedBytes r{b};
        u32 v;
        if (bits == 12) v = r.u16_at(fat + c + c / 2), v = c & 1 ? v >> 4 : v & 0xFFF;
        else if (bits == 16) v = r.u16_at(fat + u64{c} * 2);
        else v = r.u32_at(fat + u64{c} * 4) & 0x0FFFFFFF;
        return r.ok && v >= 2 && v < clusters + 2 ? v : 0;
    }
    // What a chain of clusters holds, at most `most` bytes.
    std::string chain(u32 c, u64 most) const {
        std::string out;
        for (u32 n = 0; c >= 2 && c < clusters + 2 && out.size() < most && n <= clusters; ++n, c = next(c)) {
            const u64 at = data + u64{c - 2} * cluster;
            if (at >= b.size()) break;
            out += b.substr(static_cast<size_t>(at), static_cast<size_t>(std::min<u64>(cluster, most - out.size())));
        }
        return out;
    }

    void list(std::string_view dir, const std::string& path, int depth, std::set<u32>* seen, Archive* out) const {
        std::string long_name;
        for (size_t at = 0; at + 32 <= dir.size() && out->entries.size() < kNestFiles; at += 32) {
            PackedBytes e{dir.substr(at, 32)};
            const u8 first = static_cast<u8>(e.b[0]), attr = static_cast<u8>(e.b[11]);
            if (!first) return;
            if (first == 0xE5) {
                long_name.clear();
                continue;
            }
            if ((attr & 0x3F) == 0x0F) {  // (13 characters of a long name, its last piece first)
                std::string part;
                for (const u32 o : {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30}) {
                    const u32 c = e.u16_at(o);
                    if (!c || c == 0xFFFF) break;
                    if (c < 0x80) part += static_cast<char>(c);
                    else if (c < 0x800) part += static_cast<char>(0xC0 | c >> 6), part += static_cast<char>(0x80 | (c & 0x3F));
                    else part += static_cast<char>(0xE0 | c >> 12), part += static_cast<char>(0x80 | (c >> 6 & 0x3F)), part += static_cast<char>(0x80 | (c & 0x3F));
                }
                long_name = first & 0x40 ? part : part + long_name;
                continue;
            }
            std::string name = std::exchange(long_name, {});
            if (attr & 8) continue;  // (the volume's label)
            if (name.empty()) {
                const u8 lower = static_cast<u8>(e.b[12]);  // (Windows NT's: the name or the ending in small letters)
                const std::string stem(str_trim_right(e.b.substr(0, 8))), end(str_trim_right(e.b.substr(8, 3)));
                name = (lower & 8 ? str_lower(stem) : stem) + (end.empty() ? "" : "." + (lower & 16 ? str_lower(end) : end));
                if (first == 5) name[0] = '\xE5';
            }
            if (!nest_name_ok(name)) continue;
            ArchiveEntry a;
            a.path = path + name, a.dir = attr & 16;
            const u32 c = e.u16_at(26) | (bits == 32 ? u32{e.u16_at(20)} << 16 : 0);
            a.at = c, a.size = a.dir ? 0 : e.u32_at(28);
            const std::string under = a.path + "/";
            const bool into = a.dir && c >= 2 && depth < 64 && seen->insert(c).second;
            out->entries.push_back(std::move(a));
            if (into) list(chain(c, u64{65536} * 32), under, depth + 1, seen, out);
        }
    }
};

bool here(std::string_view all, u64 at, NestFound* f) {
    Fat t;
    if (!t.read(all.substr(static_cast<size_t>(at)))) return false;
    f->size = t.whole;
    std::string label = nest_plain(t.b.substr(t.bits == 32 ? 71 : 43, 11), 11);
    if (label == "NO NAME") label.clear();
    f->what = "FAT" + std::to_string(t.bits) + (label.empty() ? "" : ", \"" + label + "\"") + (t.whole > t.b.size() ? ", cut short" : "");
    return true;
}

bool open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string* why) {
    const auto t = std::make_shared<Fat>();
    if (!t->read(b)) return *why = "damaged", false;
    t->held = std::move(held);
    std::set<u32> seen;
    if (t->bits == 32) seen.insert(t->root_cluster), t->list(t->chain(t->root_cluster, u64{65536} * 32), "", 0, &seen, out);
    else t->list(t->root < b.size() ? b.substr(static_cast<size_t>(t->root), size_t{t->root_entries} * 32) : std::string_view(), "", 0, &seen, out);
    out->take = [t](const ArchiveEntry& e, std::string* bytes, std::string* no) {
        if (e.size > kNestMost) return *no = "larger than blit unpacks", false;
        *bytes = t->chain(static_cast<u32>(e.at), e.size);
        return bytes->size() == e.size ? true : (*no = "damaged: its clusters end before it does", false);
    };
    return true;
}

}  // namespace

const NestKind kNestFat = {"FAT", NestKind::kFilesystem, ".img", {"\x55\xAA"sv}, 510, here, open, "fat"};

}  // namespace blit
