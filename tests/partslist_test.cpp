// The parts list (src/editor/partslist.hpp): what is read from programs'
// texts and names, package databases inside nested images, and the two
// documents written of it. partslist_test TESTS [OUT]: with OUT, a list's
// documents are written there too (for the formats' own validators).
#include "partslist.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

#include <zlib.h>

#include "archive.hpp"
#include "binfile.hpp"
#include "json.hpp"
#include "sizemap.hpp"

using namespace blit;
using namespace std::string_view_literals;

namespace {

int failed = 0;
void check(const std::string& what, bool ok) {
    if (!ok) ++failed, std::printf("FAIL %s\n", what.c_str());
}
std::string dir;
std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    std::string b(std::istreambuf_iterator<char>(f), {});
    check(name + " is there", !b.empty());
    return b;
}
std::shared_ptr<const BinFile> read(const std::string& name, std::string bytes) {
    BinInput in;
    in.name = name, in.bytes = std::make_shared<const std::string>(std::move(bytes)), in.any = true;
    std::string why;
    const auto f = bin_read(std::move(in), &why);
    check(name + " reads: " + why, f != nullptr);
    return f;
}
const ListedPart* one(const PartsList& l, std::string_view name, std::string_view version) {
    for (const ListedPart& p : l.parts)
        if (p.name == name && p.version == version) return &p;
    return nullptr;
}
void list(const PartsList& l) {
    for (const ListedPart& p : l.parts) std::printf("  %s %s (%s) %s %s: %s, %s\n", p.name.c_str(), p.version.c_str(), parts_is(p.is), p.licence.c_str(), p.purl.c_str(), p.found[0].first.c_str(), p.found[0].second.c_str());
    for (const std::string& n : l.notes) std::printf("  note: %s\n", n.c_str());
}
PartsList of(const std::string& name, std::string bytes) { return parts_of(*read(name, std::move(bytes)), name, nullptr, {}); }

// A program's bytes, with these texts among them.
std::string program(std::initializer_list<std::string_view> texts) {
    std::string b(64, '\1');
    for (const std::string_view t : texts) b += '\0', b += t, b += '\0';
    return b + std::string(64, '\2');
}

void texts() {
    const PartsList l = of("fw.bin", program({"OpenSSL 1.1.1k  25 Mar 2021", " inflate 1.2.11 Copyright 1995-2017 Mark Adler ", " deflate 1.2.11 Copyright 1995-2017", "Linux version 5.10.63 (someone@somewhere) (gcc 8.4.0)", "U-Boot 2021.07-rc2 (Jul 05 2021)", "*** Booting Zephyr OS build v3.5.0-rc1 ***",
                                               "BusyBox v1.33.1 (2021-08-01 UTC) multi-call binary.", "GCC: (Arm GNU Toolchain 13.2.rel1 (Build arm-13.7)) 13.2.1 20231009", "libcurl/%s", "lwIP/2.1.2 (http://savannah.nongnu.org/projects/lwip)", "1.0.8, 13-Jul-2019", "GNU C Library (Debian GLIBC 2.36-9) stable release version 2.36.",
                                               "/root/.cargo/registry/src/index.crates.io-6f17d22bba15001f/serde_json-1.0.108/src/de.rs", "/rustc/registry/src/x/no-version/a.rs", "Lua 5.4", "expat_2.5.0"}));
    const auto has = [&](const char* name, const char* version, const char* how) {
        const ListedPart* const p = one(l, name, version);
        check(std::string(name) + " " + version, p && p->found[0].first == "fw.bin" && p->found[0].second.find(how) != std::string::npos);
        return p;
    };
    const ListedPart* const ssl = has("OpenSSL", "1.1.1k", "text");
    check("its names for a database", ssl && ssl->purl == "pkg:generic/openssl@1.1.1k" && ssl->cpe == "cpe:2.3:a:openssl:openssl:1.1.1k:*:*:*:*:*:*:*");
    has("zlib", "1.2.11", "text"), has("Zephyr", "3.5.0-rc1", "text"), has("BusyBox", "1.33.1", "text"), has("U-Boot", "2021.07-rc2", "text"), has("lwIP", "2.1.2", "text"), has("bzip2", "1.0.8", "text"), has("GNU C Library", "2.36", "text"), has("Expat", "2.5.0", "text");
    const ListedPart* const os = has("Linux", "5.10.63", "text");
    check("Linux is an operating system", os && os->is == ListedPart::kSystem && os->cpe.starts_with("cpe:2.3:o:linux:linux_kernel:5.10.63:"));
    const ListedPart* const gcc = has("GCC", "13.2.1", "compiler");
    check("GCC is a tool", gcc && gcc->is == ListedPart::kTool);
    const ListedPart* const crate = has("serde_json", "1.0.108", "path");
    check("a crate", crate && crate->purl == "pkg:cargo/serde_json@1.0.108");
    if (l.parts.size() != 12) ++failed, std::printf("FAIL %zu parts, not 12\n", l.parts.size()), list(l);
    std::string all;
    for (const ListedPart& p : l.parts)
        for (const auto& f : p.found) all += f.first + f.second + p.version;
    check("nothing of who built it", all.find("someone") == std::string::npos && all.find("/root") == std::string::npos);
    check("a file with nothing", of("x.bin", std::string(5000, '\0')).parts.empty());
}

