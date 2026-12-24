// The checksums a file has stored in it (checksum.hpp), worked out again:
// each format that says where its own are is a function here and a row of
// kFormats; the rest are found by looking for the values themselves.
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <memory>

#include "checksum.hpp"
#include "nest.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

// What a format's function is given: the bytes from where it would start,
// and where to say what it found.
struct Said {
    std::string_view b;
    u64 at;  // (of b[0], in the whole)
    std::vector<StoredCheck>* out;
    std::stop_token stop;

    // One stored at `where`, of `of` (a view of some other bytes: `from` ~0).
    void add(std::string what, const char* kind, u64 where, u64 size, u64 from, std::string_view of, bool little, std::string note = {}) const {
        const CheckKind* const k = check_kind(kind);
        if (!k || where > b.size() || size > b.size() - where) return;
        std::string value(b.substr(static_cast<size_t>(where), static_cast<size_t>(size)));
        if (little) std::ranges::reverse(value);
        const std::string worked = check_work(*k, of, stop);
        if (worked.empty()) return;
        out->push_back({std::move(what), k->name, at + where, size, from == ~0ull ? 0 : at + from, of.size(), check_text(*k, value), check_text(*k, worked), value == worked ? StoredCheck::kGood : StoredCheck::kBad, std::move(note)});
    }
    void range(std::string what, const char* kind, u64 where, u64 size, u64 from, u64 len, bool little) const {
        if (from <= b.size() && len <= b.size() - from) add(std::move(what), kind, where, size, from, b.substr(static_cast<size_t>(from), static_cast<size_t>(len)), little);
    }
};

// An ESP32's image: a byte over its segments, then all of it hashed.
void esp(const Said& s) {
    PackedBytes r{s.b};
    const u64 segments = r.at(1, 1);
    if (!s.b.starts_with('\xE9') || !segments || segments > 16 || r.at(2, 1) > 5 || r.at(23, 1) > 1) return;
    std::string held;
    u64 p = 24;
    for (u64 i = 0; i < segments; ++i) {
        const u64 size = r.u32_at(p + 4);
        if (!r.ok || size > 16u << 20 || size % 4 || !r.has(p + 8, size)) return;
        held += r.cut(p + 8, size), p += 8 + size;
    }
    const u64 last = p / 16 * 16 + 15;  // (it ends a line of 16)
    if (!r.has(last, 1)) return;
    held += '\xEF';  // (what the sum starts from)
    s.add("ESP image: its segments", "XOR of bytes", last, 1, 24, held, false, "started from 0xEF");
    s.out->back().len = p - 24;
    if (r.at(23, 1)) s.range("ESP image: all of it", "SHA-256", last + 1, 32, 0, last + 1, false);
}

void esp_table(const Said& s) {
    PackedBytes r{s.b};
    for (u64 p = 0; p < 3072 && r.has(p, 32); p += 32) {
        if (r.cut(p, 2) == "\xEB\xEB" && p) return s.range("ESP partition table: its rows", "MD5", p + 16, 16, 0, p, false);
        if (r.cut(p, 2) != "\xAA\x50") return;
    }
}

void mcuboot(const Said& s) {
    PackedBytes r{s.b};
    if (!s.b.starts_with("\x3D\xB8\xF3\x96")) return;
    const u64 head = r.u16_at(8), kept = r.u16_at(10), size = r.u32_at(12), flags = r.u32_at(16);
    const u64 covered = head + size + kept;
    u64 p = covered;
    if (!r.ok || r.u16_at(p) != 0x6907) return;
    const u64 end = p + r.u16_at(p + 2);
    for (p += 4; r.ok && p + 4 <= end;) {
        const u32 type = r.u16_at(p), len = r.u16_at(p + 2);
        if (!r.ok) return;
        if (const char* const kind = type == 0x10 ? "SHA-256" : type == 0x11 ? "SHA-384" : type == 0x12 ? "SHA-512" : nullptr) {
            s.range("MCUboot image: header, program and protected TLVs", kind, p + 4, len, 0, covered, false);
            // (An encrypted image's is of the program before it was encrypted.)
            if (flags & 0xC && !s.out->empty() && s.out->back().at == s.at + p + 4) s.out->back().says = StoredCheck::kNotChecked, s.out->back().note = "of the program before it was encrypted";
        }
        p += 4 + len;
    }
}

