// Files that hold others, for the binary inspector (binfile.hpp): a
// filesystem, a disk's image, a boot image, an archive or a packed file
// (nest.hpp) as its model, its bytes and what they are. Its Contents tab
// (bincontents.cpp) opens them.
#include <algorithm>

#include "binfile.hpp"
#include "nest.hpp"

namespace blit {

namespace {

// Whether the bytes start as one of a kind; one known by only two bytes
// needs a name that goes with it too.
bool starts_as(const NestKind& k, std::string_view name, std::string_view head) {
    static constexpr std::string_view kDisks[] = {".img", ".bin", ".raw", ".disk", ".wic", ".sdcard", ".rootfs", ".fat", ".vfat", ".ext2", ".ext3", ".ext4", ".fs"};
    for (const std::string_view m : k.magics)
        if (head.size() >= k.magic_at + m.size() && head.substr(k.magic_at, m.size()) == m) return m.size() > 2 || std::ranges::any_of(kDisks, [&](std::string_view e) { return name.ends_with(e); });
    return !*k.ending ? false : k.magics.empty() && name.ends_with(k.ending);
}

}  // namespace

bool nested_is(std::string_view name, std::string_view head) {
    for (const NestKind* k : {&kNestSquashfs, &kNestLittlefs, &kNestExt, &kNestFat, &kNestGpt, &kNestMbr, &kNestDeviceTree, &kNestUimage, &kNestCpio, &kNestSpiffs})
        if (starts_as(*k, name, head)) return true;
    return false;
}

bool packed_is(std::string_view name, std::string_view head) {
    for (const NestKind* k : nest_kinds())
        if ((k->is == NestKind::kPacked || k == &kNestZip || k == &kNestTar) && starts_as(*k, name, head)) return true;
    return false;
}

bool nested_read(const BinInput& in, BinFile* f, std::string* why) {
    NestFound found = nest_of(*in.bytes);
    if (!found.kind)  // (a disk's: its table)
        for (const NestFound& t : nest_find(std::string_view(*in.bytes).substr(0, 1u << 20), {}))
            if (t.kind && t.kind->is == NestKind::kTable) {
                found = t;
                break;
            }
    if (!found.kind) {
        // (It starts as one and is none: damaged, or only alike.)
        if (!in.any) return *why = "it starts as a filesystem, an archive or an image does, and is damaged or none", false;
        f->format = "bytes", f->kind = "damaged, or of no format blit reads";
    } else {
        f->format = found.kind->name, f->kind = found.kind->is == NestKind::kTable ? "disk image" : nest_is(found.kind->is);
        if (!found.what.empty()) f->facts.push_back(found.what);
        if (!found.name.empty()) f->notes.push_back({"name", found.name});
        f->holds = true;
    }
    f->ranges = true;
    BinSection s;
    s.name = "the file", s.type = "bytes", s.bytes = *in.bytes, s.size = s.bytes.size();
    f->sections.push_back(std::move(s));
    return true;
}

}  // namespace blit