std::string varint(std::string_view s) {
    std::string out;
    for (size_t n = s.size();; n >>= 7) {
        out += static_cast<char>((n & 0x7F) | (n > 0x7F ? 0x80 : 0));
        if (n <= 0x7F) return out + std::string(s);
    }
}

void languages() {
    const std::string lines = "path\texample.com/tool\nmod\texample.com/tool\t(devel)\t\ndep\tgithub.com/spf13/cobra\tv1.8.0\th1:7aJaZx1B85qltLMc546zn58BxxfZdR/W22ej9CFoEf0=\ndep\tgolang.org/x/sys\tv0.15.0\th1:h48lPFYpsTvQJZF4EKyI4aLHaev3CxivZmv7yZig9pc=\nbuild\tGOOS=linux\n";
    const std::string go = std::string("\xFF Go buildinf:") + "\x08\x02" + std::string(16, '\0') + varint("go1.21.5") + varint(std::string(16, 'x') + lines + std::string(16, 'y'));
    PartsList l = of("tool", program({go}));
    check("Go's modules", one(l, "github.com/spf13/cobra", "v1.8.0") && one(l, "github.com/spf13/cobra", "v1.8.0")->purl == "pkg:golang/github.com/spf13/cobra@v1.8.0" && one(l, "golang.org/x/sys", "v0.15.0") && one(l, "Go", "1.21.5") && one(l, "example.com/tool", ""));

    std::string app(256, '\0');
    const auto put = [&](size_t at, std::string_view s) { app.replace(at, s.size(), s); };
    put(0, "\x32\x54\xCD\xAB"), put(16, "2.4.1"), put(48, "thermostat"), put(112, "v5.1.2");
    l = of("app.bin", program({}) + app);
    check("an ESP32's application", one(l, "thermostat", "2.4.1") && one(l, "ESP-IDF", "5.1.2") && one(l, "ESP-IDF", "5.1.2")->purl == "pkg:github/espressif/esp-idf@v5.1.2");

    // cargo auditable's section, a package note and functions' names, in a
    // model made here (a compiler for each is not).
    BinFile f;
    f.kind = "executable";
    const std::string json = R"({"packages":[{"name":"adler","version":"1.0.2","source":"crates.io"},{"name":"mine","version":"0.1.0","source":"local","root":true},{"name":"cc","version":"1.0.0","source":"crates.io","kind":"build"}]})";
    std::string packed(compressBound(json.size()), '\0');
    uLongf n = packed.size();
    compress(reinterpret_cast<Bytef*>(packed.data()), &n, reinterpret_cast<const Bytef*>(json.data()), json.size());
    const std::string note = std::string("\4\0\0\0\x60\0\0\0\x7E\x1A\xFE\xCA"
                                         "FDO\0"sv) +
                             R"({"type":"rpm","os":"fedora","name":"hello","version":"2.12-1.fc39","architecture":"x86_64"})" + std::string(4, '\0');
    const std::string version("3.44.0\0"sv);
    f.sections.resize(3);
    f.sections[0].name = ".dep-v0", f.sections[0].bytes = std::string_view(packed).substr(0, n);
    f.sections[1].name = ".note.package", f.sections[1].bytes = note;
    f.sections[2].name = ".rodata", f.sections[2].bytes = version, f.sections[2].addr = 0x1000;
    for (const auto& [name, needed] : {std::pair{"vTaskSwitchContext", false}, {"inflateInit2_", true}, {"sqlite3_open", false}, {"sqlite3_version", false}}) {
        BinSymbol s;
        s.name = name, s.needed = needed, s.section = needed ? ~0u : 2, s.addr = 0x1000;
        f.symbols.push_back(s), f.shown.push_back("");
    }
    f.needs.push_back({"/usr/lib/libz.so.1", "", "weak"});
    // (And a map of it: a compiler's own library by its name, another by its file's.)
    SizeTree map;
    map.nodes.resize(1);
    for (const char* object : {"/opt/x/libc_nano.a(lib_a-printf.o)", "libdriver.a(spi.o)", "libdriver.a(i2c.o)", "main.o"}) {
        SizeNode o;
        o.name = object, o.kind = SizeNode::kObject, o.size = 4;
        map.add(0, o);
    }
    l = parts_of(f, "app", &map, {});
    check("cargo auditable's list", one(l, "adler", "1.0.2") && !one(l, "adler", "1.0.2")->purl.empty() && one(l, "mine", "0.1.0") && one(l, "mine", "0.1.0")->purl.empty() && !one(l, "cc", "1.0.0"));
    check("a package note", one(l, "hello", "2.12-1.fc39") && one(l, "hello", "2.12-1.fc39")->purl == "pkg:rpm/fedora/hello@2.12-1.fc39");
    check("its functions", one(l, "FreeRTOS", "") && !one(l, "zlib", "") && one(l, "SQLite", "3.44.0"));
    check("what it asks for", one(l, "libz.so.1", "") && one(l, "libz.so.1", "")->shared);
    check("the map's libraries", one(l, "newlib", "") && one(l, "libdriver.a", "") && std::ranges::count(l.parts, std::string("libdriver.a"), &ListedPart::name) == 1);
    if (failed) list(l);
}

