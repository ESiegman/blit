// A parts list (partslist.hpp) as the two documents tools for one read:
// SPDX 2.3 (ISO/IEC 5962) and CycloneDX 1.5 (ECMA-424), both as JSON. What
// was found is written as found: a version nobody says is left out, and a
// licence that is no SPDX expression is given as text.
#include <algorithm>
#include <cctype>

#include "json.hpp"
#include "partslist.hpp"
#include "sign.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using P = ListedPart;

// The licences packages' own data names most (SPDX's list has 600 more:
// one of those is given as text, which is right too).
constexpr std::string_view kLicences[] = {
    "0BSD", "AFL-2.1", "AGPL-3.0-only", "AGPL-3.0-or-later", "Apache-1.1", "Apache-2.0", "Artistic-1.0-Perl", "Artistic-2.0", "BSD-1-Clause", "BSD-2-Clause", "BSD-3-Clause", "BSD-4-Clause", "BSL-1.0", "blessing", "bzip2-1.0.6",
    "CC0-1.0", "CC-BY-3.0", "CC-BY-4.0", "CC-BY-SA-4.0", "CDDL-1.0", "curl", "EPL-1.0", "EPL-2.0", "EUPL-1.2", "FTL", "GFDL-1.3-or-later", "GPL-1.0-or-later", "GPL-2.0-only", "GPL-2.0-or-later", "GPL-3.0-only", "GPL-3.0-or-later",
    "HPND", "ICU", "IJG", "ISC", "LGPL-2.0-only", "LGPL-2.0-or-later", "LGPL-2.1-only", "LGPL-2.1-or-later", "LGPL-3.0-only", "LGPL-3.0-or-later", "libpng-2.0", "MIT", "MIT-0", "MPL-1.1", "MPL-2.0", "NCSA", "OFL-1.1", "OpenSSL",
    "PostgreSQL", "PSF-2.0", "Python-2.0", "Ruby", "SSH-OpenSSH", "TCL", "Unicode-DFS-2016", "Unicode-3.0", "Unlicense", "Vim", "W3C", "WTFPL", "X11", "Zlib", "ZPL-2.1"};
constexpr std::string_view kExceptions[] = {"GCC-exception-3.1", "LLVM-exception", "Classpath-exception-2.0", "OpenSSL-exception", "Linux-syscall-note", "Bootloader-exception", "Autoconf-exception-3.0", "u-boot-exception-2.0"};

std::vector<std::string_view> words_of(std::string_view t) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < t.size();) {
        if (t[i] == ' ') {
            ++i;
            continue;
        }
        size_t n = 1;
        if (t[i] != '(' && t[i] != ')')
            while (i + n < t.size() && std::string_view(" ()").find(t[i + n]) == std::string_view::npos) ++n;
        out.push_back(t.substr(i, n)), i += n;
    }
    return out;
}
// expression = one {AND|OR one}; one = "(" expression ")" | licence [WITH exception]
bool expression(const std::vector<std::string_view>& w, size_t* at, int deep) {
    for (;;) {
        if (*at >= w.size() || deep > 20) return false;
        if (w[*at] == "(") {
            ++*at;
            if (!expression(w, at, deep + 1) || *at >= w.size() || w[*at] != ")") return false;
            ++*at;
        } else {
            if (std::ranges::find(kLicences, w[*at]) == std::end(kLicences)) return false;
            ++*at;
            if (*at < w.size() && w[*at] == "WITH") {
                if (*at + 1 >= w.size() || std::ranges::find(kExceptions, w[*at + 1]) == std::end(kExceptions)) return false;
                *at += 2;
            }
        }
        if (*at >= w.size() || (w[*at] != "AND" && w[*at] != "OR")) return true;
        ++*at;
    }
}

// A UUID of the list's own (RFC 9562's version 8), from what is in it and when.
std::string uuid(const PartsList& l, const std::string& time) {
    Sha256 sha;
    const auto put = [&](std::string_view s) { sha.add(s.data(), s.size()), sha.add("", 1); };
    put(l.name), put(l.sha256), put(time);
    for (const P& p : l.parts) put(p.name), put(p.version);
    uint8_t d[32];
    sha.done(d);
    d[6] = static_cast<uint8_t>((d[6] & 0x0F) | 0x80), d[8] = static_cast<uint8_t>((d[8] & 0x3F) | 0x80);
    std::string out;
    for (int i = 0; i < 16; ++i) out += (i == 4 || i == 6 || i == 8 || i == 10 ? "-" : "") + hex_u64(d[i], 2).substr(2);
    return out;
}

