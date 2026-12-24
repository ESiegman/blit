// SPIFFS (nest.hpp), an ESP32's older flash filesystem. It has no magic of
// its own at its start: it is looked for where a partition table says one
// is, or as a whole file, and known by what the end of each block's first
// page says of the page's size and how many blocks follow. Files have no
// folders, but may have slashes in their names.
#include <algorithm>
#include <map>

#include "nest.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

struct Shape {
    u32 page = 0, block = 0;
    size_t marked = 0;  // (the blocks that say so)
};

// The page and block sizes under which every block's mark is right.
Shape shape_of(std::string_view b) {
    PackedBytes r{b};
    for (const u32 page : {256u, 128u, 512u, 1024u, 2048u})
        for (const u32 block : {4096u, 8192u, 16384u, 32768u, 65536u}) {
            if (b.size() % block || b.size() < 2 * block || page * 8 > block) continue;
            const u64 blocks = b.size() / block, lookup = std::max<u64>(1, u64{block} / page * 2 / page);
            Shape s{page, block};
            bool ok = true;
            for (u64 i = 0; i < blocks && ok; ++i) {
                const u32 said = r.u16_at(i * block + lookup * page - 4), bare = (0x20140529u ^ page) & 0xFFFF;
                if (said == ((0x20140529u ^ page ^ static_cast<u32>(blocks - i)) & 0xFFFF) || said == bare) ++s.marked;
                else ok = said != 0xFFFF && i + 1 < blocks;  // (a full block has a page's number there; the last ones are kept free)
            }
            if (ok && s.marked) return s;
        }
    return {};
}

bool here(std::string_view all, u64 at, NestFound* f) {
    const std::string_view b = all.substr(static_cast<size_t>(at));
    const Shape s = shape_of(b);
    if (!s.page) return false;
    f->size = b.size();
    f->what = "pages of " + std::to_string(s.page) + ", blocks of " + std::to_string(s.block);
    return true;
}

bool open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string* why) {
    const Shape s = shape_of(b);
    if (!s.page) return *why = "damaged", false;
    PackedBytes r{b};
    const u64 lookup = std::max<u64>(1, u64{s.block} / s.page * 2 / s.page);
    struct File {
        std::string name;
        u32 size = 0;
        std::map<u32, u64> pages;  // (by their order in it)
    };
    const auto files = std::make_shared<std::map<u32, File>>();
    for (u64 at = 0; at + s.page <= b.size(); at += s.page) {
        if (at % s.block / s.page < lookup) continue;
        const u32 id = r.u16_at(at), span = r.u16_at(at + 2), flags = static_cast<u32>(r.at(at + 4, 1));
        if (id == 0xFFFF || !(id & 0x7FFF) || (flags & 0x83) != 0x80) continue;  // (free, never finished, or deleted)
        File& f = (*files)[id & 0x7FFF];
        if (!(id & 0x8000)) {
            f.pages[span] = at + 5;
        } else if (!span && flags & 0x40) {
            f.size = r.u32_at(at + 8);
            f.name = std::string(str_trim_left(nest_plain(r.cut(at + 13, 32), 32), "/"));
        }
    }
    for (const auto& [id, f] : *files) {
        if (f.name.empty() || !std::ranges::all_of(str_split(f.name, '/'), nest_name_ok)) continue;
        ArchiveEntry e;
        e.path = f.name, e.size = f.size == ~0u ? 0 : f.size, e.at = id;
        out->entries.push_back(std::move(e));
    }
    out->take = [files, b, held = std::move(held), room = u64{s.page} - 5](const ArchiveEntry& e, std::string* bytes, std::string* no) {
        const File& f = files->at(static_cast<u32>(e.at));
        for (u32 n = 0; bytes->size() < e.size; ++n) {
            const auto it = f.pages.find(n);
            if (it == f.pages.end()) return *no = "damaged: a page of it is not there", false;
            *bytes += b.substr(static_cast<size_t>(it->second), static_cast<size_t>(std::min<u64>(room, e.size - bytes->size())));
        }
        return true;
    };
    return true;
}

}  // namespace

const NestKind kNestSpiffs = {"SPIFFS", NestKind::kFilesystem, ".spiffs", {}, 0, here, open, "spiffs"};

}  // namespace blit
