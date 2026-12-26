#include "fwimage.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

#include "elf.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// A line's hex digits from `at` as bytes; false where one is not hex.
bool hexbytes(std::string_view s, std::string* out) {
    out->clear();
    if (s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        const int a = hexval(s[i]), b = hexval(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out->push_back(static_cast<char>(a * 16 + b));
    }
    return true;
}

u32 le32(std::string_view b, size_t at) {
    if (at + 4 > b.size()) return 0;
    return static_cast<u32>(static_cast<u8>(b[at])) | static_cast<u32>(static_cast<u8>(b[at + 1])) << 8 | static_cast<u32>(static_cast<u8>(b[at + 2])) << 16 |
           static_cast<u32>(static_cast<u8>(b[at + 3])) << 24;
}

// Bytes put at an address: kept by address, later ones over earlier ones,
// then those that touch made one range.
struct Filler {
    std::map<u64, std::string> parts;
    void put(u64 addr, std::string_view b, const std::string& = {}) {
        if (!b.empty()) parts[addr] = std::string(b);  // (one at the same address again: the later)
    }
    std::vector<FwRange> ranges() const {
        std::vector<FwRange> out;
        for (const auto& [a, b] : parts) {
            if (!out.empty() && out.back().addr + out.back().bytes.size() >= a) {
                FwRange& r = out.back();
                const u64 at = a - r.addr;
                if (at + b.size() > r.bytes.size()) r.bytes.resize(at + b.size());
                r.bytes.replace(at, b.size(), b);
                continue;
            }
            out.push_back({a, b, {}});
        }
        return out;
    }
};

bool read_ihex(std::string_view text, FwImage* img, std::string* why) {
    Filler f;
    u64 base = 0;
    size_t line_no = 0;
    bool ended = false;
    for (size_t at = 0; at < text.size() && !ended;) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        ++line_no;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (l.empty()) continue;
        std::string b;
        if (l[0] != ':' || !hexbytes(l.substr(1), &b) || b.size() < 5) return *why = "line " + std::to_string(line_no) + " is not a record", false;
        u8 sum = 0;
        for (const char c : b) sum = static_cast<u8>(sum + static_cast<u8>(c));
        if (sum != 0) return *why = "line " + std::to_string(line_no) + ": its checksum is wrong", false;
        const size_t n = static_cast<u8>(b[0]);
        if (b.size() != n + 5) return *why = "line " + std::to_string(line_no) + ": its length is not its count's", false;
        const u64 off = static_cast<u64>(static_cast<u8>(b[1])) << 8 | static_cast<u8>(b[2]);
        const u8 type = static_cast<u8>(b[3]);
        const std::string_view data = std::string_view(b).substr(4, n);
        auto be = [&](size_t k) {
            u64 v = 0;
            for (size_t i = 0; i < k && i < data.size(); ++i) v = v << 8 | static_cast<u8>(data[i]);
            return v;
        };
        switch (type) {
        case 0: f.put(base + off, data); break;
        case 1: ended = true; break;
        case 2: base = be(2) << 4; break;
        case 3: img->entry = (be(4) >> 16 << 4) + (be(4) & 0xffff), img->has_entry = true; break;
        case 4: base = be(2) << 16; break;
        case 5: img->entry = be(4), img->has_entry = true; break;
        default: return *why = "line " + std::to_string(line_no) + ": a record of type " + std::to_string(type), false;
        }
    }
    img->format = "Intel HEX";
    img->ranges = f.ranges();
    if (!ended) img->facts.push_back("no end record: cut short?");
    return true;
}

