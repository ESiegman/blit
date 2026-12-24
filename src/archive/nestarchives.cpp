// Archives found inside other files (nest.hpp): zip and tar (read by
// archive.cpp), cpio (a Linux initramfs), and `ar` (a static library, a
// .deb), whose files are read here.
#include <algorithm>
#include <charconv>

#include "nest.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

std::string files_words(size_t n) { return std::to_string(n) + (n == 1 ? " file" : " files"); }

// A zip's end: the first directory end that says it starts where this one does.
bool zip_here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes b{all.substr(static_cast<size_t>(at))};
    if (b.at(26, 2) == 0 || b.at(26, 2) > 1024 || b.at(8, 2) > 99) return false;
    for (size_t e = b.b.find("PK\5\6"sv); e != std::string_view::npos; e = b.b.find("PK\5\6"sv, e + 4)) {
        b.ok = true;
        const u64 count = b.at(e + 10, 2), size = b.at(e + 12, 4), dir = b.at(e + 16, 4), note = b.at(e + 20, 2);
        if (!b.ok) return false;
        if (dir + size != e || b.b.substr(static_cast<size_t>(dir), 4) != "PK\1\2") continue;
        f->size = std::min<u64>(e + 22 + note, b.b.size());
        f->what = files_words(count);
        return true;
    }
    return false;
}

bool read_as(std::string_view bytes, const char* name, Archive* out, std::string* why) { return archive_read(std::string(bytes), name, out, why, kNestMost); }

u64 octal(std::string_view s) {
    u64 v = 0;
    s = str_trim(s.substr(0, std::min(s.find('\0'), s.size())));
    std::from_chars(s.data(), s.data() + s.size(), v, 8);
    return v;
}

bool tar_here(std::string_view all, u64 at, NestFound* f) {
    const std::string_view b = all.substr(static_cast<size_t>(at));
    u64 p = 0;
    size_t files = 0;
    while (p + 512 <= b.size()) {
        const std::string_view h = b.substr(static_cast<size_t>(p), 512);
        if (h.find_first_not_of('\0') == std::string_view::npos) {
            p += 512;
            // (Two empty blocks end it, and zeroes to a whole record.)
            while (p + 512 <= b.size() && p % 10240 && b.substr(static_cast<size_t>(p), 512).find_first_not_of('\0') == std::string_view::npos) p += 512;
            break;
        }
        u64 sum = 0;
        for (size_t i = 0; i < 512; ++i) sum += i >= 148 && i < 156 ? ' ' : static_cast<u8>(h[i]);
        if (sum != octal(h.substr(148, 8))) break;
        const u64 size = static_cast<u8>(h[124]) & 0x80 ? ~0ull : octal(h.substr(124, 12));
        if (size > b.size() - p - 512) return false;
        files += h[156] == '0' || h[156] == '\0';
        p += 512 + (size + 511) / 512 * 512;
    }
    if (!p) return false;
    f->size = std::min<u64>(p, b.size()), f->what = files_words(files);
    return true;
}

// ---------------------------------------------------------------- cpio

struct CpioFile {
    std::string_view name, data;
    u32 mode = 0;
};
// The entry at *at, stepped over; false when none starts there.
bool cpio_next(std::string_view b, u64* at, CpioFile* f) {
    if (*at >= b.size()) return false;
    const bool newc = b.substr(static_cast<size_t>(*at)).starts_with("07070") && b.size() - *at > 110 && (b[static_cast<size_t>(*at) + 5] == '1' || b[static_cast<size_t>(*at) + 5] == '2');
    const bool odc = !newc && b.size() - *at > 76 && b.substr(static_cast<size_t>(*at)).starts_with("070707");
    if (!newc && !odc) return false;
    bool ok = true;
    const auto field = [&](size_t off, size_t n) {
        const std::string_view s = b.substr(static_cast<size_t>(*at) + off, n);
        u64 v = 0;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), v, newc ? 16 : 8);
        ok = ok && r.ec == std::errc() && r.ptr == s.data() + s.size();
        return v;
    };
    f->mode = static_cast<u32>(newc ? field(14, 8) : field(18, 6));
    const u64 size = newc ? field(54, 8) : field(65, 11), named = newc ? field(94, 8) : field(59, 6);
    if (!ok || !named || named > 4096) return false;
    const u64 pad = newc ? 3 : 0, name = *at + (newc ? 110 : 76), data = (name + named + pad) & ~pad;
    if (data > b.size() || size > b.size() - data) return false;
    f->name = b.substr(static_cast<size_t>(name), static_cast<size_t>(named - 1));
    f->data = b.substr(static_cast<size_t>(data), static_cast<size_t>(size));
    *at = (data + size + pad) & ~pad;
    return true;
}

