#include "nest.hpp"

#include <algorithm>
#include <array>

#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

// A packed stream is unpacked to see that it is one, and where it ends.
template <size_t N>
bool packed_here(std::string_view all, u64 at, NestFound* f) {
    const Packing& p = packings()[N];
    std::string out, why;
    u64 used = 0;
    if (!p.unpack(all.substr(static_cast<size_t>(at)), kNestMost, &out, &used, &why)) return false;
    if (!p.sure && out.size() < 1024) return false;  // (chance makes short ones)
    f->size = used;
    f->what = std::to_string(out.size()) + " bytes unpacked";
    return true;
}

// The name a gzip keeps of what it packed ("" none).
std::string gzip_name(std::string_view b) {
    if (!b.starts_with("\x1F\x8B\x08") || b.size() < 12 || !(b[3] & 8)) return {};
    size_t at = 10;
    if (b[3] & 4) at += 2 + (static_cast<u8>(b[10]) | static_cast<size_t>(static_cast<u8>(b[11])) << 8);
    if (at >= b.size()) return {};
    const std::string name = nest_plain(b.substr(at), 200);
    return nest_name_ok(name) ? name : std::string();
}

template <size_t N>
bool packed_open(std::string_view b, std::shared_ptr<const void>, const std::string& name, Archive* out, std::string* why) {
    const Packing& p = packings()[N];
    u64 used = 0;
    out->kind = p.name;
    if (!p.unpack(b, kNestMost, &out->bytes, &used, why)) return false;
    ArchiveEntry e;
    e.path = gzip_name(b);
    const std::string base(path_base(name));
    if (e.path.empty()) e.path = str_lower(base).ends_with(p.ending) && base.size() > std::string_view(p.ending).size() ? base.substr(0, base.size() - std::string_view(p.ending).size()) : "unpacked.bin";
    e.size = e.packed = out->bytes.size();
    out->entries.push_back(std::move(e));
    return true;
}

template <size_t N>
NestKind packed_kind() {
    const Packing& p = packings()[N];
    return {p.name, NestKind::kPacked, p.ending, p.magics, 0, packed_here<N>, packed_open<N>, ""};
}

}  // namespace

const std::vector<const NestKind*>& nest_kinds() {
    static const std::array<NestKind, 7> kPacked = {packed_kind<0>(), packed_kind<1>(), packed_kind<2>(), packed_kind<3>(), packed_kind<4>(), packed_kind<5>(), packed_kind<6>()};
    static const std::vector<const NestKind*> kKinds = [] {
        // (A table before the filesystem that shares its last two bytes;
        // those known by little after those known by much.)
        std::vector<const NestKind*> k = {&kNestSquashfs, &kNestLittlefs, &kNestExt, &kNestFat, &kNestGpt, &kNestMbr, &kNestEspTable, &kNestDeviceTree, &kNestUimage, &kNestMcuboot, &kNestElf, &kNestZip, &kNestTar, &kNestCpio, &kNestAr};
        for (const NestKind& p : kPacked) k.push_back(&p);
        k.push_back(&kNestEsp), k.push_back(&kNestSpiffs);
        return k;
    }();
    return kKinds;
}

const char* nest_is(NestKind::Is is) {
    static constexpr const char* kWords[] = {"filesystem", "archive", "packed", "image", "program", "partition table"};
    return kWords[is];
}

NestFound nest_of(std::string_view bytes) {
    for (const NestKind* k : nest_kinds()) {
        const bool known = k->magics.empty() || std::ranges::any_of(k->magics, [&](std::string_view m) { return bytes.size() > k->magic_at && bytes.substr(k->magic_at).starts_with(m); });
        NestFound f;
        if (!known || k->is == NestKind::kTable || !k->here(bytes, 0, &f)) continue;
        f.kind = k;
        f.size = std::min<u64>(f.size, bytes.size());
        return f;
    }
    return {};
}

bool nest_whole(const NestFound& f, std::string_view all) {
    if (f.at || !f.kind || f.size > all.size()) return false;
    const std::string_view rest = all.substr(static_cast<size_t>(f.size));
    return rest.find_first_not_of('\0') == std::string_view::npos || rest.find_first_not_of('\xFF') == std::string_view::npos;
}