bool read_srec(std::string_view text, FwImage* img, std::string* why) {
    Filler f;
    size_t line_no = 0, data_records = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        ++line_no;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (l.empty()) continue;
        std::string b;
        if (l.size() < 4 || (l[0] != 'S' && l[0] != 's') || l[1] < '0' || l[1] > '9' || !hexbytes(l.substr(2), &b) || b.empty())
            return *why = "line " + std::to_string(line_no) + " is not a record", false;
        const size_t n = static_cast<u8>(b[0]);
        if (b.size() != n + 1) return *why = "line " + std::to_string(line_no) + ": its length is not its count's", false;
        u8 sum = 0;
        for (size_t i = 0; i + 1 < b.size(); ++i) sum = static_cast<u8>(sum + static_cast<u8>(b[i]));
        if (static_cast<u8>(~sum) != static_cast<u8>(b.back())) return *why = "line " + std::to_string(line_no) + ": its checksum is wrong", false;
        const char t = l[1];
        const size_t alen = t == '0' || t == '1' || t == '5' || t == '9' ? 2 : t == '2' || t == '6' || t == '8' ? 3 : 4;
        if (n < alen + 1) return *why = "line " + std::to_string(line_no) + " is too short", false;
        u64 addr = 0;
        for (size_t i = 0; i < alen; ++i) addr = addr << 8 | static_cast<u8>(b[1 + i]);
        const std::string_view data = std::string_view(b).substr(1 + alen, n - alen - 1);
        if (t == '0') {
            std::string h;
            for (const char c : data)
                if (c >= 32 && c < 127) h += c;
            if (!h.empty()) img->facts.push_back("header \"" + h + "\"");
        } else if (t == '1' || t == '2' || t == '3') {
            f.put(addr, data), ++data_records;
        } else if (t == '7' || t == '8' || t == '9') {
            img->entry = addr, img->has_entry = true;
        }
    }
    img->format = "S-record";
    img->ranges = f.ranges();
    img->facts.push_back(std::to_string(data_records) + " data records");
    return true;
}

bool read_uf2(std::string_view b, FwImage* img, std::string* why) {
    if (b.size() % 512) return *why = "its size is not a whole number of 512-byte blocks", false;
    Filler f;
    std::map<u32, size_t> families;
    size_t skipped = 0, blocks = 0;
    u32 count = 0;
    for (size_t at = 0; at < b.size(); at += 512) {
        const size_t k = at / 512;
        if (le32(b, at) != 0x0A324655u || le32(b, at + 4) != 0x9E5D5157u || le32(b, at + 508) != 0x0AB16F30u)
            return *why = "block " + std::to_string(k) + " has not UF2's magic numbers", false;
        const u32 flags = le32(b, at + 8), addr = le32(b, at + 12), size = le32(b, at + 16);
        count = le32(b, at + 24);
        if (size > 476) return *why = "block " + std::to_string(k) + " says " + std::to_string(size) + " bytes (476 at most)", false;
        ++blocks;
        if (flags & 0x2000) ++families[le32(b, at + 28)];
        if (flags & 0x1) {  // (not for main flash)
            ++skipped;
            continue;
        }
        f.put(addr, b.substr(at + 32, size));
    }
    img->format = "UF2";
    img->ranges = f.ranges();
    for (const auto& [id, n] : families) {
        char h[16];
        std::snprintf(h, sizeof h, "0x%08x", id);
        const std::string name = uf2_family(id);
        img->facts.push_back("family " + (name.empty() ? std::string(h) : name + " (" + h + ")"));
    }
    img->facts.push_back(std::to_string(blocks) + " blocks" + (count && count != blocks ? " (they say " + std::to_string(count) + ")" : std::string()));
    if (skipped) img->facts.push_back(std::to_string(skipped) + " not for main flash");
    return true;
}

constexpr const char* kEspModes[] = {"QIO", "QOUT", "DIO", "DOUT"};

// The segments from `at`, each its address, its length and its bytes, named
// by where they run; false where one is past the file's end.
bool esp_segments(std::string_view b, size_t at, const char* (*where)(u32), FwImage* img, std::string* why) {
    const size_t segs = static_cast<u8>(b[1]);
    for (size_t i = 0; i < segs; ++i) {
        const u32 addr = at + 8 <= b.size() ? le32(b, at) : 0, len = at + 8 <= b.size() ? le32(b, at + 4) : 0;
        if (at + 8 > b.size() || len > b.size() - at - 8) return *why = "segment " + std::to_string(i) + " is past the file's end", false;
        img->ranges.push_back({addr, std::string(b.substr(at + 8, len)), where(addr)});
        at += 8 + len;
    }
    std::ranges::sort(img->ranges, {}, &FwRange::addr);
    return true;
}

