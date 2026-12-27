// An ESP32's partition table and NVS (espparts.hpp): partitions.csv as
// gen_esp32part.py reads it (offsets left out worked out, K and M), its
// problems; the binary table; and an NVS partition built here byte by byte
// in nvs_flash's layout (pages, the entry bitmap, namespaces, numbers,
// strings and a blob in chunks), read back.
#include <cstdio>
#include <cstring>
#include <string>

#include "espparts.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string parts_text(const std::vector<EspPart>& ps) {
    std::string out;
    char b[160];
    for (const EspPart& p : ps) {
        std::snprintf(b, sizeof b, "%s %s/%s 0x%x+0x%x%s%s", p.name.c_str(), p.type.c_str(), p.subtype.c_str(), p.offset, p.size, p.encrypted ? " enc" : "", p.problem.empty() ? "" : (" !" + p.problem).c_str());
        out += std::string(out.empty() ? "" : " | ") + b;
    }
    return out;
}

static void put32(std::string& s, size_t at, unsigned v) {
    for (int k = 0; k < 4; ++k) s[at + static_cast<size_t>(k)] = static_cast<char>((v >> (8 * k)) & 0xFF);
}

// An entry at slot i of the page at `page`, written (its bitmap's two bits 10).
static void entry(std::string& img, size_t page, size_t i, int ns, int type, int span, int chunk, const char* key, const std::string& data8) {
    const size_t e = page + 64 + i * 32;
    img[e] = static_cast<char>(ns), img[e + 1] = static_cast<char>(type), img[e + 2] = static_cast<char>(span), img[e + 3] = static_cast<char>(chunk);
    std::memset(&img[e + 8], 0, 16);
    std::memcpy(&img[e + 8], key, std::strlen(key));
    std::memcpy(&img[e + 24], data8.data(), 8);
    for (int k = 0; k < span; ++k) {
        const size_t s = i + static_cast<size_t>(k);
        unsigned char& byte = reinterpret_cast<unsigned char&>(img[page + 32 + s / 4]);
        byte = static_cast<unsigned char>((byte & ~(3u << ((s % 4) * 2))) | (2u << ((s % 4) * 2)));
    }
}

