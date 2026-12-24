// The packages a filesystem says it has installed (partslist.hpp): each
// kind of database a function here and a row of kDatabases, told by where
// it is kept. Text and JSON, read; nothing run.
#include <algorithm>
#include <cctype>
#include <functional>
#include <utility>

#include "archive.hpp"
#include "json.hpp"
#include "partslist.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using P = ListedPart;

// What a database's reader is given.
struct Database {
    std::string_view text;
    std::string where;   // the file it is
    std::string distro;  // os-release's ID ("": it does not say)
    PartsList* list;
    void add(P p, const char* how) const {
        p.found.push_back({where, how});
        parts_add(list, std::move(p));
    }
};

// "Name: value" lines, a blank one after each entry; a line that starts
// with a space goes on with the one before.
void entries(std::string_view text, char colon, const std::function<void(const std::function<std::string(std::string_view)>&)>& each) {
    std::vector<std::pair<std::string_view, std::string_view>> fields;
    const auto one = [&] {
        if (!fields.empty())
            each([&](std::string_view key) {
                const auto it = std::ranges::find(fields, key, &std::pair<std::string_view, std::string_view>::first);
                return it == fields.end() ? std::string() : std::string(it->second);
            });
        fields.clear();
    };
    for (std::string_view line : str_split(text, '\n')) {
        line = str_trim_right(line);
        if (line.empty()) one();
        else if (const size_t c = line.find(colon); line[0] != ' ' && line[0] != '\t' && c != std::string_view::npos) fields.push_back({line.substr(0, c), str_trim(line.substr(c + 1))});
    }
    one();
}

// dpkg's and opkg's, which has its form.
void debian(const Database& d, const char* type, const std::string& space) {
    entries(d.text, ':', [&](const auto& field) {
        const std::string name = field("Package"), status = field("Status");
        if (name.empty() || (!status.empty() && status.find(" installed") == std::string::npos)) return;
        P p;
        p.name = name, p.version = field("Version"), p.is = P::kPackage;
        p.licence = field("License"), p.by = field("Maintainer");
        p.purl = parts_purl(type, space, name, p.version);
        if (const std::string arch = field("Architecture"); !arch.empty()) p.purl += "?arch=" + arch;
        d.add(std::move(p), "the package database");
    });
}
void dpkg(const Database& d) { debian(d, "deb", d.distro.empty() ? "debian" : d.distro); }
void opkg(const Database& d) { debian(d, "opkg", d.distro); }

void apk(const Database& d) {
    entries(d.text, ':', [&](const auto& field) {
        P p;
        p.name = field("P"), p.version = field("V"), p.is = P::kPackage;
        if (p.name.empty()) return;
        p.licence = field("L"), p.by = field("m");
        p.purl = parts_purl("apk", d.distro.empty() ? "alpine" : d.distro, p.name, p.version);
        if (const std::string arch = field("A"); !arch.empty()) p.purl += "?arch=" + arch;
        d.add(std::move(p), "the package database");
    });
}

void python(const Database& d) {
    // (Its head alone: the description after the first blank line is prose.)
    bool first = true;
    entries(d.text, ':', [&](const auto& field) {
        if (!std::exchange(first, false)) return;
        P p;
        p.name = field("Name"), p.version = field("Version"), p.is = P::kPackage;
        p.licence = field("License-Expression").empty() ? field("License") : field("License-Expression");
        std::string id = str_lower(p.name);
        std::ranges::replace(id, '_', '-');
        p.purl = parts_purl("pypi", "", id, p.version);
        if (!p.version.empty()) d.add(std::move(p), "Python's package data");
    });
}

void npm(const Database& d) {
    json::Doc doc;
    if (!doc.parse(std::string(d.text))) return;
    const json::Value r = doc.root();
    P p;
    p.name = r["name"].str(), p.version = r["version"].str(), p.is = P::kPackage;
    p.licence = r["license"].is_string() ? r["license"].str() : r["license"]["type"].str();
    const size_t slash = p.name.find('/');
    p.purl = slash == std::string::npos ? parts_purl("npm", "", p.name, p.version) : "pkg:npm/%40" + p.name.substr(1, slash) + parts_purl("", "", p.name.substr(slash + 1), p.version).substr(5);
    if (!p.version.empty()) d.add(std::move(p), "its package.json");
}

