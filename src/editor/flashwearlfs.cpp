// LittleFS's wear (flashwear.hpp). Its metadata is kept in pairs of blocks:
// each time one fills up, what is still true is written to the other,
// erased first, with a revision count one higher. So a block's own revision
// count says how often its pair was erased, and half of that is its share.
// The superblock's pair stays where it is, so that is exact. Any other pair
// is moved, one half at a time, once it has taken a number of erases
// (block_cycles, which is not in the flash), and its count goes along.
// Blocks of file data have no count. The pairs in use are found as LittleFS
// finds them, down the list of tails from the superblock's pair; the files'
// blocks by their lists; what is left is free.
//
// The format: littlefs's SPEC.md (2.0 and 2.1).
#include <algorithm>
#include <array>
#include <optional>

#include "flashwear.hpp"

namespace blit {

namespace {

constexpr u32 kNone = 0xFFFFFFFF;
// A pair begins at the count its first block already had, so that wear is
// not forgotten; where that block held a file's data, it is any number. One
// past this is taken for such.
constexpr u32 kBelievable = 1u << 21;

u32 le32(std::string_view b, size_t at) {
    return at + 4 > b.size() ? 0 : static_cast<u32>(static_cast<u8>(b[at])) | static_cast<u32>(static_cast<u8>(b[at + 1])) << 8 | static_cast<u32>(static_cast<u8>(b[at + 2])) << 16 | static_cast<u32>(static_cast<u8>(b[at + 3])) << 24;
}
u32 be32(std::string_view b, size_t at) {
    return static_cast<u32>(static_cast<u8>(b[at])) << 24 | static_cast<u32>(static_cast<u8>(b[at + 1])) << 16 | static_cast<u32>(static_cast<u8>(b[at + 2])) << 8 | static_cast<u32>(static_cast<u8>(b[at + 3]));
}

u32 crc(u32 c, std::string_view bytes) {
    static const std::array<u32, 256> kTable = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 v = i;
            for (int k = 0; k < 8; ++k) v = v >> 1 ^ (v & 1 ? 0xEDB88320u : 0);
            t[i] = v;
        }
        return t;
    }();
    for (const char ch : bytes) c = kTable[(c ^ static_cast<u8>(ch)) & 0xFF] ^ c >> 8;
    return c;
}

struct Entry {
    u32 head = kNone, size = 0;  // a file's blocks (kNone: it has none of its own)
};
struct Meta {
    u32 rev = 0;
    std::vector<Entry> entries;
    std::array<u32, 2> tail = {kNone, kNone};
    std::string super;  // the superblock's own numbers, if it is one
};

// A metadata block's commits, those whose CRC is right, one after another.
std::optional<Meta> meta_read(std::string_view block) {
    if (block.size() < 16) return std::nullopt;
    Meta now, good;
    good.rev = now.rev = le32(block, 0);
    bool any = false;
    u32 sum = crc(0xFFFFFFFF, block.substr(0, 4)), last = 0xFFFFFFFF;
    for (size_t at = 4; at + 4 <= block.size();) {
        const u32 tag = be32(block, at) ^ last;
        if (tag >> 31) break;
        const u32 type = tag >> 20 & 0x7FF, id = tag >> 10 & 0x3FF, size = (tag & 0x3FF) == 0x3FF ? 0 : tag & 0x3FF;
        const size_t next = at + 4 + size;
        if (next > block.size()) break;
        last = tag;
        const std::string_view data = block.substr(at + 4, size);
        if ((type & 0x780) == 0x500 && type != 0x5FF) {  // a commit's CRC (0x5FF: the next one's)
            sum = crc(sum, block.substr(at, 4));
            if (size < 4 || le32(data, 0) != sum) break;
            last ^= (type & 1) << 31;
            sum = 0xFFFFFFFF;
            good = now, any = true;
            at = next;
            continue;
        }
        sum = crc(sum, block.substr(at, 4 + size));
        const auto here = [&]() -> Entry* {
            if (id == 0x3FF) return nullptr;
            if (now.entries.size() <= id) now.entries.resize(id + 1);
            return &now.entries[id];
        };
        if (type == 0x401 && id != 0x3FF) {
            now.entries.insert(now.entries.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(id, now.entries.size())), Entry{});
        } else if (type == 0x4FF) {
            if (id < now.entries.size()) now.entries.erase(now.entries.begin() + static_cast<std::ptrdiff_t>(id));
        } else if (type == 0x201) {  // (kept in the metadata itself)
            if (Entry* const e = here()) *e = {};
            if (id == 0 && size >= 24) now.super = data;
        } else if (type == 0x202 && size >= 8) {
            if (Entry* const e = here()) *e = {le32(data, 0), le32(data, 4)};
        } else if ((type & 0x7FE) == 0x600 && size >= 8) {
            now.tail = {le32(data, 0), le32(data, 4)};
        }
        at = next;
    }
    return any ? std::optional(std::move(good)) : std::nullopt;
}

bool magic(std::string_view b, size_t block) { return b.size() >= block + 16 && b.substr(block + 8, 8) == "littlefs"; }