// An ESP8266's: the same magic byte, its segments straight after the first
// eight bytes (esptool's ESP8266ROMFirmwareImage), its flash sizes its own.
bool read_esp8266(std::string_view b, FwImage* img, std::string* why) {
    static constexpr const char* kSizes[] = {"512 KB", "256 KB", "1 MB", "2 MB", "4 MB", "2 MB", "4 MB", "4 MB", "8 MB", "16 MB"};
    const u8 mode = static_cast<u8>(b[2]), size = static_cast<u8>(b[3]) >> 4;
    img->format = "ESP image";
    img->entry = le32(b, 4), img->has_entry = true;
    img->facts.push_back("ESP8266");
    img->facts.push_back(std::string("flash ") + (mode < std::size(kEspModes) ? kEspModes[mode] : "mode " + std::to_string(mode)) + ", " + (size < std::size(kSizes) ? kSizes[size] : "size ?"));
    img->facts.push_back(std::to_string(static_cast<u8>(b[1])) + " segments");
    const bool read = esp_segments(b, 8, [](u32 a) {
        return a >= 0x40100000 && a < 0x40110000 ? "IRAM" : a >= 0x40200000 && a < 0x40300000 ? "IROM" : a >= 0x3FFE8000 && a < 0x40000000 ? "DRAM" : "";
    }, img, why);
    // (An ESP32's cut short can be read so too, but not to where an ESP8266 has memory.)
    return read && std::ranges::none_of(img->ranges, [](const FwRange& r) { return r.from.empty(); });
}

bool read_esp32(std::string_view b, FwImage* img, std::string* why) {
    if (b.size() < 24) return *why = "an ESP image cut short", false;
    const size_t segs = static_cast<u8>(b[1]);
    static constexpr const char* kSizes[] = {"1 MB", "2 MB", "4 MB", "8 MB", "16 MB", "32 MB", "64 MB", "128 MB"};
    const u8 mode = static_cast<u8>(b[2]), sf = static_cast<u8>(b[3]);
    const u32 chip = static_cast<u32>(static_cast<u8>(b[12])) | static_cast<u32>(static_cast<u8>(b[13])) << 8;
    struct Chip {
        u32 id;
        const char* name;
    };
    static constexpr Chip kChips[] = {{0, "ESP32"}, {2, "ESP32-S2"}, {5, "ESP32-C3"}, {9, "ESP32-S3"}, {12, "ESP32-C2"}, {13, "ESP32-C6"}, {16, "ESP32-H2"}, {18, "ESP32-P4"}};
    std::string chip_name = "chip id " + std::to_string(chip);
    for (const Chip& c : kChips)
        if (c.id == chip) chip_name = c.name;
    img->format = "ESP image";
    img->entry = le32(b, 4), img->has_entry = true;
    img->facts.push_back(chip_name);
    img->facts.push_back(std::string("flash ") + (mode < std::size(kEspModes) ? kEspModes[mode] : "mode " + std::to_string(mode)) + ", " + ((sf >> 4) < 8 ? kSizes[sf >> 4] : "size ?"));
    img->facts.push_back(std::to_string(segs) + " segments");
    // (Where each runs, by its load address: ESP32-S3's map, roughly the same for the others.)
    return esp_segments(b, 24, [](u32 addr) {
        return addr >= 0x3C000000 && addr < 0x3E000000 ? "DROM" : addr >= 0x42000000 && addr < 0x44000000 ? "IROM"
               : addr >= 0x40370000 && addr < 0x403E0000 ? "IRAM" : addr >= 0x3FC88000 && addr < 0x3FD00000 ? "DRAM"
               : addr >= 0x50000000 && addr < 0x50002000 ? "RTC" : addr >= 0x3F400000 && addr < 0x3F800000 ? "DROM"
               : addr >= 0x400D0000 && addr < 0x40400000 ? "IROM" : addr >= 0x40080000 && addr < 0x400A0000 ? "IRAM"
               : addr >= 0x3FFB0000 && addr < 0x40000000 ? "DRAM" : "";
    }, img, why);
}