// A Java archive's: "groupId=org.slf4j" lines.
void maven(const Database& d) {
    entries(d.text, '=', [&](const auto& field) {
        P p;
        p.name = field("artifactId"), p.version = field("version"), p.is = P::kPackage;
        p.purl = parts_purl("maven", field("groupId"), p.name, p.version);
        if (!p.version.empty()) d.add(std::move(p), "its pom.properties");
    });
}

std::string unquoted(std::string s) { return s.size() > 1 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0] ? s.substr(1, s.size() - 2) : s; }

void os_release(const Database& d) {
    entries(d.text, '=', [&](const auto& field) {
        P p;
        p.name = unquoted(field("NAME")), p.version = unquoted(field("VERSION_ID")), p.is = P::kSystem;
        const std::string cpe = unquoted(field("CPE_NAME"));
        if (cpe.starts_with("cpe:2.3:")) p.cpe = cpe;
        d.add(std::move(p), "its os-release");
    });
}

struct DatabaseRow {
    bool (*is)(std::string_view path);
    void (*read)(const Database& d);
};
constexpr DatabaseRow kDatabases[] = {
    {[](std::string_view p) { return p == "var/lib/dpkg/status" || (p.starts_with("var/lib/dpkg/status.d/") && !p.ends_with(".md5sums")); }, dpkg},
    {[](std::string_view p) { return p == "lib/apk/db/installed" || p == "usr/lib/apk/db/installed"; }, apk},
    {[](std::string_view p) { return p == "usr/lib/opkg/status" || p == "var/lib/opkg/status" || p == "opt/lib/opkg/status"; }, opkg},
    {[](std::string_view p) { return p.ends_with(".dist-info/METADATA") || p.ends_with(".egg-info/PKG-INFO") || p.ends_with(".egg-info"); }, python},
    {[](std::string_view p) {
         if (!p.ends_with("/package.json")) return false;
         p.remove_suffix(13);
         const size_t in = p.rfind("node_modules/");
         if (in == std::string_view::npos || (in && p[in - 1] != '/')) return false;
         const std::string_view name = p.substr(in + 13);  // ("left-pad", "@types/node": the package's own, not a folder's in it)
         return std::ranges::count(name, '/') == (name.starts_with('@') ? 1 : 0);
     },
     npm},
    {[](std::string_view p) { return p.starts_with("META-INF/maven/") && p.ends_with("/pom.properties"); }, maven},
};

}  // namespace

void parts_packages(const Archive& a, const std::string& in, PartsList* list, std::stop_token stop) {
    std::string text, why, distro;
    // (cpio and tar may say "./etc".)
    const auto path = [](const ArchiveEntry& e) { return std::string_view(e.path).substr(e.path.starts_with("./") ? 2 : 0); };
    for (const std::string_view want : {"etc/os-release", "usr/lib/os-release"})
        for (const ArchiveEntry& e : a.entries)
            if (distro.empty() && path(e) == want && !e.dir && e.link.empty() && archive_take(a, e, &text, &why)) {
                entries(text, '=', [&](const auto& field) { distro = unquoted(field("ID")); });
                os_release({text, in + "/" + std::string(want), distro, list});
            }
    for (const ArchiveEntry& e : a.entries) {
        if (stop.stop_requested()) return;
        if (e.dir || !e.link.empty()) continue;
        const std::string_view p = path(e);
        if (p.ends_with("var/lib/rpm/rpmdb.sqlite") || p.ends_with("lib/sysimage/rpm/rpmdb.sqlite") || p == "var/lib/rpm/Packages") list->notes.push_back(in + "/" + std::string(p) + " is an RPM database, which blit does not read: its packages are not listed");
        for (const DatabaseRow& row : kDatabases)
            if (row.is(p) && archive_take(a, e, &text, &why)) {
                row.read({text, in + "/" + std::string(p), distro, list});
                break;
            }
    }
}

}  // namespace blit