// Where a block of its size may start: block 1 has the superblock too.
size_t super_at(std::string_view b) {
    if (magic(b, 0)) return 0;
    for (size_t size = 128; size <= 256 * 1024; size *= 2)
        if (magic(b, size)) return size;
    return std::string_view::npos;
}

bool here(std::string_view b) { return super_at(b) != std::string_view::npos; }

bool read(std::string_view b, FlashWear* out, std::string* why) {
    const size_t at = super_at(b);
    std::optional<Meta> first = meta_read(b.substr(at, std::min<size_t>(b.size() - at, 256 * 1024)));
    if (!first || first->super.empty())  // (its newest half may be the other)
        for (size_t size = 128; at == 0 && size <= 256 * 1024 && size < b.size() && (!first || first->super.empty()); size *= 2)
            if (magic(b, size)) first = meta_read(b.substr(size));
    if (!first || first->super.empty()) return *why = "its LittleFS superblock is damaged", false;
    const u32 version = le32(first->super, 0), size = le32(first->super, 4);
    u32 count = le32(first->super, 8);
    if (version >> 16 != 2) return *why = "it is LittleFS " + std::to_string(version >> 16) + ", and only version 2 is read", false;
    if (size < 128 || size > 16u << 20 || !count || count > 1u << 22) return *why = "its LittleFS superblock says blocks of " + std::to_string(size) + " bytes, " + std::to_string(count) + " of them", false;
    out->layer = "LittleFS " + std::to_string(version >> 16) + "." + std::to_string(version & 0xFFFF);
    out->sector = size;
    const u32 have = static_cast<u32>(std::min<size_t>(count, b.size() / size));
    if (have < count) out->notes.push_back("The file has " + std::to_string(have) + " of the filesystem's " + std::to_string(count) + " blocks: the rest is not shown.");
    count = have;
    if (count < 2) return *why = "it ends before the filesystem's second block", false;
    out->sectors.resize(count);
    const auto block = [&](u32 n) { return b.substr(static_cast<size_t>(n) * size, size); };

    size_t odd = 0, broken = 0;
    const auto counted = [&](u32 n, u32 rev) {
        WearSector& s = out->sectors[n];
        if (rev > kBelievable) return void(++odd);
        s.known = n < 2 ? WearKnown::kCounted : WearKnown::kCarried, s.erases = (static_cast<u64>(rev) + 1) / 2;
    };
    // The pairs, by their tails.
    std::array<u32, 2> pair = {0, 1};
    std::vector<bool> seen(count);
    std::vector<Entry> files;
    while (pair[0] < count && pair[1] < count && !seen[pair[0]] && pair[0] != pair[1]) {
        std::optional<Meta> half[2];
        for (size_t i = 0; i < 2; ++i) {
            seen[pair[i]] = true;
            half[i] = meta_read(block(pair[i]));
            out->sectors[pair[i]].use = WearUse::kMeta;
            out->sectors[pair[i]].about = "paired with sector " + std::to_string(pair[1 - i]);
            if (half[i]) counted(pair[i], half[i]->rev);
        }
        if (!half[0] && !half[1]) {
            ++broken;
            break;
        }
        const Meta& m = half[0] && (!half[1] || static_cast<i32>(half[0]->rev - half[1]->rev) > 0) ? *half[0] : *half[1];
        files.insert(files.end(), m.entries.begin(), m.entries.end());
        pair = m.tail;
    }
    // The files' blocks: each has the number of the one before it at its start.
    for (const Entry& f : files) {
        if (f.head == kNone || !f.size) continue;
        const u32 room = size - 8;
        const auto bits = [](u32 v) { return static_cast<u32>(__builtin_popcount(v)); };
        u32 i = (f.size - 1) / room;
        if (i) i = (f.size - 1 - 4 * (bits(i - 1) + 2)) / room;
        for (u32 n = f.head;; --i) {
            if (n >= count) {
                ++broken;
                break;
            }
            if (out->sectors[n].use == WearUse::kFree) out->sectors[n].use = WearUse::kData;
            if (!i) break;
            n = le32(block(n), 0);
        }
    }
    out->notes.push_back("LittleFS counts erases for its metadata only. A sector's count is half its pair's revision count, as the two take turns. Those of the superblock (sectors 0 and 1) are exact; any other directory's count goes along when LittleFS moves it to fresh sectors (after `block_cycles` erases), so some of those erases were elsewhere.");
    out->notes.push_back("Sectors of file data and free ones have no count, and may be worn more than those that do: every write to a file that is not tiny erases some, picked from all over the flash in turn.");
    if (odd) out->notes.push_back(std::to_string(odd) + (odd == 1 ? " metadata sector's count began" : " metadata sectors' counts began") + " from old file data, so it says nothing and is left out.");
    if (broken) out->notes.push_back("Part of the filesystem could not be followed (it is damaged, or was being written as it was read), so some sectors in use may be shown as free.");
    return true;
}

}  // namespace

const WearFormat kWearLittlefs = {"LittleFS", here, read};

}  // namespace blit
