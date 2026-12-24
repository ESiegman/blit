// What boot loaders start, and programs, found inside other files
// (nest.hpp): U-Boot's older images, MCUboot's, an ESP32's, and ELF files.
#include <zlib.h>

#include <algorithm>

#include "nest.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

// ---------------------------------------------------------------- U-Boot's (uImage)

constexpr const char* kUbootTypes[] = {"image", "standalone program", "kernel", "ramdisk", "several files", "firmware", "script", "filesystem", "device tree"};

bool uimage_here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at)), false};
    if (!r.has(0, 64)) return false;
    std::string h(r.cut(0, 64));
    std::fill_n(h.begin() + 4, 4, '\0');
    if (static_cast<u32>(crc32_z(0, reinterpret_cast<const Bytef*>(h.data()), 64)) != r.u32_at(4)) return false;
    const u64 size = r.u32_at(12);
    const u32 type = static_cast<u32>(r.at(30, 1));
    f->size = 64 + size;
    f->name = nest_plain(r.cut(32, 32), 32);
    f->what = std::string(type < std::size(kUbootTypes) ? kUbootTypes[type] : "image") + (f->size > r.b.size() ? ", cut short" : "");
    return true;
}

bool uimage_open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string*) {
    PackedBytes r{b, false};
    const u32 type = static_cast<u32>(r.at(30, 1));
    const auto put = [&](std::string name, u64 at, u64 size) {
        ArchiveEntry e;
        const Packing* const p = at < b.size() ? packing_of(b.substr(static_cast<size_t>(at))) : nullptr;
        e.path = std::move(name) + (p ? p->ending : ".bin"), e.at = at, e.size = e.packed = at < b.size() ? std::min<u64>(size, b.size() - at) : 0;
        out->entries.push_back(std::move(e));
    };
    if (type == 4) {  // (the sizes of each, then a zero, then each to a whole word)
        std::vector<u64> sizes;
        u64 p = 64;
        for (; sizes.size() < 64 && r.u32_at(p); p += 4) sizes.push_back(r.u32_at(p));
        p += 4;
        for (size_t i = 0; i < sizes.size() && r.ok; ++i) put("file" + std::to_string(i + 1), p, sizes[i]), p += (sizes[i] + 3) / 4 * 4;
    } else {
        put(type == 2 ? "kernel" : type == 3 ? "ramdisk" : "payload", 64, b.size());
    }
    out->take = nest_slices(b, std::move(held));
    return true;
}

// ---------------------------------------------------------------- MCUboot's

bool mcuboot_here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    const u64 head = r.u16_at(8), kept = r.u16_at(10), size = r.u32_at(12);
    if (!r.ok || head < 32 || r.u32_at(28)) return false;
    u64 end = head + size;
    for (const u32 magic : {0x6908u, 0x6907u}) {
        if (magic == 0x6908 && !kept) continue;
        if (r.u16_at(end) != magic) return false;
        end += r.u16_at(end + 2);
    }
    if (!r.ok || end > r.b.size()) return false;
    f->size = end;
    f->what = "version " + std::to_string(r.at(20, 1)) + "." + std::to_string(r.at(21, 1)) + "." + std::to_string(r.u16_at(22)) + (r.u32_at(24) ? "+" + std::to_string(r.u32_at(24)) : "") + (r.u32_at(16) & 0xC ? ", encrypted" : "");
    return true;
}

bool mcuboot_open(std::string_view b, std::shared_ptr<const void> held, const std::string&, Archive* out, std::string* why) {
    PackedBytes r{b};
    ArchiveEntry e;
    e.path = "firmware.bin", e.at = r.u16_at(8), e.size = e.packed = r.u32_at(12);
    if (!r.has(e.at, e.size)) return *why = "cut short", false;
    out->entries.push_back(std::move(e));
    out->take = nest_slices(b, std::move(held));
    return true;
}

// ---------------------------------------------------------------- an ESP32's

