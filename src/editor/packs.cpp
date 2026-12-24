// CMSIS-Pack's index, descriptions and zips (packs.hpp).
#include "packs.hpp"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstring>

#include "common.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

std::string upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}

void find_all(const XmlNode& x, std::string_view name, std::vector<const XmlNode*>& out) {
    for (const auto& k : x.kids) {
        if (k->name == name) out.push_back(k.get());
        find_all(*k, name, out);
    }
}

// A level's books and SVD, added to (an SVD replaced by) what it is under.
void take(const XmlNode& x, PackDevice& d) {
    for (const auto& k : x.kids) {
        if (k->name == "book" && !k->attr("name").empty()) {
            PackBook b{k->attr("name"), k->attr("title")};
            std::replace(b.name.begin(), b.name.end(), '\\', '/');
            if (!b.web() && !pack_path_ok(b.name)) continue;
            if (std::none_of(d.books.begin(), d.books.end(), [&](const PackBook& o) { return o.name == b.name; })) d.books.push_back(std::move(b));
        } else if (k->name == "debug" && !k->attr("svd").empty()) {
            std::string svd = k->attr("svd");
            std::replace(svd.begin(), svd.end(), '\\', '/');
            if (pack_path_ok(svd)) d.svd = std::move(svd);
        }
    }
}

void devices_of(const XmlNode& x, const PackDevice& above, std::vector<PackDevice>* out) {
    for (const auto& k : x.kids) {
        if (k->name == "subFamily") {
            PackDevice d = above;
            take(*k, d);
            devices_of(*k, d, out);
        } else if (k->name == "device") {
            PackDevice d = above;
            d.name = k->attr("Dname");
            take(*k, d);
            out->push_back(d);
            for (const auto& v : k->kids)
                if (v->name == "variant" && !v->attr("Dvariant").empty()) {
                    PackDevice dv = d;
                    dv.name = v->attr("Dvariant");
                    take(*v, dv);
                    out->push_back(std::move(dv));
                }
        }
    }
}

// How well a device's name fits the chip's: its length if it does (all of
// it, or the chip's start, or the chip all of its start; "x" any one
// character), else -1.
int fits(const std::string& name, const std::string& chip) {
    const size_t n = std::min(name.size(), chip.size());
    for (size_t i = 0; i < n; ++i)
        if (name[i] != chip[i] && name[i] != 'X') return -1;
    return static_cast<int>(name.size() == chip.size() ? 1000 : n);
}

u32 le16(const unsigned char* p) { return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8; }
u32 le32(const unsigned char* p) { return le16(p) | le16(p + 2) << 16; }

}  // namespace

bool pack_path_ok(std::string_view name) {
    if (name.empty() || name.find('\0') != std::string_view::npos || name.find('\\') != std::string_view::npos) return false;
    for (size_t at = 0; at <= name.size();) {
        const size_t slash = std::min(name.find('/', at), name.size());
        const std::string_view part = name.substr(at, slash - at);
        if (part.empty() || part == "." || part == "..") return false;
        at = slash + 1;
    }
    return true;
}

bool pack_index_read(std::string_view xml, std::vector<PackRef>* out, std::string* why) {
    const std::unique_ptr<XmlNode> root = xml_parse(xml);
    std::vector<const XmlNode*> found;
    find_all(*root, "pdsc", found);
    for (const XmlNode* p : found) {
        PackRef r{p->attr("vendor"), p->attr("name"), p->attr("version"), p->attr("url")};
        if (r.vendor.empty() || r.name.empty() || r.url.empty()) continue;
        if (!pack_path_ok(r.vendor) || !pack_path_ok(r.name) || (r.vendor + r.name + r.version).find('/') != std::string::npos || (!r.version.empty() && !pack_path_ok(r.version))) continue;
        if (!r.url.ends_with('/')) r.url += '/';
        out->push_back(std::move(r));
    }
    if (out->empty()) return *why = "it lists no packs", false;
    return true;
}