Archive folder(std::initializer_list<std::pair<const char*, std::string>> files) {
    Archive a;
    a.kind = "test";
    auto held = std::make_shared<std::vector<std::string>>();
    for (const auto& [path, text] : files) {
        ArchiveEntry e;
        e.path = path, e.at = held->size(), e.size = text.size();
        held->push_back(text), a.entries.push_back(e);
    }
    a.take = [held](const ArchiveEntry& e, std::string* out, std::string*) { return *out = (*held)[static_cast<size_t>(e.at)], true; };
    return a;
}

void packages() {
    PartsList l;
    parts_packages(folder({{"etc/os-release", "PRETTY_NAME=\"Debian\"\nNAME=\"Debian GNU/Linux\"\nVERSION_ID=\"12\"\nID=debian\n"},
                           {"var/lib/dpkg/status", "Package: libc6\nStatus: install ok installed\nMaintainer: GNU Libc Maintainers <x@y>\nArchitecture: amd64\nVersion: 2.36-9+deb12u4\nDescription: a library\n of many lines\n Version: 9\n\nPackage: gone\nStatus: deinstall ok config-files\nVersion: 1.0\n"},
                           {"usr/lib/python3/dist-packages/ruamel_yaml-0.17.dist-info/METADATA", "Metadata-Version: 2.1\nName: ruamel_yaml\nVersion: 0.17\nLicense: MIT license\n\nName: not this\nVersion: 3\n"},
                           {"srv/node_modules/@types/node/package.json", R"({"name":"@types/node","version":"20.1.0","license":"MIT"})"},
                           {"srv/node_modules/left-pad/package.json", R"({"name":"left-pad","version":"1.3.0","license":{"type":"WTFPL"}})"},
                           {"srv/node_modules/left-pad/test/package.json", R"({"name":"test","version":"9.9.9"})"},
                           {"var/lib/rpm/rpmdb.sqlite", "SQLite format 3"}}),
                   "root", &l, {});
    check("dpkg's", one(l, "libc6", "2.36-9+deb12u4") && one(l, "libc6", "2.36-9+deb12u4")->purl == "pkg:deb/debian/libc6@2.36-9%2Bdeb12u4?arch=amd64" && one(l, "libc6", "2.36-9+deb12u4")->found[0].first == "root/var/lib/dpkg/status" && !one(l, "gone", "1.0"));
    check("Python's", one(l, "ruamel_yaml", "0.17") && one(l, "ruamel_yaml", "0.17")->purl == "pkg:pypi/ruamel-yaml@0.17");
    check("npm's", one(l, "@types/node", "20.1.0") && one(l, "@types/node", "20.1.0")->purl == "pkg:npm/%40types/node@20.1.0" && one(l, "left-pad", "1.3.0") && one(l, "left-pad", "1.3.0")->licence == "WTFPL" && !one(l, "test", "9.9.9"));
    check("the system", one(l, "Debian GNU/Linux", "12") && one(l, "Debian GNU/Linux", "12")->is == ListedPart::kSystem);
    check("a database not read is said", l.notes.size() == 1 && l.notes[0].find("RPM") != std::string::npos);
    if (failed) list(l);
    PartsList o;
    parts_packages(folder({{"./usr/lib/opkg/status", "Package: dropbear\nVersion: 2022.82-2\nStatus: install user installed\nArchitecture: mipsel_24kc\n"}, {"META-INF/maven/org.slf4j/slf4j-api/pom.properties", "#Created\nartifactId=slf4j-api\ngroupId=org.slf4j\nversion=2.0.9\n"}}), "r", &o, {});
    check("opkg's and Maven's", one(o, "dropbear", "2022.82-2") && one(o, "slf4j-api", "2.0.9") && one(o, "slf4j-api", "2.0.9")->purl == "pkg:maven/org.slf4j/slf4j-api@2.0.9");
}