std::vector<NestFound> nest_find(std::string_view all, std::stop_token stop) {
    std::vector<NestFound> out;
    // Which kinds' magics start with each byte.
    struct Magic {
        const NestKind* kind;
        std::string_view bytes;
    };
    std::array<std::vector<Magic>, 256> by;
    for (const NestKind* k : nest_kinds())
        for (const std::string_view m : k->magics) by[static_cast<u8>(m[0])].push_back({k, m});
    // Looked at by where the magic is: one whose magic is not at its start
    // (a filesystem's boot sector) comes after what its first bytes look
    // like, and takes their place.
    u64 free = 0;  // (from here on nothing found yet)
    for (u64 i = 0; i < all.size(); ++i) {
        if (!(i & 0xFFFFF) && stop.stop_requested()) return out;
        for (const Magic& m : by[static_cast<u8>(all[static_cast<size_t>(i)])]) {
            if (!all.substr(static_cast<size_t>(i)).starts_with(m.bytes) || i < m.kind->magic_at) continue;
            const u64 at = i - m.kind->magic_at;
            const bool table = m.kind->is == NestKind::kTable;
            if (at < free && (table || m.kind->magic_at == 0)) continue;
            NestFound f;
            if (!m.kind->here(all, at, &f) || !f.size) continue;
            f.kind = m.kind, f.at = at;
            f.size = std::min<u64>(f.size, all.size() - at);
            // (The file itself is a program: what is in it is asked, not that.)
            if (m.kind->is == NestKind::kProgram && nest_whole(f, all)) break;
            if (at < free) {
                // (Something found in its first blocks is its own, if it holds all of it.)
                if (std::ranges::any_of(out, [&](const NestFound& o) { return o.kind->is != NestKind::kTable && o.at < at + f.size && at < o.at + o.size && (o.at < at || o.at + o.size > at + f.size); })) continue;
                std::erase_if(out, [&](const NestFound& o) { return o.at >= at && o.at + o.size <= at + f.size && o.kind->is != NestKind::kTable; });
            }
            const u64 end = at + f.size;
            out.push_back(std::move(f));
            if (!table && end > free) free = end;
            if (!table && free > i + 1) i = free - 1;
            break;
        }
    }
    // The pieces the partition tables name: what starts in one has its
    // name; one with nothing found is opened as what the table says it is.
    std::vector<NestRegion> regions;
    for (const NestFound& f : out) regions.insert(regions.end(), f.regions.begin(), f.regions.end());
    for (const NestRegion& r : regions) {
        if (r.at >= all.size() || !r.size) continue;
        const auto in = std::ranges::find_if(out, [&](const NestFound& f) { return f.kind && f.kind->is != NestKind::kTable && f.at >= r.at && f.at < r.at + r.size; });
        if (in != out.end()) {
            if (in->name.empty()) in->name = r.name;
            continue;
        }
        NestFound f;
        f.at = r.at, f.size = std::min(r.size, all.size() - r.at);
        f.name = r.name;
        const std::string_view bytes = all.substr(static_cast<size_t>(f.at), static_cast<size_t>(f.size));
        for (const NestKind* k : nest_kinds()) {
            NestFound t;
            if (*k->hint && r.what == k->hint && k->here(bytes, 0, &t)) f.kind = k, f.what = t.what;
        }
        if (!f.kind) f.what = r.what + (bytes.find_first_not_of('\xFF') == std::string_view::npos ? ", empty" : "");
        out.push_back(std::move(f));
    }
    std::ranges::stable_sort(out, {}, &NestFound::at);
    return out;
}

bool nest_open(const NestFound& f, std::string_view all, std::shared_ptr<const void> held, const std::string& name, Archive* out, std::string* why) {
    *out = Archive{};
    if (!f.kind || !f.kind->open) return *why = "nothing is inside it that blit reads", false;
    if (f.at > all.size() || f.size > all.size() - f.at) return *why = "it runs past the end of the file", false;
    out->kind = f.kind->name;
    return f.kind->open(all.substr(static_cast<size_t>(f.at), static_cast<size_t>(f.size)), std::move(held), name, out, why);
}

std::string nest_plain(std::string_view text, size_t most) {
    text = text.substr(0, std::min({text.find('\0'), most, text.size()}));
    std::string out;
    for (const char c : text) out += static_cast<u8>(c) < ' ' || c == 0x7F ? ' ' : c;
    return std::string(str_trim(out));
}

bool nest_name_ok(std::string_view n) { return !n.empty() && n != "." && n != ".." && n.find_first_of(std::string_view("/\\\0", 3)) == std::string_view::npos; }

decltype(Archive::take) nest_slices(std::string_view b, std::shared_ptr<const void> held) {
    return [b, held = std::move(held)](const ArchiveEntry& e, std::string* bytes, std::string* why) {
        if (e.at > b.size() || e.size > b.size() - e.at) return *why = "cut short", false;
        return bytes->assign(b.substr(static_cast<size_t>(e.at), static_cast<size_t>(e.size))), true;
    };
}

void nest_sort(Archive* a) {
    // (By their parts: '/' before any other character, so that a folder's own come right after it.)
    std::ranges::stable_sort(a->entries, [](const ArchiveEntry& x, const ArchiveEntry& y) {
        return std::ranges::lexicographical_compare(x.path, y.path, [](char p, char q) { return (p == '/' ? 0 : static_cast<u8>(p) + 1) < (q == '/' ? 0 : static_cast<u8>(q) + 1); });
    });
}

}  // namespace blit
