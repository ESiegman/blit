// An ESP32's partition table and NVS, read (espparts.hpp).

#include "espparts.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '"')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '"')) s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return out;
}

// "0x9000", "36864", "24K", "1M": false if it is none of them.
bool number(std::string_view s, u64* out) {
    s = trim(s);
    if (s.empty()) return false;
    u64 mul = 1;
    if (s.back() == 'K' || s.back() == 'k') mul = 1024, s.remove_suffix(1);
    else if (s.back() == 'M' || s.back() == 'm') mul = 1024 * 1024, s.remove_suffix(1);
    const std::string str(s);
    char* end = nullptr;
    const u64 v = std::strtoull(str.c_str(), &end, 0);
    if (!end || *end || str.empty()) return false;
    *out = v * mul;
    return true;
}

const char* const kDataSub[] = {"ota", "phy", "nvs", "coredump", "nvs_keys", "efuse", "undefined"};

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

// A type and subtype as numbers (false: not one ESP-IDF knows).
bool type_number(const std::string& t, u32* out) {
    if (t == "app") return *out = 0, true;
    if (t == "data") return *out = 1, true;
    u64 v = 0;
    if (!number(t, &v) || v > 0xFE) return false;
    *out = static_cast<u32>(v);
    return true;
}

bool subtype_number(u32 type, const std::string& s, u32* out) {
    if (type == 0) {
        if (s == "factory") return *out = 0x00, true;
        if (s == "test") return *out = 0x20, true;
        if (s.starts_with("ota_")) {
            const int n = std::atoi(s.c_str() + 4);
            if (n >= 0 && n < 16) return *out = 0x10 + static_cast<u32>(n), true;
        }
    } else if (type == 1) {
        for (u32 i = 0; i < std::size(kDataSub); ++i)
            if (s == kDataSub[i]) return *out = i, true;
        if (s == "esphttpd") return *out = 0x80, true;
        if (s == "fat") return *out = 0x81, true;
        if (s == "spiffs") return *out = 0x82, true;
        if (s == "littlefs") return *out = 0x83, true;
    }
    if (s.empty()) return *out = 0, true;
    u64 v = 0;
    if (!number(s, &v) || v > 0xFE) return false;
    *out = static_cast<u32>(v);
    return true;
}

std::string type_name(u32 t) { return t == 0 ? "app" : t == 1 ? "data" : hex(t); }

std::string subtype_name(u32 type, u32 sub) {
    if (type == 0) {
        if (sub == 0) return "factory";
        if (sub == 0x20) return "test";
        if (sub >= 0x10 && sub < 0x20) return "ota_" + std::to_string(sub - 0x10);
    } else if (type == 1) {
        if (sub < std::size(kDataSub)) return kDataSub[sub];
        if (sub == 0x80) return "esphttpd";
        if (sub == 0x81) return "fat";
        if (sub == 0x82) return "spiffs";
        if (sub == 0x83) return "littlefs";
    }
    return hex(sub);
}

std::string size_text(u64 n) {
    if (n >= 1024 * 1024 && n % (1024 * 1024) == 0) return std::to_string(n / (1024 * 1024)) + " MB";
    if (n >= 1024 && n % 1024 == 0) return std::to_string(n / 1024) + " KB";
    return std::to_string(n) + " B";
}

// The problems of the parts together: overlaps, alignment, past the flash's end.
void check(std::vector<EspPart>& parts, u32 flash, u32 table_offset) {
    for (EspPart& p : parts) {
        auto say = [&](const std::string& w) { p.problem += (p.problem.empty() ? "" : "; ") + w; };
        if (p.type == "app" && p.offset % 0x10000) say("an app partition must start on a 64 KB boundary");
        else if (p.offset % 0x1000) say("not on a 4 KB boundary");
        if (p.size == 0) say("no size");
        if (p.offset < table_offset + 0x1000 && p.offset + p.size > table_offset) say("over the partition table at " + hex(table_offset));
        if (flash && static_cast<u64>(p.offset) + p.size > flash) say("runs past the end of the " + size_text(flash) + " flash");
    }
    for (size_t i = 0; i < parts.size(); ++i)
        for (size_t j = i + 1; j < parts.size(); ++j) {
            const EspPart &a = parts[i], &b = parts[j];
            if (a.offset < static_cast<u64>(b.offset) + b.size && b.offset < static_cast<u64>(a.offset) + a.size)
                parts[j].problem += (parts[j].problem.empty() ? "" : "; ") + std::string("overlaps ") + a.name;
        }
}

