#include "zipedit.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>

#include "common.hpp"

namespace blit {

namespace {

constexpr size_t kLocal = 30, kCentral = 46, kEnd = 22;  // (their fixed parts' sizes)
constexpr u64 kMost = 0xFFFFFFFEull;                     // (past it: zip64)

u32 le16(std::string_view b, size_t at) { return static_cast<u8>(b[at]) | static_cast<u32>(static_cast<u8>(b[at + 1])) << 8; }
u32 le32(std::string_view b, size_t at) { return le16(b, at) | le16(b, at + 2) << 16; }

void put16(std::string& b, size_t at, u32 v) {
    b[at] = static_cast<char>(v & 0xFF);
    b[at + 1] = static_cast<char>(v >> 8 & 0xFF);
}
void put32(std::string& b, size_t at, u32 v) {
    put16(b, at, v & 0xFFFF);
    put16(b, at + 2, v >> 16);
}

bool deflated(std::string_view in, std::string* out) {
    z_stream z{};
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    out->resize(deflateBound(&z, static_cast<uLong>(in.size())));
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(in.size());
    z.next_out = reinterpret_cast<Bytef*>(out->data());
    z.avail_out = static_cast<uInt>(out->size());
    const int r = deflate(&z, Z_FINISH);
    out->resize(out->size() - z.avail_out);
    deflateEnd(&z);
    return r == Z_STREAM_END;
}

// An entry of the zip's directory, and where its local part is.
struct Entry {
    size_t at = 0, len = 0;  // in the directory
    size_t local = 0, end = 0;  // its header, name, data and what follows them, to the next entry's
    std::string_view name;
};

}  // namespace

bool zip_put(std::string_view zip, const std::vector<std::pair<std::string, std::string>>& files, std::string* out, std::string* why) {
    out->clear();
    if (zip.size() < kEnd || zip.size() > kMost) return *why = "not a zip of a size written here", false;
    // The end record: from the back, past a comment of at most 64 KB.
    size_t end = std::string_view::npos;
    for (size_t at = zip.size() - kEnd + 1; at-- > 0 && zip.size() - at <= kEnd + 0xFFFF;)
        if (le32(zip, at) == 0x06054b50 && at + kEnd + le16(zip, at + 20) == zip.size()) {
            end = at;
            break;
        }
    if (end == std::string_view::npos) return *why = "its directory is missing", false;
    const u32 count = le16(zip, end + 10), dir_len = le32(zip, end + 12), dir = le32(zip, end + 16);
    if (le16(zip, end + 4) || le16(zip, end + 6) || le16(zip, end + 8) != count) return *why = "a zip in several volumes", false;
    if (count == 0xFFFF || dir == 0xFFFFFFFFu || dir_len == 0xFFFFFFFFu) return *why = "a zip64 file, which blit does not write", false;
    if (static_cast<u64>(dir) + dir_len != end) return *why = "its directory is not where it says", false;
    std::vector<Entry> entries;
    for (size_t at = dir; at < end;) {
        if (end - at < kCentral || le32(zip, at) != 0x02014b50) return *why = "its directory is damaged", false;
        Entry e;
        e.at = at;
        e.len = kCentral + le16(zip, at + 28) + le16(zip, at + 30) + le16(zip, at + 32);
        if (e.len > end - at) return *why = "its directory is damaged", false;
        e.name = zip.substr(at + kCentral, le16(zip, at + 28));
        e.local = le32(zip, at + 42);
        if (le32(zip, at + 20) == 0xFFFFFFFFu || le32(zip, at + 24) == 0xFFFFFFFFu || le32(zip, at + 42) == 0xFFFFFFFFu) return *why = "a zip64 file, which blit does not write", false;
        if (e.local >= dir || dir - e.local < kLocal || le32(zip, e.local) != 0x04034b50) return *why = "damaged at " + std::string(e.name), false;
        entries.push_back(e);
        at += e.len;
    }
    if (entries.size() != count) return *why = "its directory is damaged", false;
    // In the order their bytes are in: each one's go on to the next one's.
    std::vector<Entry*> order;
    for (Entry& e : entries) order.push_back(&e);
    std::ranges::sort(order, {}, &Entry::local);
    for (size_t i = 0; i < order.size(); ++i) {
        order[i]->end = i + 1 < order.size() ? order[i + 1]->local : dir;
        if (order[i]->end <= order[i]->local) return *why = "damaged at " + std::string(order[i]->name), false;
    }
    for (const auto& [path, bytes] : files) {
        const auto n = std::ranges::count(entries, std::string_view(path), &Entry::name);
        if (n != 1) return *why = n ? path + " is in it twice" : "no " + path + " in it", false;
        if (bytes.size() > kMost) return *why = path + " is too large", false;
    }

    std::string made(zip.substr(0, order.empty() ? dir : order.front()->local)), index(zip.substr(dir, dir_len));
    for (const Entry* e : order) {
        const size_t here = e->at - dir;
        if (made.size() > kMost) return *why = "too large for a zip", false;
        put32(index, here + 42, static_cast<u32>(made.size()));
        const auto f = std::ranges::find(files, e->name, [](const auto& x) { return std::string_view(x.first); });
        if (f == files.end()) {
            made += zip.substr(e->local, e->end - e->local);
            continue;
        }
        if (le16(zip, e->at + 8) & 0x2041) return *why = f->first + " is encrypted", false;
        std::string packed;
        const u32 method = le16(zip, e->at + 10);
        if (method == 0) packed = f->second;
        else if (method != 8) return *why = f->first + " is packed a way blit does not pack", false;
        else if (!deflated(f->second, &packed)) return *why = "zlib could not pack " + f->first, false;
        const size_t head = kLocal + le16(zip, e->local + 26) + le16(zip, e->local + 28);
        if (head > e->end - e->local) return *why = "damaged at " + f->first, false;
        std::string local(zip.substr(e->local, head));
        const u32 crc = static_cast<u32>(crc32(crc32(0, nullptr, 0), reinterpret_cast<const Bytef*>(f->second.data()), static_cast<uInt>(f->second.size())));
        // (The sizes are in the header, so none are to follow the data: bit 3.)
        const u32 flags = le16(zip, e->at + 8) & ~8u;
        put16(local, 6, flags);
        put32(local, 14, crc);
        put32(local, 18, static_cast<u32>(packed.size()));
        put32(local, 22, static_cast<u32>(f->second.size()));
        put16(index, here + 8, flags);
        put32(index, here + 16, crc);
        put32(index, here + 20, static_cast<u32>(packed.size()));
        put32(index, here + 24, static_cast<u32>(f->second.size()));
        made += local;
        made += packed;
    }
    if (made.size() + index.size() + kEnd > kMost) return *why = "too large for a zip", false;
    std::string last(zip.substr(end));
    put32(last, 16, static_cast<u32>(made.size()));
    *out = made + index + last;
    return true;
}

}  // namespace blit