// An ESP32's of any kind, whose header has 16 bytes more; else an ESP8266's.
bool read_esp(std::string_view b, FwImage* img, std::string* why) {
    if (b.size() < 8 || static_cast<u8>(b[0]) != 0xE9) return *why = "not an ESP image (its magic byte is not 0xE9)", false;
    if (read_esp32(b, img, why)) return true;
    FwImage old;
    std::string not_that;
    if (!read_esp8266(b, &old, &not_that)) return false;
    *img = std::move(old);
    why->clear();
    return true;
}

}  // namespace

u64 FwImage::total() const {
    u64 n = 0;
    for (const FwRange& r : ranges) n += r.bytes.size();
    return n;
}

std::string uf2_family(u32 id) {
    switch (id) {
    case 0xe48bff56: return "RP2040";
    case 0xe48bff57: return "absolute";
    case 0xe48bff58: return "data";
    case 0xe48bff59: return "RP2350 Arm secure";
    case 0xe48bff5a: return "RP2350 RISC-V";
    case 0xe48bff5b: return "RP2350 Arm non-secure";
    case 0x68ed2b88: return "SAMD21";
    case 0x55114460: return "SAMD51";
    case 0xada52840: return "nRF52840";
    case 0x57755a57: return "STM32F4";
    case 0xbfdd4eee: return "ESP32-S2";
    case 0xc47e5767: return "ESP32-S3";
    case 0xd42ba06c: return "ESP32-C3";
    default: return {};
    }
}

std::string fw_kind(std::string_view name, std::string_view head) {
    const std::string n = str_lower(name);
    const size_t dot = n.rfind('.');
    const std::string ext = dot == std::string::npos ? std::string() : n.substr(dot);
    if (is_elf(head)) return "elf";
    if (ext == ".uf2") return "uf2";
    if (ext == ".hex" || ext == ".ihex" || ext == ".ihx") return !head.empty() && head[0] == ':' ? "ihex" : std::string();
    if (ext == ".srec" || ext == ".s19" || ext == ".s28" || ext == ".s37" || ext == ".mot" || ext == ".sx") return !head.empty() && (head[0] == 'S' || head[0] == 's') ? "srec" : std::string();
    if (ext == ".bin") return !head.empty() && static_cast<u8>(head[0]) == 0xE9 && head.size() >= 2 && static_cast<u8>(head[1]) > 0 && static_cast<u8>(head[1]) <= 16 ? "esp" : "bin";
    if (ext == ".elf" || ext == ".axf" || ext == ".out") return is_elf(head) ? "elf" : std::string();
    return {};
}

namespace {

// An Arm ELF's build attributes (.ARM.attributes, the "aeabi" vendor's,
// as Arm's ABI addenda lay them out).
struct ArmBuild {
    bool any = false;
    std::string cpu;
    u64 arch = ~0ull, profile = 0, thumb = 0, fp = 0, vfp_args = 0;
};
ArmBuild arm_build(const Elf& e) {
    ArmBuild out;
    const std::string_view a = e.machine() == 40 ? e.data(".ARM.attributes") : std::string_view();
    if (a.size() < 6 || a[0] != 'A') return out;
    auto u32_at = [&](size_t at) {
        u32 v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<u32>(static_cast<u8>(a[at + (e.little() ? i : 3 - i)])) << (8 * i);
        return v;
    };
    for (size_t sub = 1; sub + 4 <= a.size();) {
        const u32 len = u32_at(sub);
        if (len < 4 || sub + len > a.size()) break;
        const std::string_view body = a.substr(sub + 4, len - 4);
        sub += len;
        const size_t nul = body.find('\0');
        if (nul == std::string_view::npos || body.substr(0, nul) != "aeabi") continue;
        for (size_t at = nul + 1; at + 5 <= body.size();) {  // (each: a tag, its size, its attributes)
            const u8 tag = static_cast<u8>(body[at]);
            u32 n = 0;
            for (int i = 0; i < 4; ++i) n |= static_cast<u32>(static_cast<u8>(body[at + 1 + (e.little() ? i : 3 - i)])) << (8 * i);
            if (n < 5 || at + n > body.size()) break;
            if (tag == 1) {  // (Tag_File: the whole file's)
                const std::string_view t = body.substr(at + 5, n - 5);
                size_t i = 0;
                auto uleb = [&] {
                    u64 v = 0;
                    for (int shift = 0; i < t.size() && shift < 64; shift += 7) {
                        const u8 b = static_cast<u8>(t[i++]);
                        v |= static_cast<u64>(b & 0x7f) << shift;
                        if (!(b & 0x80)) break;
                    }
                    return v;
                };
                auto ntbs = [&] {
                    const size_t z = t.find('\0', i);
                    const std::string_view v = t.substr(i, (z == std::string_view::npos ? t.size() : z) - i);
                    i = z == std::string_view::npos ? t.size() : z + 1;
                    return v;
                };
                while (i < t.size()) {
                    const u64 k = uleb();
                    out.any = true;
                    if (k == 4 || k == 5 || k == 65 || k == 67) {  // (strings: the CPU's raw and own names, and others)
                        const std::string_view v = ntbs();
                        if (k == 5 || (k == 4 && out.cpu.empty())) out.cpu = std::string(v);
                    } else if (k == 32) {  // (Tag_compatibility: a flag, then a string)
                        uleb(), ntbs();
                    } else if (k > 32 && (k & 1)) {  // (unknown odd tags past 32: strings)
                        ntbs();
                    } else {
                        const u64 v = uleb();
                        if (k == 6) out.arch = v;
                        else if (k == 7) out.profile = v;
                        else if (k == 9) out.thumb = v;
                        else if (k == 10) out.fp = v;
                        else if (k == 28) out.vfp_args = v;
                    }
                }
            }
            at += n;
        }
    }
    return out;
}

}  // namespace