u32 le32(std::string_view b, size_t at) {
    return static_cast<u32>(static_cast<u8>(b[at])) | static_cast<u32>(static_cast<u8>(b[at + 1])) << 8 | static_cast<u32>(static_cast<u8>(b[at + 2])) << 16 |
           static_cast<u32>(static_cast<u8>(b[at + 3])) << 24;
}

u16 le16(std::string_view b, size_t at) { return static_cast<u16>(static_cast<u8>(b[at]) | static_cast<u8>(b[at + 1]) << 8); }

std::string cstr(std::string_view b, size_t at, size_t most) {
    std::string out;
    for (size_t i = 0; i < most && at + i < b.size() && b[at + i]; ++i) out += b[at + i];
    return out;
}

std::string hexbytes(std::string_view b, size_t most) {
    std::string out;
    char h[4];
    for (size_t i = 0; i < b.size() && i < most; ++i) {
        std::snprintf(h, sizeof h, "%02x", static_cast<u8>(b[i]));
        out += h;
    }
    if (b.size() > most) out += "\xE2\x80\xA6";
    return out;
}

std::string md_cell(std::string s) {
    std::string out;
    for (const char c : s) out += c == '|' ? std::string("\\|") : c == '\n' ? std::string(" ") : std::string(1, c);
    return out;
}

}  // namespace

std::vector<EspPart> esp_parts_csv(std::string_view text, u32 flash, std::vector<std::string>* errors, u32 table_offset) {
    std::vector<EspPart> out;
    u64 next = table_offset + 0x1000;
    int line_no = 0;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        ++line_no;
        if (const size_t hash = l.find('#'); hash != std::string_view::npos) l = l.substr(0, hash);
        if (trim(l).empty()) continue;
        std::vector<std::string> f;
        for (size_t s = 0;;) {
            const size_t comma = l.find(',', s);
            f.emplace_back(trim(l.substr(s, comma == std::string_view::npos ? std::string_view::npos : comma - s)));
            if (comma == std::string_view::npos) break;
            s = comma + 1;
        }
        auto err = [&](const std::string& w) { errors->push_back("line " + std::to_string(line_no) + ": " + w); };
        if (f.size() < 5) {
            err("fewer than five fields (Name, Type, SubType, Offset, Size)");
            continue;
        }
        EspPart p;
        p.line = line_no;
        p.name = f[0];
        u32 type = 0, sub = 0;
        if (!type_number(lower(f[1]), &type)) {
            err("type " + f[1] + " is not app, data or a number");
            continue;
        }
        if (!subtype_number(type, lower(f[2]), &sub)) {
            err("subtype " + f[2] + " is not one of " + type_name(type) + "'s");
            continue;
        }
        p.type = type_name(type), p.subtype = subtype_name(type, sub);
        u64 off = 0, size = 0;
        if (f[3].empty()) {
            const u64 align = type == 0 ? 0x10000 : 0x1000;
            off = (next + align - 1) / align * align;
        } else if (!number(f[3], &off)) {
            err("offset " + f[3] + " is not a number");
            continue;
        }
        if (!number(f[4], &size)) {
            err("size " + f[4] + " is not a number");
            continue;
        }
        p.offset = static_cast<u32>(off), p.size = static_cast<u32>(size);
        if (f.size() > 5) {
            const std::string flags = lower(f[5]);
            p.encrypted = flags.find("encrypted") != std::string::npos;
            p.readonly = flags.find("readonly") != std::string::npos;
        }
        next = off + size;
        out.push_back(std::move(p));
    }
    check(out, flash, table_offset);
    return out;
}

std::string esp_part_file(std::string_view name) {
    std::string out;
    for (const char c : name) out += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || (c == '.' && !out.empty()) ? c : '_';
    return out.empty() ? "partition" : out;
}

std::vector<EspPart> esp_parts_bin(std::string_view b) {
    std::vector<EspPart> out;
    for (size_t at = 0; at + 32 <= b.size(); at += 32) {
        const u8 m0 = static_cast<u8>(b[at]), m1 = static_cast<u8>(b[at + 1]);
        if (m0 != 0xAA || m1 != 0x50) break;  // (0xFF: the end; 0xEB 0xEB: the MD5 of those before)
        EspPart p;
        const u32 type = static_cast<u8>(b[at + 2]), sub = static_cast<u8>(b[at + 3]);
        p.type = type_name(type), p.subtype = subtype_name(type, sub);
        p.offset = le32(b, at + 4), p.size = le32(b, at + 8);
        p.name = cstr(b, at + 12, 16);
        const u32 flags = le32(b, at + 28);
        p.encrypted = flags & 1, p.readonly = flags & 2;
        out.push_back(std::move(p));
    }
    check(out, 0, 0x8000);
    return out;
}