int main() {
    std::vector<std::string> errors;
    const char* csv =
        "# Name,   Type, SubType, Offset,  Size, Flags\n"
        "nvs,      data, nvs,     ,        0x6000,\n"
        "otadata,  data, ota,     ,        0x2000,\n"
        "phy_init, data, phy,     ,        0x1000,\n"
        "factory,  app,  factory, ,        1M,\n"
        "ota_0,    app,  ota_0,   ,        0xE0000,\n"
        "storage,  data, spiffs,  0x200000, 0x300000, encrypted\n"
        "bad,      data, nvs,     0x1F8000, 32K\n"
        "oops,     apps, factory, , 1M\n";
    std::vector<EspPart> ps = esp_parts_csv(csv, 4 * 1024 * 1024, &errors);
    check("the CSV: offsets worked out, apps on 64 KB, problems", parts_text(ps),
          "nvs data/nvs 0x9000+0x6000 | otadata data/ota 0xf000+0x2000 | phy_init data/phy 0x11000+0x1000 | factory app/factory 0x20000+0x100000 | ota_0 app/ota_0 0x120000+0xe0000 | "
          "storage data/spiffs 0x200000+0x300000 enc !runs past the end of the 4 MB flash | bad data/nvs 0x1f8000+0x8000 !overlaps ota_0");
    check("what was not read", errors.empty() ? "" : errors[0], "line 9: type apps is not app, data or a number");
    std::string md = esp_parts_markdown("partitions.csv", ps, 4 * 1024 * 1024, errors);
    check("the page's first line", md.substr(md.find('\n') + 2, md.find('\n', md.find('\n') + 2) - md.find('\n') - 2),
          "7 partitions, 4.94 MB of a 4 MB flash, 2 with problems.");
    check("the flash's size from sdkconfig", std::to_string(esp_flash_size("CONFIG_X=y\nCONFIG_ESPTOOLPY_FLASHSIZE=\"8MB\"\n")), "8388608");
    check("the built-in single app table", parts_text(esp_parts_csv(esp_parts_builtin("single"), 0, &errors)), "nvs data/nvs 0x9000+0x6000 | phy_init data/phy 0xf000+0x1000 | factory app/factory 0x10000+0x100000");

    std::string bin(0xC00, '\xFF');
    auto row = [&](size_t i, int type, int sub, unsigned off, unsigned size, const char* name, unsigned flags) {
        const size_t at = i * 32;
        bin[at] = '\xAA', bin[at + 1] = '\x50', bin[at + 2] = static_cast<char>(type), bin[at + 3] = static_cast<char>(sub);
        put32(bin, at + 4, off), put32(bin, at + 8, size);
        std::memset(&bin[at + 12], 0, 16);
        std::memcpy(&bin[at + 12], name, std::strlen(name));
        put32(bin, at + 28, flags);
    };
    row(0, 1, 2, 0x9000, 0x6000, "nvs", 0);
    row(1, 0, 0x10, 0x10000, 0x100000, "ota_0", 1);
    bin[64] = '\xEB', bin[65] = '\xEB';  // (the MD5 row: the end)
    check("the binary table", parts_text(esp_parts_bin(bin)), "nvs data/nvs 0x9000+0x6000 | ota_0 app/ota_0 0x10000+0x100000 enc");

    // NVS: two pages, the first full and the second active, the third empty.
    std::string img(3 * 4096, '\xFF');
    put32(img, 0, 0xFFFFFFFC), put32(img, 4096, 0xFFFFFFFE);
    entry(img, 0, 0, 0, 0x01, 1, 0xFF, "wifi", std::string("\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8));
    entry(img, 0, 1, 0, 0x01, 1, 0xFF, "app", std::string("\x02\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8));
    entry(img, 0, 2, 1, 0x21, 2, 0xFF, "ssid", std::string("\x07\x00\xFF\xFF\x00\x00\x00\x00", 8));
    std::memcpy(&img[64 + 3 * 32], "lab-net", 7);
    img[64 + 3 * 32 + 7] = '\0';
    entry(img, 0, 4, 2, 0x14, 1, 0xFF, "offset", std::string("\xFE\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8));
    entry(img, 0, 5, 2, 0x04, 1, 0xFF, "boots", std::string("\x2A\x00\x00\x00\xFF\xFF\xFF\xFF", 8));
    // (an erased one: its bits 00)
    img[32 + 1] = static_cast<char>(static_cast<unsigned char>(img[32 + 1]) & ~0x03);  // (slot 4 erased)
    entry(img, 4096, 0, 2, 0x42, 2, 0, "cal", std::string("\x03\x00\xFF\xFF\x00\x00\x00\x00", 8));
    std::memcpy(&img[4096 + 64 + 32], "\x01\x02\x03", 3);
    entry(img, 4096, 2, 2, 0x42, 2, 1, "cal", std::string("\x02\x00\xFF\xFF\x00\x00\x00\x00", 8));
    std::memcpy(&img[4096 + 64 + 3 * 32], "\x04\x05", 2);
    entry(img, 4096, 4, 2, 0x48, 1, 0xFF, "cal", std::string("\x05\x00\x00\x00\x02\x00\xFF\xFF", 8));
    const NvsImage nvs = nvs_read(img);
    std::string got;
    for (const NvsEntry& e : nvs.entries) got += (got.empty() ? "" : " | ") + e.ns + "." + e.key + " " + e.type + " " + e.value;
    check("the keys: a string, a number, a blob in two chunks (the erased one left out)", got, "wifi.ssid str lab-net | app.boots u32 42 | app.cal blob 0102030405");
    // (Its index overwritten to name chunks past 255: what is there is shown, and the read ends.)
    std::string worn = img;
    worn[4096 + 64 + 4 * 32 + 24 + 4] = '\xFF', worn[4096 + 64 + 4 * 32 + 24 + 5] = 1;
    for (const NvsEntry& e : nvs_read(worn).entries)
        if (e.key == "cal") check("a blob's index past 255", e.value, "0405");
    // (A title is a file's name: no Markdown of its own.)
    check("the keys' page: its title as it is", nvs_markdown("NVS of my_board_v2", nvs).starts_with("# NVS of my\\_board\\_v2\n") ? "yes" : "no", "yes");
    check("the partitions' page too", esp_parts_markdown("The partitions of default_16MB.csv", {}, 0, {}).starts_with("# The partitions of default\\_16MB.csv\n") ? "yes" : "no", "yes");
    check("the pages", std::to_string(nvs.pages) + " " + std::to_string(nvs.active) + " " + std::to_string(nvs.full) + " " + std::to_string(nvs.empty) + " " +
                           std::to_string(nvs.erased_entries), "3 1 1 1 1");
    check("not NVS", nvs_read(std::string(4096, '\x00')).problem, "no NVS pages in it (the wrong offset, or not an NVS partition)");
    check("a partition's file: its name", esp_part_file("nvs_key-1.v2"), "nvs_key-1.v2");
    check("(one that is a path: in its folder all the same)", esp_part_file("../../x/a b") + " " + esp_part_file("..") + " " + esp_part_file(""), "_._.._x_a_b _. partition");
    if (!failed) std::printf("espparts: all passed\n");
    return failed ? 1 : 0;
}