void uimage(const Said& s) {
    PackedBytes r{s.b, false};
    if (!s.b.starts_with("\x27\x05\x19\x56") || !r.has(0, 64)) return;
    std::string head(s.b.substr(0, 64));
    std::fill_n(head.begin() + 4, 4, '\0');
    s.add("U-Boot image: its header", "CRC-32", 4, 4, 0, head, false, "with the checksum itself as zeros");
    s.range("U-Boot image: its data", "CRC-32", 24, 4, 64, r.u32_at(12), false);
}

void fit(const Said& s) {
    for (const NestFitHash& h : nest_fit_hashes(s.b)) {
        static constexpr std::array<std::pair<std::string_view, const char*>, 7> kNames = {{{"crc32", "CRC-32"}, {"crc16-ccitt", "CRC-16/XMODEM"}, {"md5", "MD5"}, {"sha1", "SHA-1"}, {"sha256", "SHA-256"}, {"sha384", "SHA-384"}, {"sha512", "SHA-512"}}};
        const auto k = std::ranges::find(kNames, h.kind, &std::pair<std::string_view, const char*>::first);
        if (k != kNames.end()) s.range("FIT image: " + h.image, k->second, h.at, h.size, h.from, h.len, false);
    }
}

void gpt(const Said& s) {
    for (const u64 sector : {512u, 4096u}) {
        PackedBytes r{s.b};
        const auto header = [&](u64 lba, const char* which) {
            const u64 h = lba * sector;
            if (h / sector != lba || r.cut(h, 8) != "EFI PART") return;
            const u64 size = r.u32_at(h + 12), count = r.u32_at(h + 80), each = r.u32_at(h + 84), rows = r.at(h + 72, 8);
            if (size < 92 || size > sector || !r.has(h, size)) return;
            std::string head(r.cut(h, size));
            std::fill_n(head.begin() + 16, 4, '\0');
            s.add(std::string("GPT: the ") + which + " header", "CRC-32", h + 16, 4, h, head, true, "with the checksum itself as zeros");
            if (count <= 4096 && each <= 4096 && rows < s.b.size() / sector) s.range(std::string("GPT: the ") + which + " header's partitions", "CRC-32", h + 88, 4, rows * sector, count * each, true);
        };
        if (r.cut(sector, 8) != "EFI PART") continue;
        header(1, "first");
        header(r.at(sector + 32, 8), "backup");
    }
}

// gzip's is of what it unpacks to.
void gzip(const Said& s) {
    const Packing* const p = packing_of(s.b);
    if (!p) return;
    std::string out, why;
    u64 used = 0;
    const bool good = p->unpack(s.b, kNestMost, &out, &used, &why);
    if (std::string_view(p->name) == "gzip" && good && used >= 18) return s.add("gzip: what it unpacks to", "CRC-32", used - 8, 4, ~0ull, out, true, "of the bytes unpacked");
    // (The others are checked as they are unpacked, those that have one.)
    // (LZMA and zlib streams are known by too little to say one is damaged.)
    if (!good && std::ranges::none_of(std::array{"gzip"sv, "xz"sv, "zstd"sv, "bzip2"sv, "LZ4"sv}, [&](std::string_view n) { return n == p->name; })) return;
    s.out->push_back({std::string(p->name) + ": what it unpacks to", "its own", s.at, used, 0, out.size(), "", good ? "" : why, good ? StoredCheck::kGood : StoredCheck::kBad, good ? "unpacked with no error" : why});
}