bool cpio_here(std::string_view all, u64 at, NestFound* f) {
    const std::string_view b = all.substr(static_cast<size_t>(at));  // (its padding is from its start)
    u64 p = 0;
    size_t files = 0;
    for (CpioFile e; cpio_next(b, &p, &e);) {
        if (e.name == "TRAILER!!!") {
            f->size = std::min<u64>(p, b.size()), f->what = files_words(files);
            return true;
        }
        files += (e.mode & 0170000) == 0100000;
    }
    return false;
}

bool cpio_open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string*) {
    u64 p = 0;
    for (CpioFile e; out->entries.size() < kNestFiles && cpio_next(b, &p, &e) && e.name != "TRAILER!!!";) {
        ArchiveEntry a;
        bool ok = true;
        for (const std::string_view part : str_split(e.name, '/')) {
            if (part.empty() || part == ".") continue;
            ok = ok && nest_name_ok(part);
            a.path += (a.path.empty() ? "" : "/") + std::string(part);
        }
        const u32 type = e.mode & 0170000;
        if (!ok || a.path.empty() || (type != 0040000 && type != 0100000 && type != 0120000)) continue;
        a.dir = type == 0040000;
        if (type == 0120000) a.link = nest_plain(e.data, 4096);
        a.at = static_cast<u64>(e.data.data() - b.data()), a.size = a.packed = a.dir ? 0 : e.data.size();
        out->entries.push_back(std::move(a));
    }
    out->take = nest_slices(b, std::move(held));
    return true;
}

// ---------------------------------------------------------------- ar

bool ar_here(std::string_view all, u64 at, NestFound* f) {
    const std::string_view b = all.substr(static_cast<size_t>(at));
    u64 p = 8;
    size_t members = 0;
    while (p + 60 <= b.size() && b.substr(static_cast<size_t>(p) + 58, 2) == "`\n") {
        u64 size = 0;
        const std::string_view digits = str_trim(b.substr(static_cast<size_t>(p) + 48, 10));
        std::from_chars(digits.data(), digits.data() + digits.size(), size);
        if (size > b.size() - p - 60) return false;
        members += b[static_cast<size_t>(p)] != '/';
        p += 60 + size + (size & 1);
    }
    if (p == 8) return false;
    f->size = std::min<u64>(p, b.size()), f->what = std::to_string(members) + (members == 1 ? " member" : " members");
    return true;
}

bool ar_open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string*) {
    std::string_view names;
    for (u64 p = 8; p + 60 <= b.size() && out->entries.size() < kNestFiles;) {
        const std::string_view h = b.substr(static_cast<size_t>(p), 60);
        u64 size = 0;
        const std::string_view digits = str_trim(h.substr(48, 10));
        std::from_chars(digits.data(), digits.data() + digits.size(), size);
        if (size > b.size() - p - 60) break;
        u64 data = p + 60;
        p = data + size + (size & 1);
        std::string_view name = str_trim_right(h.substr(0, 16));
        if (name == "//") names = b.substr(static_cast<size_t>(data), static_cast<size_t>(size));
        if (name == "/" || name == "//" || name == "/SYM64/") continue;
        u64 n = 0;
        if (name.starts_with("#1/")) {
            std::from_chars(name.data() + 3, name.data() + name.size(), n);
            n = std::min(n, size), name = b.substr(static_cast<size_t>(data), static_cast<size_t>(n));
            name = name.substr(0, name.find('\0'));
            data += n, size -= n;
        } else if (name.size() > 1 && name[0] == '/') {
            std::from_chars(name.data() + 1, name.data() + name.size(), n);
            name = n < names.size() ? names.substr(static_cast<size_t>(n)) : std::string_view();
            name = name.substr(0, name.find('\n'));
        }
        if (name.size() > 1 && name.ends_with('/')) name.remove_suffix(1);
        if (!nest_name_ok(name)) continue;
        ArchiveEntry e;
        e.path = std::string(name), e.at = data, e.size = e.packed = size;
        out->entries.push_back(std::move(e));
    }
    out->take = nest_slices(b, std::move(held));
    return true;
}

}  // namespace

const NestKind kNestZip = {"zip", NestKind::kArchive, ".zip", {"PK\3\4"sv}, 0, zip_here,
                           [](std::string_view b, std::shared_ptr<const void>, const std::string&, Archive* out, std::string* why) { return read_as(b, "x.zip", out, why); }, ""};
const NestKind kNestTar = {"tar", NestKind::kArchive, ".tar", {"ustar"sv}, 257, tar_here,
                           [](std::string_view b, std::shared_ptr<const void>, const std::string&, Archive* out, std::string* why) { return read_as(b, "x.tar", out, why); }, ""};
const NestKind kNestCpio = {"cpio", NestKind::kArchive, ".cpio", {"070701"sv, "070702"sv, "070707"sv}, 0, cpio_here, cpio_open, ""};
const NestKind kNestAr = {"ar", NestKind::kArchive, ".a", {"!<arch>\n"sv}, 0, ar_here, ar_open, ""};

}  // namespace blit
