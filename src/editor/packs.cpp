// CMSIS-Pack's index, descriptions and zips (packs.hpp).
#include "packs.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "archive.hpp"
#include "common.hpp"
#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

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
// it, or the chip's start, or the chip all of its start), else -1. A small
// "x" in the name as its pack has it is any one character; the chip is in
// capitals.
int fits(const std::string& name, const std::string& chip) {
    const size_t n = std::min(name.size(), chip.size());
    for (size_t i = 0; i < n; ++i)
        if (name[i] != 'x' && std::toupper(static_cast<unsigned char>(name[i])) != static_cast<unsigned char>(chip[i])) return -1;
    return static_cast<int>(name.size() == chip.size() ? 1000 : n);
}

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
    const std::string chip = str_upper(chip_in);
    if (chip.empty()) return nullptr;
    const PackDevice* best = nullptr;
    int most = 0;
    for (const PackDevice& d : devices) {
        const int f = fits(d.name, chip);
        if (f > most) most = f, best = &d;
    }
    return most >= 6 || most == 1000 ? best : nullptr;  // (not "STM32" alone)
}

bool pack_extract(std::string pack, const std::vector<std::string>& names, std::map<std::string, std::string>* out, std::string* why) {
    Archive a;
    if (!archive_read(std::move(pack), ".zip", &a, why)) return false;
    std::set<std::string> want;
    for (std::string n : names) {
        std::ranges::replace(n, '\\', '/');
        if (pack_path_ok(n)) want.insert(std::move(n));
    }
    for (const ArchiveEntry& e : a.entries) {
        if (!e.dir && want.contains(e.path) && !archive_take(a, e, &(*out)[e.path], why)) return false;
    }
    return true;
}

}  // namespace blit
