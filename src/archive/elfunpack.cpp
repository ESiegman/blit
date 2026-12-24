#include "elfunpack.hpp"

#include <zlib.h>
#include <zstd.h>

#include <algorithm>

#include "common.hpp"

namespace blit {

namespace {

struct ElfWords {
    std::string* b;
    bool wide = false, big = false;
    u64 get(u64 at, int n) const {
        u64 v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>((*b)[at + static_cast<u64>(big ? n - 1 - i : i)])) << (8 * i);
        return v;
    }
    void put(u64 at, int n, u64 v) const {
        for (int i = 0; i < n; ++i) (*b)[at + static_cast<u64>(big ? n - 1 - i : i)] = static_cast<char>(v >> (8 * i));
    }
};

bool unpacked(std::string_view in, u64 type, u64 size, std::string* out) {
    constexpr u64 kZlib = 1, kZstd = 2;
    if (size > (2ull << 30)) return false;
    out->resize(size);
    if (type == kZlib) {
        uLongf n = size;
        return uncompress(reinterpret_cast<Bytef*>(out->data()), &n, reinterpret_cast<const Bytef*>(in.data()), in.size()) == Z_OK && n == size;
    }
    if (type == kZstd) return ZSTD_decompress(out->data(), size, in.data(), in.size()) == size;
    return false;
}

}  // namespace

bool elf_unpack_debug(std::string* elf) {
    if (elf->size() < 64 || !elf->starts_with("\177ELF")) return true;
    ElfWords w{elf, (*elf)[4] == 2, (*elf)[5] == 2};
    const int word_n = w.wide ? 8 : 4;
    const u64 table = w.get(w.wide ? 0x28 : 0x20, word_n);
    const u64 each = w.get(w.wide ? 0x3A : 0x2E, 2), count = w.get(w.wide ? 0x3C : 0x30, 2);
    const u64 least = w.wide ? 64 : 40;
    if (!table || !count) return true;
    if (each < least || table > elf->size() || each * count > elf->size() - table) return false;
    constexpr u64 kCompressed = 0x800;
    for (u64 i = 0; i < count; ++i) {
        const u64 h = table + i * each;
        const u64 flags_at = h + 8, off_at = h + (w.wide ? 0x18 : 0x10), size_at = h + (w.wide ? 0x20 : 0x14), align_at = h + (w.wide ? 0x30 : 0x20);
        const u64 flags = w.get(flags_at, word_n), off = w.get(off_at, word_n), size = w.get(size_at, word_n);
        if (w.get(h + 4, 4) == 8 || off > elf->size() || size > elf->size() - off) continue;  // (NOBITS: no bytes)
        std::string plain;
        if (flags & kCompressed) {
            const u64 head = w.wide ? 24 : 12;
            if (size < head) return false;
            const u64 type = w.get(off, 4), full = w.get(off + (w.wide ? 8 : 4), word_n), align = w.get(off + (w.wide ? 16 : 8), word_n);
            if (!unpacked(std::string_view(*elf).substr(off + head, size - head), type, full, &plain)) return false;
            w.put(flags_at, word_n, flags & ~kCompressed);
            w.put(align_at, word_n, align);
        } else if (size > 12 && std::string_view(*elf).substr(off, 4) == "ZLIB") {
            // (GNU's older way: a .zdebug_ section, "ZLIB" and its size before
            // it. Its name says it is packed: what reads it would unpack it.)
            return false;
        } else {
            continue;
        }
        // (Its bytes at the file's end; where they were, nothing.)
        std::fill(elf->begin() + static_cast<std::ptrdiff_t>(off), elf->begin() + static_cast<std::ptrdiff_t>(off + size), '\0');
        elf->resize((elf->size() + 15) / 16 * 16, '\0');
        w.put(off_at, word_n, elf->size());
        w.put(size_at, word_n, plain.size());
        *elf += plain;
    }
    return true;
}

}  // namespace blit