bool firmware(const PartsList& l) { return l.kind.find("image") != std::string::npos || l.kind.find("firmware") != std::string::npos; }

std::string evidence(const P& p) {
    std::string out;
    for (const auto& [where, how] : p.found) out += (out.empty() ? "Found in " : "; ") + where + ": " + how;
    return out;
}

// JSON as a person can read it: a line for each member.
std::string laid_out(const std::string& json) {
    std::string out;
    int deep = 0;
    bool text = false;
    const auto line = [&] { out += '\n', out.append(static_cast<size_t>(deep) * 2, ' '); };
    for (size_t i = 0; i < json.size(); ++i) {
        const char c = json[i];
        if (text) {
            out += c;
            if (c == '\\') out += json[++i];
            else if (c == '"') text = false;
            continue;
        }
        if (c == '"') text = true;
        if ((c == '{' || c == '[') && i + 1 < json.size() && (json[i + 1] == '}' || json[i + 1] == ']')) out += c, out += json[++i];
        else if (c == '{' || c == '[') out += c, ++deep, line();
        else if (c == '}' || c == ']') --deep, line(), out += c;
        else if (c == ',') out += c, line();
        else if (c == ':') out += ": ";
        else out += c;
    }
    return out + "\n";
}

}  // namespace

bool parts_spdx_licence(std::string_view text) {
    const std::vector<std::string_view> w = words_of(text);
    size_t at = 0;
    return expression(w, &at, 0) && at == w.size();
}

std::string parts_spdx(const PartsList& l, const std::string& time, const std::string& tool) {
    json::Writer w;
    w.begin_object();
    w.member("spdxVersion", "SPDX-2.3").member("dataLicense", "CC0-1.0").member("SPDXID", "SPDXRef-DOCUMENT");
    w.member("name", l.name).member("documentNamespace", "https://spdx.org/spdxdocs/blit-" + uuid(l, time));
    w.key("creationInfo").begin_object().member("created", time);
    w.key("creators").begin_array().value("Tool: blit-" + tool).end_array().end_object();
    if (!l.notes.empty()) {
        std::string comment;
        for (const std::string& n : l.notes) comment += (comment.empty() ? "" : "\n") + n;
        w.member("comment", comment);
    }
    w.key("packages").begin_array();
    w.begin_object().member("SPDXID", "SPDXRef-File").member("name", l.name).member("downloadLocation", "NOASSERTION").member("filesAnalyzed", false);
    w.member("primaryPackagePurpose", firmware(l) ? "FIRMWARE" : "APPLICATION");
    if (!l.sha256.empty()) w.key("checksums").begin_array().begin_object().member("algorithm", "SHA256").member("checksumValue", l.sha256).end_object().end_array();
    w.member("licenseConcluded", "NOASSERTION").member("licenseDeclared", "NOASSERTION").member("copyrightText", "NOASSERTION").end_object();
    for (size_t i = 0; i < l.parts.size(); ++i) {
        const P& p = l.parts[i];
        const bool licence = parts_spdx_licence(p.licence);
        w.begin_object().member("SPDXID", "SPDXRef-Part-" + std::to_string(i + 1)).member("name", p.name);
        if (!p.version.empty()) w.member("versionInfo", p.version);
        if (!p.by.empty()) w.member("originator", "Organization: " + p.by);
        w.member("downloadLocation", "NOASSERTION").member("filesAnalyzed", false);
        w.member("primaryPackagePurpose", p.is == P::kSystem ? "OPERATING-SYSTEM" : p.is == P::kFirmware ? "FIRMWARE" : p.is == P::kLibrary || p.is == P::kPackage ? "LIBRARY" : "APPLICATION");
        w.member("licenseConcluded", "NOASSERTION").member("licenseDeclared", licence ? p.licence : std::string("NOASSERTION"));
        if (!licence && !p.licence.empty()) w.member("licenseComments", "It says its licence is: " + p.licence);
        w.member("copyrightText", "NOASSERTION").member("comment", evidence(p));
        if (!p.purl.empty() || !p.cpe.empty()) {
            w.key("externalRefs").begin_array();
            if (!p.purl.empty()) w.begin_object().member("referenceCategory", "PACKAGE-MANAGER").member("referenceType", "purl").member("referenceLocator", p.purl).end_object();
            if (!p.cpe.empty()) w.begin_object().member("referenceCategory", "SECURITY").member("referenceType", "cpe23Type").member("referenceLocator", p.cpe).end_object();
            w.end_array();
        }
        w.end_object();
    }
    w.end_array();
    w.key("relationships").begin_array();
    const auto relate = [&](const std::string& a, const char* how, const std::string& b) { w.begin_object().member("spdxElementId", a).member("relationshipType", how).member("relatedSpdxElement", b).end_object(); };
    relate("SPDXRef-DOCUMENT", "DESCRIBES", "SPDXRef-File");
    for (size_t i = 0; i < l.parts.size(); ++i) {
        const std::string id = "SPDXRef-Part-" + std::to_string(i + 1);
        if (l.parts[i].is == P::kTool) relate(id, "BUILD_TOOL_OF", "SPDXRef-File");
        else relate("SPDXRef-File", l.parts[i].shared ? "DYNAMIC_LINK" : "CONTAINS", id);
    }
    w.end_array().end_object();
    return laid_out(w.out);
}