bool pack_pdsc_read(std::string_view xml, std::vector<PackDevice>* out, std::string* why) {
    const std::unique_ptr<XmlNode> root = xml_parse(xml);
    std::vector<const XmlNode*> families;
    find_all(*root, "family", families);
    for (const XmlNode* f : families) {
        PackDevice d;
        take(*f, d);
        devices_of(*f, d, out);
    }
    if (out->empty()) return *why = "it describes no devices", false;
    return true;
}

const PackDevice* pack_device(const std::vector<PackDevice>& devices, std::string_view chip_in) {
    const std::string chip = upper(chip_in);
    if (chip.empty()) return nullptr;
    const PackDevice* best = nullptr;
    int most = 0;
    for (const PackDevice& d : devices) {
        const int f = fits(upper(d.name), chip);
        if (f > most) most = f, best = &d;
    }
    return most >= 6 || most == 1000 ? best : nullptr;  // (not "STM32" alone)
}

bool zip_extract(std::string_view zip, const std::vector<std::string>& names, std::map<std::string, std::string>* out, std::string* why) {
    const auto* z = reinterpret_cast<const unsigned char*>(zip.data());
    const size_t n = zip.size();
    // The end of its central directory: in its last 64 KB and 22 bytes.
    size_t end = std::string_view::npos;
    for (size_t i = n >= 22 ? n - 22 : 0; n >= 22; --i) {
        if (le32(z + i) == 0x06054b50) {
            end = i;
            break;
        }
        if (i == 0 || n - i > 65'557) break;
    }
    if (end == std::string_view::npos) return *why = "it is not a zip", false;
    const u32 count = le16(z + end + 10);
    size_t at = le32(z + end + 16);
    std::vector<std::string> want = names;
    for (std::string& w : want) std::replace(w.begin(), w.end(), '\\', '/');
    for (u32 k = 0; k < count; ++k) {
        if (at + 46 > n || le32(z + at) != 0x02014b50) return *why = "its directory is broken", false;
        const u32 method = le16(z + at + 10), csize = le32(z + at + 20), usize = le32(z + at + 24);
        const u32 name_len = le16(z + at + 28), extra = le16(z + at + 30), comment = le16(z + at + 32);
        const size_t local = le32(z + at + 42);
        if (at + 46 + name_len > n) return *why = "its directory is broken", false;
        std::string name(zip.substr(at + 46, name_len));
        std::replace(name.begin(), name.end(), '\\', '/');
        at += 46 + name_len + extra + comment;
        if (std::find(want.begin(), want.end(), name) == want.end() || !pack_path_ok(name)) continue;
        if (csize == 0xffffffffu || usize == 0xffffffffu || local == 0xffffffffu) return *why = name + " is too large (a ZIP64 file)", false;
        if (local + 30 > n || le32(z + local) != 0x04034b50) return *why = name + ": its header is broken", false;
        const size_t data = local + 30 + le16(z + local + 26) + le16(z + local + 28);
        if (data + csize > n) return *why = name + " is cut short", false;
        std::string bytes;
        if (method == 0) {
            bytes.assign(zip.substr(data, csize));
        } else if (method == 8) {
            bytes.resize(usize);
            z_stream s{};
            if (inflateInit2(&s, -MAX_WBITS) != Z_OK) return *why = "zlib", false;
            s.next_in = const_cast<Bytef*>(z + data);
            s.avail_in = csize;
            s.next_out = reinterpret_cast<Bytef*>(bytes.data());
            s.avail_out = usize;
            const int r = inflate(&s, Z_FINISH);
            inflateEnd(&s);
            if (r != Z_STREAM_END || s.total_out != usize) return *why = name + " could not be inflated", false;
        } else {
            return *why = name + " is compressed as zip method " + std::to_string(method) + ", which blit does not read", false;
        }
        (*out)[name] = std::move(bytes);
    }
    return true;
}

}  // namespace blit