bool arm_m_profile(const Elf& e) { return arm_build(e).profile == 'M'; }

// Its CPU, its instruction set and how floats are passed, in words
// ("Cortex-M7, Thumb-2, hard-float (FPv5-D16)"); "" for none.
std::string arm_attributes(const Elf& e) {
    const auto [any, cpu, arch, profile, thumb, fp, vfp_args] = arm_build(e);
    if (!any) return {};
    static constexpr const char* kArch[] = {"Armv4 (before)", "Armv4", "Armv4T", "Armv5T", "Armv5TE", "Armv5TEJ", "Armv6", "Armv6KZ", "Armv6T2", "Armv6K", "Armv7",
                                            "Armv6-M", "Armv6S-M", "Armv7E-M", "Armv8-A", "Armv8-R", "Armv8-M baseline", "Armv8-M mainline", "Armv8.1-A", "Armv8.2-A",
                                            "Armv8.3-A", "Armv8.1-M mainline", "Armv9-A"};
    static constexpr const char* kFp[] = {"", "VFPv1", "VFPv2", "VFPv3", "VFPv3-D16", "VFPv4", "VFPv4-D16", "FP-ARMv8", "FPv5-D16"};
    std::string words;
    if (!cpu.empty() && cpu[0] >= '0' && cpu[0] <= '9') {  // (an architecture's name, -march's: "7E-M")
        words = "Armv" + cpu;
    } else if (!cpu.empty()) {  // (-mcpu's: "cortex-m7" as Arm writes it)
        bool start = true;
        for (const char c : cpu) {
            words += start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            start = c == '-';
        }
        if (words.starts_with("Cortex-")) words[7] = static_cast<char>(std::toupper(static_cast<unsigned char>(words[7])));
    } else if (arch < std::size(kArch)) {
        words = kArch[arch];
    }
    if (thumb == 1) words += std::string(words.empty() ? "" : ", ") + "Thumb";
    else if (thumb >= 2) words += std::string(words.empty() ? "" : ", ") + "Thumb-2";
    const std::string unit = fp < std::size(kFp) ? kFp[fp] : "FP " + std::to_string(fp);
    words += std::string(words.empty() ? "" : ", ") + (vfp_args == 1 ? "hard-float" : fp ? "softfp" : "soft-float");
    if (fp) words += " (" + unit + ")";
    return words;
}