void zip(const Said& s) {
    if (!s.b.starts_with("PK\3\4")) return;
    const NestFound f = nest_of(s.b);
    Archive a;
    std::string why, bytes;
    if (!f.kind || f.kind != &kNestZip || !nest_open(f, s.b, nullptr, "x.zip", &a, &why)) return;
    size_t good = 0;
    for (const ArchiveEntry& e : a.entries) {
        if (s.stop.stop_requested()) return;
        if (e.dir || !e.link.empty() || !archive_take(a, e, &bytes, &why)) continue;
        const size_t before = s.out->size();
        s.add("zip: " + e.path, "CRC-32", e.at + 14, 4, ~0ull, bytes, true, "of the file unpacked");
        // (Zeros there: it is after the file, or in the directory.)
        if (s.out->size() > before && s.b.substr(static_cast<size_t>(e.at) + 14, 4) == "\0\0\0\0"sv) s.out->pop_back();
        else if (s.out->size() > before && s.out->back().says == StoredCheck::kGood && ++good > 20) s.out->pop_back();
    }
    if (good > 20) s.out->push_back({"zip: " + std::to_string(good - 20) + " more files", "CRC-32", s.at, 0, 0, 0, "", "", StoredCheck::kGood, "each its own"});
}

// These two have no mark to be known by: they are named only when they come out.
void boot2(const Said& s) {
    if (s.b.size() < 256) return;
    s.range("RP2040 boot2: its 252 bytes", "CRC-32/MPEG-2", 252, 4, 0, 252, true);
    if (s.out->back().says != StoredCheck::kGood) s.out->pop_back();
}
void lpc(const Said& s) {
    PackedBytes r{s.b};
    if (!r.has(0, 64) || !(r.u32_at(4) & 1) || r.u32_at(0) < 0x10000000 || r.u32_at(28) + 1 < 2) return;
    s.range("NXP LPC vector table: its first seven words", "Sum of words, negated", 28, 4, 0, 28, true);
    if (s.out->back().says != StoredCheck::kGood) s.out->pop_back();
}

constexpr void (*kFormats[])(const Said&) = {esp, esp_table, mcuboot, uimage, fit, gpt, gzip, zip, boot2, lpc};

// Whether a value is worth finding: all zeros, all ones and small numbers
// are in every file.
bool telling(std::string_view v) {
    if (v.find_first_not_of('\0') == std::string_view::npos || v.find_first_not_of('\xFF') == std::string_view::npos) return false;
    return v.size() < 4 || static_cast<u8>(v[0]) || static_cast<u8>(v[1]);
}

}  // namespace

std::vector<StoredCheck> check_stored(std::string_view bytes, std::stop_token stop) {
    std::vector<StoredCheck> out;
    std::vector<u64> starts = {0};
    for (const NestFound& f : nest_find(bytes, stop)) starts.push_back(f.at);
    std::ranges::sort(starts);
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    for (const u64 at : starts)
        for (const auto format : kFormats) {
            if (stop.stop_requested()) return out;
            format({bytes.substr(static_cast<size_t>(at)), at, &out, stop});
        }
    std::ranges::stable_sort(out, {}, &StoredCheck::at);
    const auto same = std::ranges::unique(out, [](const StoredCheck& a, const StoredCheck& b) { return a.at == b.at && a.size && a.kind == b.kind; });
    out.erase(same.begin(), same.end());
    return out;
}