// Down to the files of an image in an image, in every filesystem that can
// hold them (tests/nest's, made by the real tools).
void nested(const std::string& out) {
    for (const char* name : {"root-gzip.squashfs", "root-xz.squashfs", "root-zstd.squashfs", "root.ext4.xz", "root.fat32.xz", "root.littlefs.xz", "root.cpio.gz", "root.tar.bz2", "root.zip", "router.bin"}) {
        const PartsList l = of(name, file(std::string("nest/") + name));
        const ListedPart* const p = one(l, "musl", "1.2.4-r2");
        const bool ok = p && p->purl == "pkg:apk/testlinux/musl@1.2.4-r2?arch=armv7" && p->licence == "MIT" && p->found[0].first.ends_with("lib/apk/db/installed") && one(l, "busybox", "1.36.1-r5") && one(l, "Test Linux", "4.2") && one(l, "BusyBox", "1.36.1");
        check(std::string("the packages in ") + name, ok);
        if (!ok) list(l);
        if (std::string_view(name) != "router.bin" || out.empty()) continue;
        std::ofstream(out + "/parts.spdx.json") << parts_spdx(l, "2026-01-02T03:04:05Z", "1.2.3");
        std::ofstream(out + "/parts.cdx.json") << parts_cyclonedx(l, "2026-01-02T03:04:05Z", "1.2.3");
    }
}