bool fw_read(std::string bytes, const std::string& kind, FwImage* out, std::string* why) {
    *out = {};
    if (kind == "ihex") return read_ihex(bytes, out, why);
    if (kind == "srec") return read_srec(bytes, out, why);
    if (kind == "uf2") return read_uf2(bytes, out, why);
    if (kind == "esp") return read_esp(bytes, out, why);
    if (kind == "bin") {
        out->format = "binary";
        out->facts.push_back("a raw binary says nothing of where it goes: shown at 0");
        if (!bytes.empty()) out->ranges.push_back({0, std::move(bytes), {}});
        return true;
    }
    if (kind == "elf") {
        auto e = Elf::read(std::move(bytes), why);
        if (!e) return false;
        out->format = "ELF";
        out->entry = e->entry(), out->has_entry = true;
        out->facts.push_back(std::string(e->wide() ? "64-bit" : "32-bit") + ", " + e->machine_name() + ", " + (e->little() ? "little-endian" : "big-endian"));
        if (const std::string arm = arm_attributes(*e); !arm.empty()) out->facts.push_back(arm);
        if (const std::string id = e->build_id(); !id.empty()) out->facts.push_back("build id " + id);
        // (What it loads: its PT_LOAD segments' bytes in the file, at their physical addresses, as a flasher writes them.)
        Filler f;
        for (const ElfSegment& s : e->segments())
            if (s.type == 1 && s.filesz && s.offset <= e->bytes().size() && s.filesz <= e->bytes().size() - s.offset) f.put(s.paddr, e->bytes().substr(s.offset, s.filesz));
        out->ranges = f.ranges();
        out->elf = std::move(e);
        return true;
    }
    return *why = "not an image blit reads", false;
}

bool fw_byte(const FwImage& img, u64 addr, u8* out) {
    auto it = std::ranges::upper_bound(img.ranges, addr, {}, &FwRange::addr);
    if (it == img.ranges.begin()) return false;
    --it;
    if (addr - it->addr >= it->bytes.size()) return false;
    *out = static_cast<u8>(it->bytes[addr - it->addr]);
    return true;
}

std::vector<FwDiff> fw_compare(const FwImage& a, const FwImage& b, u64 gap) {
    // (Every address either has, in order: each range's edges are where what differs can change.)
    std::vector<u64> edges;
    for (const FwImage* img : {&a, &b})
        for (const FwRange& r : img->ranges) edges.push_back(r.addr), edges.push_back(r.addr + r.bytes.size());
    std::ranges::sort(edges);
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    std::vector<FwDiff> out;
    auto add = [&](u64 at, u64 len, int kind) {
        if (!out.empty() && out.back().kind == kind && out.back().addr + out.back().len + gap >= at) {
            out.back().len = at + len - out.back().addr;
            return;
        }
        out.push_back({at, len, kind});
    };
    for (size_t i = 0; i + 1 < edges.size(); ++i) {
        const u64 lo = edges[i], hi = edges[i + 1];
        u8 x, y;
        const bool in_a = fw_byte(a, lo, &x), in_b = fw_byte(b, lo, &y);
        if (!in_a && !in_b) continue;
        if (in_a != in_b) {
            add(lo, hi - lo, in_a ? 1 : 2);
            continue;
        }
        for (u64 p = lo; p < hi; ++p) {
            fw_byte(a, p, &x), fw_byte(b, p, &y);
            if (x != y) add(p, 1, 0);
        }
    }
    return out;
}

std::string fw_hex(const FwImage& img, u64 from, u64 len) {
    std::string out;
    const u64 start = from & ~u64{15}, end = from + len;
    char line[128];
    for (u64 at = start; at < end; at += 16) {
        int n = std::snprintf(line, sizeof line, "%08llx  ", static_cast<unsigned long long>(at));
        std::string text;
        for (u64 i = 0; i < 16; ++i) {
            u8 v;
            const bool have = at + i >= from && at + i < end && fw_byte(img, at + i, &v);
            const char* sep = i == 7 ? "  " : " ";
            if (have) n += std::snprintf(line + n, sizeof line - static_cast<size_t>(n), "%02x%s", v, sep);
            else n += std::snprintf(line + n, sizeof line - static_cast<size_t>(n), "--%s", sep);
            text += !have ? ' ' : v >= 32 && v < 127 ? static_cast<char>(v) : '.';
        }
        out += std::string(line, static_cast<size_t>(n)) + " " + text + "\n";
    }
    return out;
}

}  // namespace blit
