// Partition tables (nest.hpp): ESP-IDF's in an ESP32's flash, and a disk's
// or an SD card's (MBR and GPT). Each names pieces of what it is found in.
#include <zlib.h>

#include <algorithm>

#include "nest.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

std::string partitions_words(size_t n) { return std::to_string(n) + (n == 1 ? " partition" : " partitions"); }

bool esp_here(std::string_view all, u64 at, NestFound* f) {
    if (at % 0x1000) return false;  // (it has a sector of the flash to itself)
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    std::vector<NestRegion> parts;
    std::vector<bool> app;
    u64 p = 0, last = 0;
    for (; p < 0xC00; p += 32) {
        if (r.u16_at(p) != 0x50AA) break;
        const u32 type = static_cast<u32>(r.at(p + 2, 1)), sub = static_cast<u32>(r.at(p + 3, 1));
        NestRegion g;
        g.at = r.u32_at(p + 4), g.size = r.u32_at(p + 8), g.name = nest_plain(r.cut(p + 12, 16), 16);
        if (!r.ok || !g.size || g.at % 0x1000 || g.at < last || g.size > 1u << 30 || g.name.empty()) return false;
        last = g.at + g.size;
        static constexpr struct {
            u32 sub;
            const char* name;
        } kData[] = {{0, "ota"}, {1, "phy"}, {2, "nvs"}, {3, "coredump"}, {4, "nvs_keys"}, {5, "efuse"}, {0x81, "fat"}, {0x82, "spiffs"}, {0x83, "littlefs"}};
        g.what = type == 0 ? "app" : type == 1 ? "data" : "type " + std::to_string(type);
        if (type == 1)
            for (const auto& d : kData)
                if (d.sub == sub) g.what = d.name;
        parts.push_back(std::move(g)), app.push_back(type == 0);
    }
    if (parts.empty() || (r.u16_at(p) != 0xEBEB && r.u16_at(p) != 0xFFFF)) return false;
    // The offsets are the flash's: the file starts where the flash does, or
    // the table is where ESP-IDF puts it (0x8000) in a file that starts
    // later. The one under which the programs are where it says.
    size_t best = 0;
    u64 base = 0;
    for (const i64 shift : {i64{0}, static_cast<i64>(at) - 0x8000}) {
        size_t n = 0;
        for (size_t i = 0; i < parts.size(); ++i)
            if (const i64 t = static_cast<i64>(parts[i].at) + shift; app[i] && t >= 0 && static_cast<u64>(t) < all.size() && all[static_cast<size_t>(t)] == '\xE9') ++n;
        if (n > best) best = n, base = static_cast<u64>(shift);
    }
    for (NestRegion& g : parts)
        if (g.at + base < all.size()) g.at += base, f->regions.push_back(g);
    f->size = std::min<u64>(0xC00, r.b.size());
    f->what = partitions_words(parts.size());
    return true;
}

bool mbr_here(std::string_view all, u64 at, NestFound* f) {
    if (at % 512) return false;
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    u64 end = 0;
    for (u64 p = 446; p < 510; p += 16) {
        const u32 state = static_cast<u32>(r.at(p, 1)), type = static_cast<u32>(r.at(p + 4, 1));
        const u64 from = u64{r.u32_at(p + 8)} * 512, size = u64{r.u32_at(p + 12)} * 512;
        if (!r.ok || (state != 0 && state != 0x80) || type == 0xEE) return false;  // (0xEE: a GPT's, which says better)
        if (!type) {
            if (from || size) return false;
            continue;
        }
        if (!from || !size || from < end || at + from >= all.size()) return false;
        end = from + size;
        static constexpr struct {
            u32 type;
            const char* name;
        } kTypes[] = {{0x01, "fat"}, {0x04, "fat"}, {0x06, "fat"}, {0x0B, "fat"}, {0x0C, "fat"}, {0x0E, "fat"}, {0x82, "Linux swap"}, {0x83, "Linux"}, {0xA2, "FPGA bootloader"}, {0xEF, "EFI"}};
        NestRegion g;
        g.name = "partition " + std::to_string((p - 446) / 16 + 1), g.what = "type " + hex_u64(type, 2);
        for (const auto& t : kTypes)
            if (t.type == type) g.what = t.name;
        g.at = at + from, g.size = size;
        f->regions.push_back(std::move(g));
    }
    if (f->regions.empty()) return false;
    f->size = 512, f->what = "MBR, " + partitions_words(f->regions.size());
    return true;
}

bool gpt_here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at))};
    const u32 head = r.u32_at(12);
    if (!r.ok || head < 92 || head > 512 || !r.has(0, head)) return false;
    std::string h(r.cut(0, head));
    std::fill_n(h.begin() + 16, 4, '\0');
    if (static_cast<u32>(crc32_z(0, reinterpret_cast<const Bytef*>(h.data()), h.size())) != r.u32_at(16) || r.at(24, 8) != 1) return false;  // (the copy at the disk's end says another place)
    const u64 sector = at % 4096 == 0 && at >= 4096 && (at < 512 || all.substr(static_cast<size_t>(at - 4096), 512).ends_with("\x55\xAA")) ? 4096 : 512;
    if (at < sector) return false;
    const u64 disk = at - sector, table = r.at(72, 8), size = r.u32_at(84);
    const u32 count = r.u32_at(80);
    if (count > 1024 || size < 128 || size > 4096 || table > all.size()) return false;
    PackedBytes t{all.substr(static_cast<size_t>(disk))};
    for (u32 i = 0; i < count; ++i) {
        const u64 e = table * sector + i * size;
        const std::string_view type = t.cut(e, 16);
        if (type.empty() || type.find_first_not_of('\0') == std::string_view::npos) continue;
        const u64 from = t.at(e + 32, 8), to = t.at(e + 40, 8);
        if (!t.ok || to < from || to > u64{1} << 48 || disk + from * sector >= all.size()) continue;
        NestRegion g;
        std::string name;
        for (u64 c = e + 56; c < e + 128; c += 2) {
            const u32 u = t.u16_at(c);
            if (!u) break;
            name += u < 0x80 ? static_cast<char>(u) : '?';
        }
        g.name = name.empty() ? "partition " + std::to_string(i + 1) : nest_plain(name);
        g.what = type.starts_with("\x28\x73\x2A\xC1"sv) ? "EFI" : type.starts_with("\xAF\x3D\xC6\x0F"sv) ? "Linux" : "partition";
        g.at = disk + from * sector, g.size = (to - from + 1) * sector;
        f->regions.push_back(std::move(g));
    }
    f->size = sector, f->what = "GPT, " + partitions_words(f->regions.size());
    return true;
}

}  // namespace

const NestKind kNestEspTable = {"ESP-IDF partitions", NestKind::kTable, "", {"\xAA\x50"sv}, 0, esp_here, nullptr, ""};
const NestKind kNestMbr = {"disk partitions", NestKind::kTable, "", {"\x55\xAA"sv}, 510, mbr_here, nullptr, ""};
const NestKind kNestGpt = {"disk partitions", NestKind::kTable, "", {"EFI PART"sv}, 0, gpt_here, nullptr, ""};

}  // namespace blit