bool esp_here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    const u32 segments = static_cast<u32>(r.at(1, 1)), hashed = static_cast<u32>(r.at(23, 1));
    if (!r.ok || !segments || segments > 16 || r.at(2, 1) > 5 || hashed > 1) return false;
    u8 sum = 0xEF;
    u64 p = 24;
    for (u32 i = 0; i < segments; ++i) {
        const u64 size = r.u32_at(p + 4);
        if (!r.ok || size > 16u << 20 || size % 4 || !r.has(p + 8, size)) return false;
        p += 8 + size;
    }
    const u64 last = p / 16 * 16 + 15;  // (the checksum ends a line of 16)
    if (!r.has(last, 1)) return false;
    p = 24;
    for (u32 i = 0; i < segments; ++i) {
        const u64 size = r.u32_at(p + 4);
        for (const char c : r.cut(p + 8, size)) sum ^= static_cast<u8>(c);
        p += 8 + size;
    }
    if (sum != r.at(last, 1)) return false;
    f->size = last + 1 + (hashed && r.has(last + 1, 32) ? 32 : 0);
    f->what = std::to_string(segments) + (segments == 1 ? " segment" : " segments");
    if (r.u32_at(32) == 0xABCD5432) {  // (esp_app_desc_t, first in the first segment)
        const std::string project = nest_plain(r.cut(80, 32), 32), version = nest_plain(r.cut(48, 32), 32);
        if (!project.empty()) f->what = project + (version.empty() ? "" : " " + version) + ", " + f->what;
    }
    return true;
}

// ---------------------------------------------------------------- ELF

bool elf_here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    const u64 cls = r.at(4, 1), order = r.at(5, 1);
    if (!r.ok || (cls != 1 && cls != 2) || (order != 1 && order != 2) || r.at(6, 1) != 1) return false;
    r.little = order == 1;
    const bool wide = cls == 2;
    const u32 type = r.u16_at(16);
    const u64 phoff = wide ? r.at(32, 8) : r.at(28, 4), shoff = wide ? r.at(40, 8) : r.at(32, 4);
    const u64 h = wide ? 52 : 40;
    const u32 head = r.u16_at(h), phsize = r.u16_at(h + 2), phnum = r.u16_at(h + 4), shsize = r.u16_at(h + 6), shnum = r.u16_at(h + 8);
    if (!r.ok || head != (wide ? 64 : 52) || !type || type > 4 || (phnum && phsize != (wide ? 56 : 32)) || (shnum && shsize != (wide ? 64 : 40))) return false;
    u64 end = head;
    if (shnum && shoff < r.b.size()) end = std::max(end, shoff + u64{shnum} * shsize);
    for (u32 i = 0; i < phnum; ++i) {
        const u64 p = phoff + u64{i} * phsize, from = wide ? r.at(p + 8, 8) : r.at(p + 4, 4), size = wide ? r.at(p + 32, 8) : r.at(p + 16, 4);
        if (!r.ok || from > r.b.size() || size > r.b.size() - from) return false;
        end = std::max(end, from + size);
    }
    if (end > r.b.size()) return false;
    static constexpr const char* kTypes[] = {"", "object", "program", "program or shared library", "core"};
    f->size = end, f->what = kTypes[type];
    return true;
}

}  // namespace

const NestKind kNestUimage = {"U-Boot image", NestKind::kImage, ".uimage", {"\x27\x05\x19\x56"sv}, 0, uimage_here, uimage_open, ""};
const NestKind kNestMcuboot = {"MCUboot image", NestKind::kImage, ".signed.bin", {"\x3D\xB8\xF3\x96"sv}, 0, mcuboot_here, mcuboot_open, ""};
const NestKind kNestEsp = {"ESP image", NestKind::kImage, ".bin", {"\xE9"sv}, 0, esp_here, nullptr, ""};
const NestKind kNestElf = {"ELF", NestKind::kProgram, ".elf", {"\x7F"
                                                              "ELF"sv},
                           0, elf_here, nullptr, ""};

}  // namespace blit