std::string esp_parts_builtin(std::string_view which) {
    if (which == "two_ota")
        return "nvs,data,nvs,0x9000,0x4000\notadata,data,ota,0xd000,0x2000\nphy_init,data,phy,0xf000,0x1000\nfactory,app,factory,0x10000,1M\n"
               "ota_0,app,ota_0,0x110000,1M\nota_1,app,ota_1,0x210000,1M\n";
    if (which == "large") return "nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\nfactory,app,factory,0x10000,1500K\n";
    return "nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\nfactory,app,factory,0x10000,1M\n";
}

std::string sdkconfig_value(std::string_view sdk, std::string_view key) {
    for (size_t at = 0; at < sdk.size();) {
        size_t nl = sdk.find('\n', at);
        if (nl == std::string_view::npos) nl = sdk.size();
        const std::string_view l = sdk.substr(at, nl - at);
        at = nl + 1;
        if (l.size() > key.size() && l.starts_with(key) && l[key.size()] == '=') return std::string(trim(l.substr(key.size() + 1)));
    }
    return {};
}

u32 esp_flash_size(std::string_view sdk) {
    const std::string v = sdkconfig_value(sdk, "CONFIG_ESPTOOLPY_FLASHSIZE");
    const int mb = std::atoi(v.c_str());
    return mb > 0 && v.ends_with("MB") ? static_cast<u32>(mb) * 1024u * 1024u : 0;
}

std::string esp_parts_markdown(const std::string& title, const std::vector<EspPart>& parts, u32 flash, const std::vector<std::string>& errors) {
    std::string md = "# " + title + "\n\n";
    u64 used = 0;
    size_t bad = 0;
    for (const EspPart& p : parts) used += p.size, bad += !p.problem.empty();
    md += std::to_string(parts.size()) + " partitions, " + size_text(used) + (flash ? " of a " + size_text(flash) + " flash" : std::string()) +
          (bad ? ", " + std::to_string(bad) + (bad == 1 ? " with a problem" : " with problems") : std::string()) + ".\n\n";
    for (const std::string& e : errors) md += "- **Not read:** " + md_cell(e) + "\n";
    if (!errors.empty()) md += "\n";
    md += "| Name | Type | Subtype | Offset | End | Size | Flags | Problem |\n|---|---|---|---|---|---|---|---|\n";
    for (const EspPart& p : parts) {
        std::string flags = p.encrypted ? "encrypted" : "";
        if (p.readonly) flags += flags.empty() ? "readonly" : ", readonly";
        md += "| " + md_cell(p.name) + " | " + p.type + " | " + p.subtype + " | " + hex(p.offset) + " | " + hex(static_cast<u64>(p.offset) + p.size) + " | " + size_text(p.size) +
              " | " + flags + " | " + md_cell(p.problem) + " |\n";
    }
    return md;
}

// ---------------------------------------------------------------- NVS