std::vector<StoredCheck> check_search(std::string_view all, u64 from, u64 len, std::stop_token stop) {
    constexpr size_t kMost = 100;
    std::vector<StoredCheck> out;
    if (from > all.size() || len > all.size() - from) return out;
    const std::string_view b = all.substr(static_cast<size_t>(from), static_cast<size_t>(len));
    const auto found = [&](const CheckKind& k, const char* what, u64 at, u64 of, u64 size, std::string_view value, bool little) {
        if (out.size() >= kMost || std::ranges::any_of(out, [&](const StoredCheck& c) { return c.at == at && c.kind == k.name; })) return;
        const std::string text = check_text(k, value);
        out.push_back({what, k.name, at, k.bytes, of, size, text, text, StoredCheck::kGood, k.is == CheckKind::kHash || k.bytes == 1 ? "" : little ? "lowest byte first" : "highest byte first"});
    };
    const auto is = [](const char* p, std::string_view value) {  // 1: as it is; 2: turned round
        if (!std::memcmp(p, value.data(), value.size())) return 1;
        return std::equal(value.rbegin(), value.rend(), p) ? 2 : 0;
    };

    // Everything up to a word, as that word: each 32-bit kind kept up as the
    // bytes go by.
    std::vector<std::pair<const CheckKind*, Crc>> running;
    for (const CheckKind& k : check_kinds())
        if (k.is == CheckKind::kCrc && k.bytes == 4) running.push_back({&k, Crc(k.crc)});
    const auto little_word = [](const char* p) { return static_cast<u32>(static_cast<u8>(p[0]) | static_cast<u32>(static_cast<u8>(p[1])) << 8 | static_cast<u32>(static_cast<u8>(p[2])) << 16 | static_cast<u32>(static_cast<u8>(p[3])) << 24); };
    const auto text_of = [](u32 v) { return std::string{static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)}; };
    const CheckKind& words = *check_kind("Sum of words");
    u32 sum = 0;
    for (size_t p = 0; p + 4 <= b.size() && out.size() < kMost; p += 4) {
        if (p % (1u << 20) == 0 && stop.stop_requested()) return {};
        const u32 here = little_word(b.data() + p), turned = std::byteswap(here);
        for (auto& [k, crc] : running) {
            if (p >= 8 && here + 1 > 1)
                if (const u32 v = static_cast<u32>(crc.value()); (v == here || v == turned) && telling(text_of(v))) found(*k, "everything before it", from + p, from, p, text_of(v), v == here);
            crc.add(b.substr(p, 4));
        }
        if (p >= 64 && (sum == here || sum == turned) && telling(text_of(sum))) found(words, "everything before it", from + p, from, p, text_of(sum), sum == here);
        sum += here;
    }

    // Near the start, of what follows it: to the end, or to a whole number
    // of 4 KB (a settings block with room after it).
    for (const size_t head : {4u, 5u, 8u, 12u, 16u, 20u, 24u, 28u, 32u, 64u}) {
        if (head + 8 > b.size()) break;
        std::vector<std::pair<size_t, u32>> stored;
        for (size_t p = 0; p + 4 <= head; p += 4) stored.push_back({p, little_word(b.data() + p)});
        for (auto& [k, crc] : running) {
            if (k->crc.words && head % 4) continue;
            crc.again();
            for (size_t p = head; p < b.size();) {
                if (stop.stop_requested()) return {};
                const size_t to = std::min(b.size(), (p / 4096 + 1) * 4096);
                crc.add(b.substr(p, to - p)), p = to;
                const u32 v = static_cast<u32>(crc.value());
                if (!telling(text_of(v)) || (k->crc.words && p % 4)) continue;
                for (const auto& [at, word] : stored)
                    if (v == word || v == std::byteswap(word)) found(*k, p == b.size() ? "everything after it" : "what follows it", from + at, from + head, p - head, text_of(v), v == word);
            }
        }
    }

    // At the end, of all before it; and the whole range's, elsewhere.
    for (const CheckKind& k : check_kinds()) {
        if (stop.stop_requested()) return {};
        if (k.bytes < 2) continue;  // (one byte is right by chance too often)
        if (b.size() > k.bytes + 8) {
            const std::string v = check_work(k, b.substr(0, b.size() - k.bytes), stop);
            if (telling(v))
                if (const int way = is(b.data() + b.size() - k.bytes, v); way == 1 || (way && k.is != CheckKind::kHash)) found(k, "everything before it", from + b.size() - k.bytes, from, b.size() - k.bytes, v, way == 2);
        }
        if (b.size() == all.size() || k.bytes < 4 || b.size() < 8) continue;
        std::string v = check_work(k, b, stop);
        if (!telling(v)) continue;
        const std::string value = v;
        for (const bool little : {false, true}) {
            if (little) std::ranges::reverse(v);
            if (little && k.is == CheckKind::kHash) break;
            for (size_t at = all.find(v); at != std::string_view::npos && out.size() < kMost; at = all.find(v, at + 1))
                if (at + v.size() <= from || at >= from + len) found(k, "the whole range", at, from, len, value, little);
        }
    }
    std::ranges::stable_sort(out, {}, &StoredCheck::at);
    return out;
}

}  // namespace blit