std::string parts_cyclonedx(const PartsList& l, const std::string& time, const std::string& tool) {
    json::Writer w;
    w.begin_object().member("$schema", "http://cyclonedx.org/schema/bom-1.5.schema.json").member("bomFormat", "CycloneDX").member("specVersion", "1.5");
    w.member("serialNumber", "urn:uuid:" + uuid(l, time)).member("version", 1);
    w.key("metadata").begin_object().member("timestamp", time);
    w.key("tools").begin_object().key("components").begin_array().begin_object().member("type", "application").member("name", "blit").member("version", tool).end_object().end_array().end_object();
    w.key("component").begin_object().member("type", firmware(l) ? "firmware" : "application").member("bom-ref", "file").member("name", l.name);
    if (!l.sha256.empty()) w.key("hashes").begin_array().begin_object().member("alg", "SHA-256").member("content", l.sha256).end_object().end_array();
    w.end_object();
    if (!l.notes.empty()) {
        w.key("properties").begin_array();
        for (const std::string& n : l.notes) w.begin_object().member("name", "blit:not-looked-in").member("value", n).end_object();
        w.end_array();
    }
    w.end_object();
    w.key("components").begin_array();
    for (size_t i = 0; i < l.parts.size(); ++i) {
        const P& p = l.parts[i];
        w.begin_object().member("type", p.is == P::kSystem ? "operating-system" : p.is == P::kFirmware ? "firmware" : p.is == P::kLibrary || p.is == P::kPackage ? "library" : "application").member("bom-ref", "part-" + std::to_string(i + 1));
        if (!p.by.empty()) w.member("publisher", p.by);
        w.member("name", p.name);
        if (!p.version.empty()) w.member("version", p.version);
        // (A compiler made it and is not in it.)
        if (p.is == P::kTool) w.member("scope", "excluded");
        if (!p.licence.empty()) {
            w.key("licenses").begin_array().begin_object();
            if (!parts_spdx_licence(p.licence)) w.key("license").begin_object().member("name", p.licence).end_object();
            else if (p.licence.find(' ') != std::string::npos) w.member("expression", p.licence);
            else w.key("license").begin_object().member("id", p.licence).end_object();
            w.end_object().end_array();
        }
        if (!p.cpe.empty()) w.member("cpe", p.cpe);
        if (!p.purl.empty()) w.member("purl", p.purl);
        w.key("evidence").begin_object().key("occurrences").begin_array();
        for (const auto& f : p.found) w.begin_object().member("location", f.first).end_object();
        w.end_array().end_object();
        w.key("properties").begin_array();
        std::vector<std::string> said;
        for (const auto& f : p.found)
            if (std::ranges::find(said, f.second) == said.end()) said.push_back(f.second), w.begin_object().member("name", "blit:evidence").member("value", f.second).end_object();
        w.end_array().end_object();
    }
    w.end_array();
    w.key("dependencies").begin_array().begin_object().member("ref", "file").key("dependsOn").begin_array();
    for (size_t i = 0; i < l.parts.size(); ++i)
        if (l.parts[i].is != P::kTool) w.value("part-" + std::to_string(i + 1));
    w.end_array().end_object().end_array();
    w.end_object();
    return laid_out(w.out);
}

}  // namespace blit
