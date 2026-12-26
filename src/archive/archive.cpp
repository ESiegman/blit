#include "archive.hpp"

#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>

#include "fsio.hpp"
#include "inflate.hpp"

#include <sys/stat.h>

namespace blit {

namespace {

constexpr u64 kMostTaken = 2ull << 30;       // (one file taken out, at most)
constexpr u64 kMostExtracted = 16ull << 30;  // (all of what one extract writes)

bool ends_with_any_case(std::string_view s, std::string_view end) {
    if (s.size() < end.size()) return false;
    for (size_t i = 0; i < end.size(); ++i) {
        char c = s[s.size() - end.size() + i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        if (c != end[i]) return false;
    }
    return true;
}

u32 le16(const std::string& b, u64 at) { return at + 2 <= b.size() ? static_cast<u8>(b[at]) | static_cast<u8>(b[at + 1]) << 8 : 0; }
u32 le32(const std::string& b, u64 at) { return at + 4 <= b.size() ? le16(b, at) | le16(b, at + 2) << 16 : 0; }
u64 le64(const std::string& b, u64 at) { return static_cast<u64>(le32(b, at)) | static_cast<u64>(le32(b, at + 4)) << 32; }

// A path as an archive names it, made plain: '\' as '/', no "./" or '/' at
// either end, no empty parts. A name with a ".." part comes back empty, and
// so is not listed at all: it would climb out of the folder it is taken out
// to, or out of blit's cache as a file is opened ("a/../../.bashrc").
std::string plain_path(std::string_view p) {
    std::string out;
    size_t at = 0;
    while (at <= p.size()) {
        size_t end = p.find_first_of("/\\", at);
        if (end == std::string_view::npos) end = p.size();
        const std::string_view part = p.substr(at, end - at);
        if (part == "..") return {};
        if (!part.empty() && part != ".") out += (out.empty() ? "" : "/") + std::string(part);
        at = end + 1;
    }
    return out;
}

// The folders each entry is in, listed too (once), where the archive does not.
void add_folders(Archive* a) {
    std::set<std::string> have;
    for (const ArchiveEntry& e : a->entries)
        if (e.dir) have.insert(e.path);
    std::vector<ArchiveEntry> more;
    for (const ArchiveEntry& e : a->entries)
        for (size_t slash = e.path.find('/'); slash != std::string::npos; slash = e.path.find('/', slash + 1)) {
            std::string folder = e.path.substr(0, slash);
            if (have.insert(folder).second) {
                ArchiveEntry f;
                f.path = std::move(folder);
                f.dir = true;
                more.push_back(std::move(f));
            }
        }
    a->entries.insert(a->entries.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
}

// Zip: its central directory, from the end of it (zip64's where the sizes need it).
bool read_zip(Archive* a, std::string* why) {
    const std::string& b = a->bytes;
    if (b.size() < 22) return *why = "too short to be a zip", false;
    u64 eocd = std::string::npos;
    const u64 lowest = b.size() > 22 + 65535 ? b.size() - 22 - 65535 : 0;
    for (u64 i = b.size() - 22 + 1; i-- > lowest;)
        if (le32(b, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd == std::string::npos) return *why = "no zip directory at its end", false;
    u64 count = le16(b, eocd + 10), dir_at = le32(b, eocd + 16);
    if (eocd >= 20 && le32(b, eocd - 20) == 0x07064b50) {  // (zip64's end, found by its locator)
        const u64 z = le64(b, eocd - 20 + 8);
        if (z + 56 <= b.size() && le32(b, z) == 0x06064b50) count = le64(b, z + 32), dir_at = le64(b, z + 48);
    }
    u64 at = dir_at;
    for (u64 k = 0; k < count; ++k) {
        if (at + 46 > b.size() || le32(b, at) != 0x02014b50) return *why = "its directory is damaged", false;
        ArchiveEntry e;
        e.method = static_cast<u16>(le16(b, at + 10));
        u64 packed = le32(b, at + 20), size = le32(b, at + 24), local = le32(b, at + 42);
        const u32 name_len = le16(b, at + 28), extra_len = le16(b, at + 30), note_len = le16(b, at + 32);
        if (at + 46 + name_len + extra_len > b.size()) return *why = "its directory is damaged", false;
        const std::string name = b.substr(at + 46, name_len);
        // (zip64's sizes, in its extra field, for those that need them: in order)
        for (u64 x = at + 46 + name_len, xend = x + extra_len; x + 4 <= xend;) {
            const u32 id = le16(b, x), len = le16(b, x + 2);
            if (id == 1) {
                u64 f = x + 4;
                if (size == 0xFFFFFFFFu && f + 8 <= x + 4 + len) size = le64(b, f), f += 8;
                if (packed == 0xFFFFFFFFu && f + 8 <= x + 4 + len) packed = le64(b, f), f += 8;
                if (local == 0xFFFFFFFFu && f + 8 <= x + 4 + len) local = le64(b, f);
            }
            x += 4 + len;
        }
        at += 46 + name_len + extra_len + note_len;
        e.dir = !name.empty() && (name.back() == '/' || name.back() == '\\');
        e.path = plain_path(name);
        if (e.path.empty()) continue;
        e.size = size, e.packed = packed, e.at = local;
        a->entries.push_back(std::move(e));
    }
    return true;
}

// A number as tar writes it: octal digits (spaces and NULs about them), or
// base-256 with the top bit of its first byte set.
u64 tar_number(std::string_view f) {
    if (!f.empty() && (static_cast<u8>(f[0]) & 0x80)) {
        u64 n = static_cast<u8>(f[0]) & 0x7F;
        for (size_t i = 1; i < f.size(); ++i) n = n << 8 | static_cast<u8>(f[i]);
        return n;
    }
    u64 n = 0;
    for (const char c : f)
        if (c >= '0' && c <= '7') n = n * 8 + static_cast<u64>(c - '0');
        else if (n || (c != ' ' && c != '\0')) break;
    return n;
}

std::string_view tar_text(std::string_view f) { return f.substr(0, std::min(f.size(), f.find('\0'))); }

// Tar: a 512-byte header a file, its bytes after it to the next 512;
// ustar's prefix, GNU's long names (L) and pax's paths (x, g) as they name it.
bool read_tar(Archive* a, std::string* why) {
    const std::string& b = a->bytes;
    std::string long_name;  // (the next entry's, from the one before it)
    bool ended = false;     // (the blocks of nothing at a tar's end are there)
    for (u64 at = 0; at + 512 <= b.size();) {
        const std::string_view h(b.data() + at, 512);
        if (ended = h.find_first_not_of('\0') == std::string_view::npos; ended) break;  // (the end: blocks of nothing)
        u64 sum = 0;
        for (size_t i = 0; i < 512; ++i) sum += i >= 148 && i < 156 ? ' ' : static_cast<u8>(h[i]);
        if (sum != tar_number(h.substr(148, 8))) return *why = a->entries.empty() ? "not a tar" : "damaged after " + a->entries.back().path, false;
        const char type = h[156];
        const u64 size = tar_number(h.substr(124, 12));
        const u64 data = at + 512;
        // (Checked before it is added to: a size near 2^64 would wrap the
        // sums back to this header, read again for ever.)
        if (size > b.size() - data) return *why = "cut short", false;
        at = data + (size + 511) / 512 * 512;
        if (type == 'L') {  // (GNU: the next one's name)
            long_name = std::string(tar_text(std::string_view(b).substr(data, size)));
            continue;
        }
        if (type == 'x' || type == 'g') {  // (pax: "LEN key=value\n"s; a path for the next one)
            const std::string_view recs(b.data() + data, size);
            for (size_t r = 0; r < recs.size();) {
                const size_t sp = recs.find(' ', r);
                const u64 len = sp == std::string_view::npos ? 0 : std::strtoull(std::string(recs.substr(r, sp - r)).c_str(), nullptr, 10);
                if (!len || len > recs.size() - r) break;  // (not r + len: a length near 2^64 would wrap)
                const std::string_view rec = recs.substr(sp + 1, r + len - sp - 2);
                if (type == 'x' && rec.starts_with("path=")) long_name = std::string(rec.substr(5));
                r += len;
            }
            continue;
        }
        const bool named = !long_name.empty();  // (by the entry before it: whole)
        std::string name = named ? std::exchange(long_name, {}) : std::string(tar_text(h.substr(0, 100)));
        if (!named && h.substr(257, 5) == "ustar") {  // (ustar's prefix: the folders before the name)
            const std::string_view prefix = tar_text(h.substr(345, 155));
            if (!prefix.empty()) name = std::string(prefix) + "/" + name;
        }
        if (type != '0' && type != '\0' && type != '7' && type != '5') continue;  // (links, devices: not taken)
        ArchiveEntry e;
        e.dir = type == '5' || (!name.empty() && name.back() == '/');
        e.path = plain_path(name);
        if (e.path.empty()) continue;
        e.size = size, e.packed = size, e.at = data;
        a->entries.push_back(std::move(e));
    }
    // (A part of a header left, or a name whose file is not there. One that
    // stops right after a whole entry is taken as it is: some leave the end out.)
    if (!ended && (b.size() % 512 != 0 || !long_name.empty())) return *why = "cut short" + (a->entries.empty() ? std::string() : " after " + a->entries.back().path), false;
    return true;
}

bool unzstd(const std::string& in, std::string* out, u64 most, std::string* why) {
    ZSTD_DStream* z = ZSTD_createDStream();
    if (!z) return *why = "zstd could not start", false;
    ZSTD_inBuffer src{in.data(), in.size(), 0};
    std::string buf(ZSTD_DStreamOutSize(), '\0');
    size_t r = 1;       // (0: a frame ended, and all of it is out)
    bool more = false;  // (the buffer was filled: there may be more of what is read already)
    while (src.pos < src.size || more) {
        ZSTD_outBuffer dst{buf.data(), buf.size(), 0};
        r = ZSTD_decompressStream(z, &dst, &src);
        if (ZSTD_isError(r)) {
            ZSTD_freeDStream(z);
            return *why = std::string("its zstd is damaged: ") + ZSTD_getErrorName(r), false;
        }
        out->append(buf.data(), dst.pos);
        if (out->size() > most) {
            ZSTD_freeDStream(z);
            return *why = "larger than blit unpacks", false;
        }
        more = r != 0 && dst.pos == dst.size;
    }
    ZSTD_freeDStream(z);
    if (r != 0) return *why = "its zstd is cut short", false;
    return true;
}

}  // namespace

bool is_archive_name(std::string_view name) {
    for (const char* end : {".zip", ".whl", ".jar", ".pack", ".tar", ".tar.gz", ".tgz", ".tar.zst", ".tzst"})
        if (ends_with_any_case(name, end) && name.size() > std::strlen(end)) return true;
    return false;
}

bool archive_read(std::string bytes, std::string_view name, Archive* out, std::string* why, u64 most) {
    *out = Archive{};
    const bool gz = ends_with_any_case(name, ".tar.gz") || ends_with_any_case(name, ".tgz") || (bytes.size() > 2 && static_cast<u8>(bytes[0]) == 0x1F && static_cast<u8>(bytes[1]) == 0x8B);
    const bool zst = ends_with_any_case(name, ".tar.zst") || ends_with_any_case(name, ".tzst") || (bytes.size() > 4 && le32(bytes, 0) == 0xFD2FB528u);
    if (gz || zst) {
        std::string tar;
        if (!(gz ? gunzip(bytes, &tar, most, why) : unzstd(bytes, &tar, most, why))) return false;
        out->kind = gz ? "tar.gz" : "tar.zst";
        out->bytes = std::move(tar);
        if (!read_tar(out, why)) return false;
    } else if (bytes.size() >= 4 && le32(bytes, 0) == 0x04034b50) {
        out->kind = "zip";
        out->bytes = std::move(bytes);
        if (!read_zip(out, why)) return false;
    } else if (bytes.size() >= 512 && (std::string_view(bytes).substr(257, 5) == "ustar" || ends_with_any_case(name, ".tar"))) {
        out->kind = "tar";
        out->bytes = std::move(bytes);
        if (!read_tar(out, why)) return false;
    } else if (bytes.size() >= 22 && ends_with_any_case(name, ".zip")) {  // (an empty zip: its end alone)
        out->kind = "zip";
        out->bytes = std::move(bytes);
        if (!read_zip(out, why)) return false;
    } else {
        return *why = "not an archive blit reads (zip, tar, .tar.gz, .tar.zst)", false;
    }
    add_folders(out);
    return true;
}

std::vector<const ArchiveEntry*> archive_folder(const Archive& a, std::string_view folder) {
    std::vector<const ArchiveEntry*> out;
    std::set<std::string_view> seen;
    for (const ArchiveEntry& e : a.entries) {
        const std::string_view p = e.path;
        if (!folder.empty() && !(p.size() > folder.size() && p.starts_with(folder) && p[folder.size()] == '/')) continue;
        const std::string_view rest = folder.empty() ? p : p.substr(folder.size() + 1);
        if (rest.empty() || rest.find('/') != std::string_view::npos) continue;
        if (seen.insert(p).second) out.push_back(&e);
    }
    std::ranges::stable_sort(out, [](const ArchiveEntry* x, const ArchiveEntry* y) {
        if (x->dir != y->dir) return x->dir;
        return x->path < y->path;
    });
    return out;
}

bool archive_take(const Archive& a, const ArchiveEntry& e, std::string* out, std::string* why) {
    out->clear();
    if (e.dir) return *why = e.path + " is a folder", false;
    if (!e.link.empty()) return *why = e.path + " is a link to " + e.link, false;
    if (a.take) {
        if (!a.take(e, out, why)) return false;
        if (out->size() > e.size) return out->clear(), *why = "damaged at " + e.path, false;  // (more than it was counted as)
        return true;
    }
    const std::string& b = a.bytes;
    if (a.kind != "zip") {  // (a tar's bytes are as they are)
        if (e.at > b.size() || e.size > b.size() - e.at) return *why = "cut short", false;
        out->assign(b, e.at, e.size);
        return true;
    }
    if (e.at > b.size() || b.size() - e.at < 30 || le32(b, e.at) != 0x04034b50) return *why = "damaged at " + e.path, false;
    const u64 data = e.at + 30 + le16(b, e.at + 26) + le16(b, e.at + 28);
    // (Compared without adding to it: a zip64 size near 2^64 would wrap.)
    if (data > b.size() || e.packed > b.size() - data) return *why = "cut short at " + e.path, false;
    if (e.method == 0) {  // (as it is: its two sizes are one, and what it was counted as is what it takes)
        if (e.packed != e.size) return *why = "damaged at " + e.path, false;
        out->assign(b, data, e.packed);
        return true;
    }
    if (e.method != 8) return *why = e.path + " is packed a way blit does not unpack (method " + std::to_string(e.method) + ")", false;
    // (The size the directory says is not believed: no more than deflate
    // can make of what is packed (1032 to 1), nor than blit takes out.)
    if (e.size > kMostTaken || e.size / 1032 > e.packed + 1) return *why = e.path + " is larger than blit takes out of an archive", false;
    if (!inflate_exact(std::string_view(b).substr(data, e.packed), Packed::kRaw, e.size, out)) return *why = "damaged at " + e.path, false;
    return true;
}

std::vector<std::pair<const ArchiveEntry*, std::string>> archive_part(const Archive& a, std::string_view under, std::vector<std::string>* left_out) {
    std::vector<std::pair<const ArchiveEntry*, std::string>> out;
    const size_t slash = under.rfind('/');
    const size_t cut = under.empty() ? 0 : slash == std::string_view::npos ? 0 : slash + 1;  // (what is above it: not kept)
    for (const ArchiveEntry& e : a.entries) {
        if (!e.link.empty()) continue;
        if (!under.empty() && e.path != under && !(e.path.size() > under.size() && e.path.starts_with(under) && e.path[under.size()] == '/')) continue;
        // (Nothing that would land outside the folder. A ':' further on, as
        // in a time, is a part of the name.)
        const std::string_view p = e.path, to = p.substr(cut);
        const bool drive = to.size() >= 2 && to[1] == ':' && ((to[0] >= 'a' && to[0] <= 'z') || (to[0] >= 'A' && to[0] <= 'Z')) && (to.size() == 2 || to[2] == '/');
        if (drive || p.starts_with("../") || p == ".." || p.find("/../") != std::string_view::npos || p.ends_with("/..") || p.find('\\') != std::string_view::npos) {
            if (left_out && !e.dir) left_out->push_back(e.path);
            continue;
        }
        out.emplace_back(&e, std::string(to));
    }
    return out;
}

std::string archive_left_out(const Archive& a, std::string_view under) {
    std::vector<std::string> names;
    (void)archive_part(a, under, &names);
    if (names.empty()) return {};
    return std::to_string(names.size()) + (names.size() == 1 ? " file" : " files") + " left out, named outside the folder (" + names[0] + (names.size() > 1 ? ", \xE2\x80\xA6)" : ")");
}

namespace {

// A tar entry's header and bytes: ustar's, its numbers in octal.
void tar_add(std::string* tar, std::string_view name, char type, std::string_view bytes) {
    std::string h(512, '\0');
    auto put = [&h](size_t at, std::string_view v) { h.replace(at, v.size(), v); };
    auto octal = [&put](size_t at, size_t digits, u64 v) {
        std::string s(digits, '0');
        for (size_t i = digits; i-- > 0; v >>= 3) s[i] = static_cast<char>('0' + (v & 7));
        put(at, s);
    };
    put(0, name.substr(0, 100));
    octal(100, 7, 0644), octal(108, 7, 0), octal(116, 7, 0);
    octal(124, 11, bytes.size()), octal(136, 11, 0);
    put(148, "        ");
    h[156] = type;
    put(257, std::string_view("ustar\00000", 8));
    u64 sum = 0;
    for (const char c : h) sum += static_cast<u8>(c);
    octal(148, 6, sum);
    h[154] = '\0';
    *tar += h;
    *tar += bytes;
    tar->resize((tar->size() + 511) / 512 * 512, '\0');
}

}  // namespace

std::string archive_pack(const std::vector<std::pair<std::string, std::string>>& files, std::string* why) {
    std::string tar;
    for (const auto& [name, bytes] : files) {
        if (name.size() > 100) tar_add(&tar, "././@LongLink", 'L', name + '\0');  // (GNU's way with a long one)
        tar_add(&tar, name, '0', bytes);
    }
    tar.resize(tar.size() + 1024, '\0');
    z_stream z{};
    if (deflateInit2(&z, 6, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return *why = "zlib could not start", std::string();
    std::string out;
    std::vector<char> room(1u << 18);
    int r = Z_OK;
    for (size_t at = 0; r == Z_OK;) {
        const size_t n = std::min<size_t>(tar.size() - at, 1u << 30);  // (zlib counts in 32 bits)
        z.next_in = reinterpret_cast<Bytef*>(tar.data() + at), z.avail_in = static_cast<uInt>(n);
        at += n;
        const int how = at == tar.size() ? Z_FINISH : Z_NO_FLUSH;
        do {
            z.next_out = reinterpret_cast<Bytef*>(room.data()), z.avail_out = static_cast<uInt>(room.size());
            r = deflate(&z, how);
            out.append(room.data(), room.size() - z.avail_out);
        } while (r == Z_OK && (z.avail_out == 0 || z.avail_in > 0));
        if (r == Z_BUF_ERROR && how == Z_NO_FLUSH) r = Z_OK;  // (all of this piece taken)
    }
    deflateEnd(&z);
    if (r != Z_STREAM_END) return *why = "it could not be packed", std::string();
    return out;
}

std::string archive_zip(const std::vector<std::pair<std::string, std::string>>& files, std::string* why) {
    std::string out, listed;
    auto le = [](std::string* s, u64 v, int bytes) {
        for (int i = 0; i < bytes; ++i) *s += static_cast<char>((v >> (8 * i)) & 0xff);
    };
    for (const auto& [name, bytes] : files) {
        if (bytes.size() >= 0xffffffffu || out.size() >= 0xffffffffu || name.size() > 0xffff) return *why = "it is too large for a zip", std::string();
        uLongf room = compressBound(static_cast<uLong>(bytes.size()));
        std::string packed(room, '\0');
        z_stream z{};
        if (deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return *why = "zlib could not start", std::string();
        std::string in = bytes;  // (zlib's next_in is not const)
        z.next_in = reinterpret_cast<Bytef*>(in.data()), z.avail_in = static_cast<uInt>(in.size());
        z.next_out = reinterpret_cast<Bytef*>(packed.data()), z.avail_out = static_cast<uInt>(packed.size());
        const int r = deflate(&z, Z_FINISH);
        packed.resize(z.total_out);
        deflateEnd(&z);
        const bool stored = r != Z_STREAM_END || packed.size() >= bytes.size();
        const std::string& data = stored ? bytes : packed;
        // (What the entry's own header and the list at the end both say: the
        // version that reads it, UTF-8 names, how, 1980's first day, its sum and sizes.)
        std::string same;
        le(&same, 20, 2), le(&same, 0x0800, 2), le(&same, stored ? 0 : 8, 2), le(&same, 0, 2), le(&same, 0x21, 2);
        le(&same, crc32(0, reinterpret_cast<const Bytef*>(bytes.data()), static_cast<uInt>(bytes.size())), 4);
        le(&same, data.size(), 4), le(&same, bytes.size(), 4), le(&same, name.size(), 2), le(&same, 0, 2);
        listed += "PK\x01\x02";
        le(&listed, 20, 2);
        listed += same;
        le(&listed, 0, 2), le(&listed, 0, 2), le(&listed, 0, 2), le(&listed, 0, 4), le(&listed, out.size(), 4);
        listed += name;
        out += "PK\x03\x04" + same + name + data;
    }
    if (out.size() + listed.size() >= 0xffffffffu || files.size() > 0xffff) return *why = "it is too large for a zip", std::string();
    const u64 at = out.size();
    out += listed + "PK\x05\x06";
    le(&out, 0, 4), le(&out, files.size(), 2), le(&out, files.size(), 2), le(&out, listed.size(), 4), le(&out, at, 4), le(&out, 0, 2);
    return out;
}

// Whether a part of `rel` under `dir` that is already there is a link (on
// this machine): what is written through one could land outside the folder
// ("lib" a link to ~, then "lib/.bashrc"), so nothing is. (Another
// machine's folder, "ssh://host/...", is not looked at from here.)
static bool through_link(const std::string& dir, std::string_view rel) {
    for (size_t at = rel.find('/'); ; at = rel.find('/', at + 1)) {
        struct stat st;
        const std::string part = dir + "/" + std::string(rel.substr(0, at));
        if (::lstat(part.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) return true;
        if (at == std::string_view::npos) return false;
    }
}

bool archive_fits(const Archive& a, std::string_view under, std::string* why) {
    u64 total = 0;
    for (const auto& [e, rel] : archive_part(a, under))
        if (!e->dir) total = std::min(total + std::min<u64>(e->size, kMostExtracted), 2 * kMostExtracted);
    if (total > kMostExtracted) return *why = "it would unpack to more than " + std::to_string(kMostExtracted >> 30) + " GB", false;
    return true;
}

bool archive_extract(const Archive& a, std::string_view under, const std::string& dir, u32* n, std::string* why, const std::set<std::string>& leave, std::stop_token stop) {
    std::string err;
    if (!archive_fits(a, under, why)) return false;
    if (!fs_mkdirs(dir, &err)) return *why = err, false;
    for (const auto& [e, rel] : archive_part(a, under)) {
        if (stop.stop_requested()) return *why = "stopped", false;
        const std::string to = dir + "/" + rel;
        if (leave.contains(rel)) continue;
        if (through_link(dir, rel)) return *why = to + " is through a link, which could lead out of " + dir + ": nothing written there", false;
        if (e->dir) {
            if (!fs_mkdirs(to, &err)) return *why = err, false;
            continue;
        }
        if (const size_t slash = to.rfind('/'); slash != std::string::npos && !fs_mkdirs(to.substr(0, slash), &err)) return *why = err, false;
        std::string bytes;
        if (!archive_take(a, *e, &bytes, why)) return false;
        if (!fs_write(to, bytes, &err)) return *why = err, false;
        ++*n;
    }
    return true;
}

}  // namespace blit