NvsImage nvs_read(std::string_view b) {
    NvsImage out;
    constexpr size_t kPage = 4096, kEntries = 126;
    if (b.size() < kPage) {
        out.problem = "smaller than one NVS page (4096 bytes)";
        return out;
    }
    struct Raw {
        u8 ns, type, span, chunk;
        std::string key;
        std::string_view data, payload;  // (8 bytes; the entries after it, for a string or a blob)
    };
    std::vector<Raw> raws;
    for (size_t page = 0; page + kPage <= b.size(); page += kPage) {
        ++out.pages;
        const u32 state = le32(b, page);
        if (state == 0xFFFFFFFF) {
            ++out.empty;
            continue;
        }
        if (state == 0xFFFFFFFE) ++out.active;
        else if (state == 0xFFFFFFFC) ++out.full;
        else if (state != 0xFFFFFFF8) continue;  // (corrupt, or not an NVS page)
        auto entry_state = [&](size_t i) { return (static_cast<u8>(b[page + 32 + i / 4]) >> ((i % 4) * 2)) & 3; };
        for (size_t i = 0; i < kEntries;) {
            const u32 st = entry_state(i);
            if (st == 3) break;  // (empty: the rest are too)
            const size_t e = page + 64 + i * 32;
            const u8 span = std::max<u8>(1, static_cast<u8>(b[e + 2]));
            if (st == 0) {
                ++out.erased_entries;
                ++i;
                continue;
            }
            ++out.used_entries;
            Raw r;
            r.ns = static_cast<u8>(b[e]), r.type = static_cast<u8>(b[e + 1]), r.span = span, r.chunk = static_cast<u8>(b[e + 3]);
            r.key = cstr(b, e + 8, 16);
            r.data = b.substr(e + 24, 8);
            if (span > 1 && i + span <= kEntries) r.payload = b.substr(e + 32, (span - 1) * 32);
            raws.push_back(r);
            i += span;
        }
    }
    // The namespaces first: entries of namespace 0, their value the index.
    std::vector<std::string> names(256);
    for (const Raw& r : raws)
        if (r.ns == 0 && r.type == 0x01) names[static_cast<u8>(r.data[0])] = r.key;
    // A blob's chunks (BLOB_DATA) joined by its index (BLOB_IDX).
    for (const Raw& r : raws) {
        if (r.ns == 0 || r.type == 0x42) continue;
        NvsEntry n;
        n.ns = names[r.ns].empty() ? "#" + std::to_string(r.ns) : names[r.ns];
        n.key = r.key;
        auto as_int = [&](const char* type, int bytes, bool sign) {
            n.type = type;
            u64 v = 0;
            for (int k = 0; k < bytes; ++k) v |= static_cast<u64>(static_cast<u8>(r.data[static_cast<size_t>(k)])) << (8 * k);
            if (sign) {
                const int shift = 64 - 8 * bytes;
                n.value = std::to_string(static_cast<i64>(v << shift) >> shift);
            } else {
                n.value = std::to_string(v);
            }
        };
        switch (r.type) {
            case 0x01: as_int("u8", 1, false); break;
            case 0x11: as_int("i8", 1, true); break;
            case 0x02: as_int("u16", 2, false); break;
            case 0x12: as_int("i16", 2, true); break;
            case 0x04: as_int("u32", 4, false); break;
            case 0x14: as_int("i32", 4, true); break;
            case 0x08: as_int("u64", 8, false); break;
            case 0x18: as_int("i64", 8, true); break;
            case 0x21:
            case 0x41: {
                const u16 size = le16(r.data, 0);
                n.size = size;
                const std::string_view bytes = r.payload.substr(0, std::min<size_t>(size, r.payload.size()));
                if (r.type == 0x21) {
                    n.type = "str";
                    n.value = std::string(bytes.substr(0, bytes.find('\0')));
                } else {
                    n.type = "blob";
                    n.value = hexbytes(bytes, 32);
                }
                break;
            }
            case 0x48: {  // (a blob's index: its chunks, those of the same namespace and key)
                n.type = "blob";
                n.size = le32(r.data, 0);
                const int count = static_cast<u8>(r.data[4]), start = static_cast<u8>(r.data[5]);  // (their sum may be past 255, in one overwritten)
                std::string joined;
                for (int c = start; c < start + count; ++c)
                    for (const Raw& d : raws)
                        if (d.type == 0x42 && d.ns == r.ns && d.key == r.key && d.chunk == c) joined += std::string(d.payload.substr(0, std::min<size_t>(le16(d.data, 0), d.payload.size())));
                n.value = hexbytes(joined, 32);
                break;
            }
            default: n.type = "0x" + hexbytes(std::string_view(reinterpret_cast<const char*>(&r.type), 1), 1); n.value = hexbytes(r.data, 8); break;
        }
        out.entries.push_back(std::move(n));
    }
    if (!out.active && !out.full && out.pages > out.empty) out.problem = "no NVS pages in it (the wrong offset, or not an NVS partition)";
    return out;
}

std::string nvs_markdown(const std::string& title, const NvsImage& nvs) {
    std::string md = "# " + title + "\n\n";
    if (!nvs.problem.empty()) md += "**" + md_cell(nvs.problem) + "**\n\n";
    md += std::to_string(nvs.entries.size()) + " keys; " + std::to_string(nvs.pages) + " pages (" + std::to_string(nvs.active) + " active, " + std::to_string(nvs.full) +
          " full, " + std::to_string(nvs.empty) + " empty); " + std::to_string(nvs.used_entries) + " entries in use, " + std::to_string(nvs.erased_entries) + " erased.\n\n";
    md += "| Namespace | Key | Type | Value |\n|---|---|---|---|\n";
    for (const NvsEntry& e : nvs.entries)
        md += "| " + md_cell(e.ns) + " | " + md_cell(e.key) + " | " + e.type + " | " + md_cell(e.value) + (e.type == "blob" ? " (" + std::to_string(e.size) + " bytes)" : std::string()) + " |\n";
    return md;
}

}  // namespace blit
