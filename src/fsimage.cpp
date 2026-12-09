// Filesystem images for a board's flash (fsimage.hpp).

#include "fsimage.hpp"

#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

std::string q(std::string_view w) {
    bool plain = !w.empty();
    for (const char c : w)
        plain &= (std::isalnum(static_cast<unsigned char>(c)) || c == '/' || c == '.' || c == '_' || c == '-' || c == ':' || c == '=' || c == '+' || c == ',');
    if (plain) return std::string(w);
    std::string out = "'";
    for (const char c : w) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

std::string hex(u32 v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%x", v);
    return b;
}

}  // namespace

const char* fs_kind_name(FsKind k) {
    switch (k) {
        case FsKind::kLittlefs: return "LittleFS";
        case FsKind::kSpiffs: return "SPIFFS";
        case FsKind::kFat: return "FAT";
        default: return "unknown";
    }
}

FsKind fs_kind_of(std::string_view w) {
    std::string s(w);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s == "littlefs" || s == "lfs") return FsKind::kLittlefs;
    if (s == "spiffs") return FsKind::kSpiffs;
    if (s == "fat" || s == "ffat" || s == "vfat" || s == "fatfs") return FsKind::kFat;
    return FsKind::kUnknown;
}

FsKind fs_image_kind(std::string_view b) {
    for (const size_t block : {size_t{0}, size_t{4096}})
        if (b.size() >= block + 16 && b.substr(block + 8, 8) == "littlefs") return FsKind::kLittlefs;
    auto boot = [&](size_t at) {
        return b.size() >= at + 512 && static_cast<u8>(b[at + 510]) == 0x55 && static_cast<u8>(b[at + 511]) == 0xAA &&
               (b.substr(at + 54, 3) == "FAT" || b.substr(at + 82, 3) == "FAT");
    };
    if (boot(0) || boot(4096)) return FsKind::kFat;
    return FsKind::kUnknown;
}

std::string fs_build_command(const FsBuild& b) {
    const std::string size = std::to_string(b.size);
    switch (b.kind) {
        case FsKind::kLittlefs:
            return "mklittlefs -c " + q(b.dir) + " -s " + size + " -b " + std::to_string(b.block) + " -p " + std::to_string(b.page) + " " + q(b.out);
        case FsKind::kSpiffs:
            // (ESP-IDF's own, else mkspiffs)
            if (!b.idf_path.empty())
                return "python3 " + q(b.idf_path + "/components/spiffs/spiffsgen.py") + " " + size + " " + q(b.dir) + " " + q(b.out) + " --page-size " + std::to_string(b.page) +
                       " --block-size " + std::to_string(b.block);
            return "mkspiffs -c " + q(b.dir) + " -s " + size + " -b " + std::to_string(b.block) + " -p " + std::to_string(b.page) + " " + q(b.out);
        case FsKind::kFat:
            if (!b.idf_path.empty())
                return "python3 " + q(b.idf_path + "/components/fatfs/" + (b.wear_levelling ? "wl_fatfsgen.py" : "fatfsgen.py")) + " " + q(b.dir) + " --partition_size " + size +
                       " --output_file " + q(b.out);
            // (mtools: a FAT image made, then the folder copied in)
            return "rm -f " + q(b.out) + " && mformat -C -i " + q(b.out) + " -T " + std::to_string(b.size / 512) + " -h 1 -s 1 :: && mcopy -s -i " + q(b.out) + " " + q(b.dir) + "/* ::";
        default: return {};
    }
}

std::string fs_unpack_command(FsKind kind, const std::string& image, u32 size, const std::string& dir) {
    const std::string mk = "rm -rf " + q(dir) + " && mkdir -p " + q(dir) + " && ";
    switch (kind) {
        case FsKind::kLittlefs: return mk + "mklittlefs -u " + q(dir) + " -s " + std::to_string(size) + " -b 4096 -p 256 " + q(image);
        case FsKind::kSpiffs: return mk + "mkspiffs -u " + q(dir) + " -s " + std::to_string(size) + " -b 4096 -p 256 " + q(image);
        case FsKind::kFat: return mk + "mcopy -s -n -i " + q(image) + " ::* " + q(dir) + "/";
        default: return {};
    }
}

std::string fs_flash_command(bool esp, const std::string& chip, const std::string& port, u32 offset, const std::string& image) {
    if (esp)
        return "if command -v esptool >/dev/null 2>&1; then E=esptool; else E=esptool.py; fi; \"$E\"" + (chip.empty() ? std::string() : " --chip " + q(chip)) +
               (port.empty() ? std::string() : " -p " + q(port)) + " write_flash " + hex(offset) + " " + q(image);
    return "picotool load -t bin -o " + hex(offset) + " " + q(image) + " && picotool reboot";
}

u32 fs_size_of(std::string_view s) {
    std::string t(s);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t.empty()) return 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(t.c_str(), &end, 0);
    if (end == t.c_str()) return 0;
    const std::string unit(end);
    if (unit.empty()) return static_cast<u32>(v);
    if (unit == "K" || unit == "k" || unit == "KB") return static_cast<u32>(v * 1024);
    if (unit == "M" || unit == "m" || unit == "MB") return static_cast<u32>(v * 1024 * 1024);
    return 0;
}

}  // namespace blit