void written(const std::string& out) {
    for (const char* t : {"MIT", "MIT OR Apache-2.0", "(MIT AND Zlib) OR GPL-2.0-only", "GPL-3.0-or-later WITH GCC-exception-3.1"}) check(std::string("a licence: ") + t, parts_spdx_licence(t));
    for (const char* t : {"", "MIT license", "GPL", "MIT OR", "(MIT", "MIT)", "MIT Zlib", "MIT WITH Zlib"}) check(std::string("not a licence: ") + t, !parts_spdx_licence(t));
    PartsList l;
    l.name = "fw \"1\".bin", l.kind = "firmware image", l.sha256 = std::string(64, 'a');
    l.notes = {"x was not opened"};
    ListedPart a;
    a.name = "zlib", a.version = "1.2.11", a.licence = "Zlib", a.purl = "pkg:generic/zlib@1.2.11", a.cpe = "cpe:2.3:a:zlib:zlib:1.2.11:*:*:*:*:*:*:*", a.found = {{"fw/bin/a", "text"}};
    ListedPart b;
    b.name = "GCC", b.version = "13.2.1", b.is = ListedPart::kTool, b.licence = "as is", b.found = {{"fw", "text"}};
    ListedPart c;
    c.name = "libm.so.6", c.shared = true, c.found = {{"fw", "asked for"}};
    parts_add(&l, a), parts_add(&l, b), parts_add(&l, c);
    a.version = "", a.found = {{"fw/bin/b", "a function"}};
    parts_add(&l, a);
    a.version = "1.3";
    parts_add(&l, a);
    check("one part found twice, and another version", l.parts.size() == 4 && l.parts[0].found.size() == 2);
    if (!out.empty()) {
        std::ofstream(out + "/odd.spdx.json") << parts_spdx(l, "2026-01-02T03:04:05Z", "1.2.3");
        std::ofstream(out + "/odd.cdx.json") << parts_cyclonedx(l, "2026-01-02T03:04:05Z", "1.2.3");
    }
    json::Doc d;
    check("SPDX is JSON", d.parse(parts_spdx(l, "2026-01-02T03:04:05Z", "1.2.3")));
    json::Value r = d.root();
    check("SPDX's head", r["spdxVersion"].str() == "SPDX-2.3" && r["name"].str() == "fw \"1\".bin" && r["creationInfo"]["creators"].at(0).str() == "Tool: blit-1.2.3" && r["creationInfo"]["created"].str() == "2026-01-02T03:04:05Z");
    check("SPDX's packages", r["packages"].size() == 5 && r["packages"].at(0)["checksums"].at(0)["checksumValue"].str() == l.sha256 && r["packages"].at(1)["versionInfo"].str() == "1.2.11" && r["packages"].at(1)["licenseDeclared"].str() == "Zlib" && r["packages"].at(1)["externalRefs"].size() == 2 &&
                                 r["packages"].at(2)["licenseDeclared"].str() == "NOASSERTION" && r["packages"].at(2)["licenseComments"].str().find("as is") != std::string_view::npos && !r["packages"].at(3)["versionInfo"].exists());
    std::string how;
    for (const json::Value v : r["relationships"]) how += std::string(v["relationshipType"].str()) + " ";
    check("SPDX's relationships", how == "DESCRIBES CONTAINS BUILD_TOOL_OF DYNAMIC_LINK CONTAINS ");
    check("CycloneDX is JSON", d.parse(parts_cyclonedx(l, "2026-01-02T03:04:05Z", "1.2.3")));
    r = d.root();
    check("CycloneDX's head", r["bomFormat"].str() == "CycloneDX" && r["specVersion"].str() == "1.5" && r["serialNumber"].str().size() == 45 && r["metadata"]["component"]["type"].str() == "firmware" && r["metadata"]["tools"]["components"].at(0)["name"].str() == "blit");
    check("CycloneDX's components", r["components"].size() == 4 && r["components"].at(0)["licenses"].at(0)["license"]["id"].str() == "Zlib" && r["components"].at(0)["evidence"]["occurrences"].size() == 2 && r["components"].at(1)["licenses"].at(0)["license"]["name"].str() == "as is" && r["components"].at(1)["scope"].str() == "excluded" && r["dependencies"].at(0)["dependsOn"].size() == 3);
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests";
    texts();
    languages();
    packages();
    nested(argc > 2 ? argv[2] : "");
    written(argc > 2 ? argv[2] : "");
    if (!failed) std::printf("partslist: ok\n");
    return failed != 0;
}
