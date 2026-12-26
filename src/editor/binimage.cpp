// Firmware images (Intel HEX, S-records, UF2, an ESP32's app image, a raw
// .bin: fwimage.hpp) and linker maps (sizemap.hpp) as the binary
// inspector's model (binfile.hpp).
#include <algorithm>

#include "binfile.hpp"
#include "fwimage.hpp"
#include "sizemap.hpp"

namespace blit {

namespace {

void image_into(FwImage img, BinFile* f) {
    auto kept = std::make_shared<const FwImage>(std::move(img));
    f->format = kept->format;
    f->kind = "firmware image", f->ranges = true;
    f->facts = kept->facts;
    f->entry = kept->entry, f->has_entry = kept->has_entry;
    for (size_t i = 0; i < kept->ranges.size(); ++i) {
        const FwRange& r = kept->ranges[i];
        BinSection s;
        s.name = r.from.empty() ? "range " + std::to_string(i + 1) : r.from;
        s.type = "bytes";
        s.addr = r.addr, s.size = r.bytes.size();
        s.loaded = true;
        s.bytes = r.bytes;
        f->sections.push_back(std::move(s));
    }
    f->held = kept;
}

}  // namespace

bool image_is(std::string_view name, std::string_view head) {
    const std::string kind = fw_kind(name, head);
    return !kind.empty() && kind != "elf";
}

bool image_read(const BinInput& in, BinFile* f, std::string* why) {
    FwImage img;
    if (!fw_read(*in.bytes, fw_kind(in.name, std::string_view(*in.bytes).substr(0, 64)), &img, why)) return false;
    image_into(std::move(img), f);
    return true;
}

std::shared_ptr<const BinFile> bin_of_image(FwImage img) {
    auto f = std::make_shared<BinFile>();
    image_into(std::move(img), f.get());
    for (BinSection& s : f->sections) s.entropy = bin_entropy(s.bytes), s.heat = bin_heat(s.bytes, std::clamp<size_t>(s.bytes.size() / 1024, 1, 256));
    return f;
}

FwImage bin_image(const BinFile& f) {
    FwImage img;
    std::string why;
    if (f.elf) {
        fw_read(*f.bytes, "elf", &img, &why);
        return img;
    }
    img.format = f.format;
    std::vector<const BinSection*> in;
    for (const BinSection& s : f.sections)
        if (s.loaded && !s.bytes.empty()) in.push_back(&s);
    std::ranges::stable_sort(in, {}, &BinSection::addr);
    for (const BinSection* s : in) {
        // (An image's ranges stay as they are, with the names it has for them.)
        if (!f.ranges && !img.ranges.empty() && img.ranges.back().addr + img.ranges.back().bytes.size() == s->addr) img.ranges.back().bytes += s->bytes;
        else img.ranges.push_back({s->addr, std::string(s->bytes), f.ranges && !s->name.starts_with("range ") ? s->name : std::string()});
    }
    return img;
}

std::vector<BinPiece> bin_pieces(const BinFile& f) {
    const bool written = f.format == "Intel HEX" || f.format == "S-record" || f.format == "UF2";
    if (f.bytes && !written) return {{"", 0, *f.bytes}};
    std::vector<BinPiece> out;
    for (const BinSection& s : f.sections)
        if (!s.bytes.empty()) out.push_back({s.name, s.addr, s.bytes});
    return out;
}

bool map_is(std::string_view name, std::string_view head) {
    if (!name.ends_with(".map")) return false;
    const std::string_view line = head.substr(head.find_first_not_of(" \r\n") == std::string_view::npos ? head.size() : head.find_first_not_of(" \r\n"));
    if (line.starts_with("VMA ") && line.find("LMA") != std::string_view::npos) return true;
    if (line.starts_with("# Path: ") && line.find("\n# Arch: ") != std::string_view::npos) return true;  // (a Mach-O linker's)
    return std::ranges::any_of(std::initializer_list<std::string_view>{"Archive member included", "Discarded input sections", "Memory Configuration", "Linker script and memory map", "Merging program properties"},
                               [&](std::string_view s) { return head.find(s) != std::string_view::npos; });
}

bool map_read(const BinInput& in, BinFile* f, std::string* why) {
    auto t = std::make_shared<SizeTree>();
    if (!size_from_map(*in.bytes, nullptr, t.get(), why)) return false;
    size_sort(t.get(), false, false);
    f->format = t->from;
    f->kind = "linker map";
    f->tree = std::move(t);
    return true;
}

}  // namespace blit
