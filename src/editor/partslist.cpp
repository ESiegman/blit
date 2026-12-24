// What a build is made of, read from its bytes (partslist.hpp).
#include "partslist.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <functional>
#include <map>

#include "binfile.hpp"
#include "json.hpp"
#include "nest.hpp"
#include "sign.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;
using P = ListedPart;

// A part as the tables have it.
struct Known {
    const char* name;
    P::Is is;
    const char* licence;
    const char* maker;    // the CPE's vendor and product ("openssl:openssl"; "": it has none)
};
constexpr Known kOpenssl{"OpenSSL", P::kLibrary, "", "openssl:openssl"}, kZlib{"zlib", P::kLibrary, "Zlib", "zlib:zlib"}, kMbedtls{"Mbed TLS", P::kLibrary, "Apache-2.0 OR GPL-2.0-or-later", "arm:mbed_tls"},
    kLwip{"lwIP", P::kLibrary, "BSD-3-Clause", "lwip_project:lwip"}, kSqlite{"SQLite", P::kLibrary, "blessing", "sqlite:sqlite"}, kFreertos{"FreeRTOS", P::kSystem, "MIT", "amazon:freertos"}, kZephyr{"Zephyr", P::kSystem, "Apache-2.0", "zephyrproject:zephyr"},
    kThreadx{"ThreadX", P::kSystem, "MIT", ""}, kLvgl{"LVGL", P::kLibrary, "MIT", ""}, kLinux{"Linux", P::kSystem, "GPL-2.0-only", "linux:linux_kernel"};

// The text each leaves in a program: its version comes right after `text`.
struct TextRow {
    std::string_view text;
    Known part;
    std::string_view then = "";     // what is right after the version ("": anything)
    std::string_view fixed = "";    // the version itself, where the text has it already
};
constexpr TextRow kTexts[] = {
    {"OpenSSL ", kOpenssl, " "},
    {"BoringSSL", {"BoringSSL", P::kLibrary, "", ""}, "", "-"},
    {"wolfSSL ", {"wolfSSL", P::kLibrary, "GPL-2.0-or-later", "wolfssl:wolfssl"}},
    {"mbed TLS ", kMbedtls},
    {"Mbed TLS ", kMbedtls},
    {"GnuTLS ", {"GnuTLS", P::kLibrary, "LGPL-2.1-or-later", "gnu:gnutls"}},
    {" inflate ", kZlib, " Copyright"},
    {" deflate ", kZlib, " Copyright"},
    {"1.0.6, 6-Sept-2010", {"bzip2", P::kLibrary, "bzip2-1.0.6", "bzip:bzip2"}, "", "1.0.6"},
    {"1.0.8, 13-Jul-2019", {"bzip2", P::kLibrary, "bzip2-1.0.6", "bzip:bzip2"}, "", "1.0.8"},
    {"libcurl/", {"curl", P::kLibrary, "curl", "haxx:curl"}},
    {"nghttp2/", {"nghttp2", P::kLibrary, "MIT", "nghttp2:nghttp2"}},
    {"libssh2_", {"libssh2", P::kLibrary, "BSD-3-Clause", "libssh2:libssh2"}},
    {"libssh_", {"libssh", P::kLibrary, "LGPL-2.1-or-later", "libssh:libssh"}},
    {"libpng version ", {"libpng", P::kLibrary, "libpng-2.0", "libpng:libpng"}},
    {"libjpeg-turbo version ", {"libjpeg-turbo", P::kLibrary, "IJG AND BSD-3-Clause AND Zlib", "libjpeg-turbo:libjpeg-turbo"}},
    {"expat_", {"Expat", P::kLibrary, "MIT", "libexpat_project:libexpat"}},
    {"$LuaVersion: Lua ", {"Lua", P::kLibrary, "MIT", "lua:lua"}},
    {"lwIP/", kLwip},
    {"FFmpeg version ", {"FFmpeg", P::kLibrary, "LGPL-2.1-or-later", "ffmpeg:ffmpeg"}},
    {"Mongoose/", {"Mongoose", P::kLibrary, "GPL-2.0-only", "cesanta:mongoose"}},
    {"CivetWeb V", {"CivetWeb", P::kLibrary, "MIT", "civetweb_project:civetweb"}},
    {"GNU C Library (", {"GNU C Library", P::kLibrary, "LGPL-2.1-or-later", "gnu:glibc"}, "", "stable release version "},
    {"musl libc (", {"musl", P::kLibrary, "MIT", "musl-libc:musl"}, "", "-"},
    {"Linux version ", kLinux, " "},
    {"U-Boot ", {"U-Boot", P::kFirmware, "GPL-2.0-or-later", "denx:u-boot"}, " "},
    {"*** Booting Zephyr OS build ", kZephyr},
    {"*** Booting nRF Connect SDK ", {"nRF Connect SDK", P::kSystem, "", ""}},
    {"*** Using Zephyr OS ", kZephyr},
    {"FreeRTOS Kernel V", kFreertos},
    {"NuttX-", {"NuttX", P::kSystem, "Apache-2.0", "apache:nuttx"}},
    {"MicroPython v", {"MicroPython", P::kApplication, "MIT", "micropython:micropython"}},
    {"BusyBox v", {"BusyBox", P::kApplication, "GPL-2.0-only", "busybox:busybox"}, " "},
    {"dropbear_", {"Dropbear", P::kApplication, "MIT", "dropbear_ssh_project:dropbear_ssh"}},
    {"OpenSSH_", {"OpenSSH", P::kApplication, "BSD-3-Clause", "openbsd:openssh"}},
    {"nginx/", {"nginx", P::kApplication, "BSD-2-Clause", "f5:nginx"}},
    {"lighttpd/", {"lighttpd", P::kApplication, "BSD-3-Clause", "lighttpd:lighttpd"}},
    {"dnsmasq-", {"dnsmasq", P::kApplication, "GPL-2.0-only OR GPL-3.0-only", "thekelleys:dnsmasq"}},
    {"hostapd v", {"hostapd", P::kApplication, "BSD-3-Clause", "w1.fi:hostapd"}},
    {"wpa_supplicant v", {"wpa_supplicant", P::kApplication, "BSD-3-Clause", "w1.fi:wpa_supplicant"}},
    {"GCC: (", {"GCC", P::kTool, "GPL-3.0-or-later WITH GCC-exception-3.1", "gnu:gcc"}, "", ") "},
    {"clang version ", {"Clang", P::kTool, "Apache-2.0 WITH LLVM-exception", "llvm:clang"}},
    {"Linker: ", {"LLD", P::kTool, "Apache-2.0 WITH LLVM-exception", ""}, "", "LLD "},
    {"rustc version ", {"rustc", P::kTool, "MIT OR Apache-2.0", "rust-lang:rust"}},
};

// A function only it defines: that it is in, where nothing says its version.
struct NameRow {
    std::string_view symbol;
    Known part;
    std::string_view version = "";  // a symbol whose bytes are its version's text
};
constexpr NameRow kNames[] = {
    {"SSL_CTX_new", kOpenssl},
    {"mbedtls_ssl_handshake", kMbedtls},
    {"inflateInit2_", kZlib},
    {"sqlite3_open", kSqlite, "sqlite3_version"},
    {"tcp_slowtmr", kLwip},
    {"vTaskSwitchContext", kFreertos},
    {"_tx_thread_create", kThreadx},
    {"z_impl_k_thread_create", kZephyr},
    {"f_mount", {"FatFs", P::kLibrary, "", ""}},
    {"lfs_mount", {"littlefs", P::kLibrary, "BSD-3-Clause", "littlefs_project:littlefs"}},
    {"tusb_init", {"TinyUSB", P::kLibrary, "MIT", "tinyusb:tinyusb"}},
    {"ble_hs_init", {"NimBLE", P::kLibrary, "Apache-2.0", "apache:nimble"}},
    {"btstack_run_loop_execute", {"BTstack", P::kLibrary, "", ""}},
    {"HAL_IncTick", {"STM32 HAL", P::kLibrary, "BSD-3-Clause", ""}},
    {"nrfx_get_irq_number", {"nrfx", P::kLibrary, "BSD-3-Clause", ""}},
    {"arm_cfft_f32", {"CMSIS-DSP", P::kLibrary, "Apache-2.0", ""}},
    {"lv_init", kLvgl},
    {"cJSON_Parse", {"cJSON", P::kLibrary, "MIT", "davegamble:cjson"}},
    {"pb_decode", {"nanopb", P::kLibrary, "Zlib", "nanopb_project:nanopb"}},
    {"XML_ParserCreate", {"Expat", P::kLibrary, "MIT", "libexpat_project:libexpat"}},
    {"boot_go", {"MCUboot", P::kFirmware, "Apache-2.0", "mcuboot:mcuboot"}},
};

// The libraries a compiler brings, by their archives.
struct ArchiveRow {
    std::string_view file;
    Known part;
};
constexpr Known kNewlib{"newlib", P::kLibrary, "", "newlib_project:newlib"}, kGccRuntime{"GCC's runtime library", P::kLibrary, "GPL-3.0-or-later WITH GCC-exception-3.1", ""}, kLibstdcxx{"libstdc++", P::kLibrary, "GPL-3.0-or-later WITH GCC-exception-3.1", ""},
    kCompilerRt{"compiler-rt", P::kLibrary, "Apache-2.0 WITH LLVM-exception", ""};
constexpr ArchiveRow kArchives[] = {
    {"libc_nano.a", kNewlib}, {"libg_nano.a", kNewlib}, {"libnosys.a", kNewlib}, {"librdimon.a", kNewlib}, {"libgcc.a", kGccRuntime}, {"libgcc_eh.a", kGccRuntime}, {"libstdc++.a", kLibstdcxx}, {"libstdc++_nano.a", kLibstdcxx}, {"libsupc++.a", kLibstdcxx}, {"libsupc++_nano.a", kLibstdcxx}, {"libclang_rt.builtins.a", kCompilerRt}, {"libclang_rt.builtins-armv7m.a", kCompilerRt}, {"libpicolibc.a", {"picolibc", P::kLibrary, "BSD-3-Clause", ""}},
};

P part_of(const Known& k, std::string version) {
    P p;
    p.name = k.name, p.is = k.is, p.licence = k.licence;
    p.version = std::move(version);
    std::string id = str_lower(k.name);
    std::ranges::replace(id, ' ', '-');
    if (!p.version.empty()) p.purl = parts_purl("generic", "", id, p.version);
    if (*k.maker && !p.version.empty()) p.cpe = std::string(k.is == P::kSystem ? "cpe:2.3:o:" : "cpe:2.3:a:") + k.maker + ":";
    if (!p.cpe.empty()) {
        for (const char c : p.version) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') p.cpe += '\\';
            p.cpe += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        p.cpe += ":*:*:*:*:*:*:*";
    }
    return p;
}

// A version from the front of a text: digits with a point, and what of
// letters, digits and -+._~ is with them ("" none is there: a format
// string's %s, a sentence).
std::string version_at(std::string_view t) {
    if (t.starts_with('v') || t.starts_with('V')) t.remove_prefix(1);
    size_t n = 0;
    while (n < t.size() && n < 60 && (std::isalnum(static_cast<unsigned char>(t[n])) || (n && std::string_view(".-_+~").find(t[n]) != std::string_view::npos))) ++n;
    while (n && std::string_view(".-_+~").find(t[n - 1]) != std::string_view::npos) --n;
    t = t.substr(0, n);
    if (t.empty() || !std::isdigit(static_cast<unsigned char>(t[0]))) return {};
    const size_t dot = t.find('.');
    return dot == std::string_view::npos || dot + 1 >= t.size() || !std::isdigit(static_cast<unsigned char>(t[dot + 1])) ? std::string() : std::string(t);
}

// How much is unpacked, and how deep.
constexpr u64 kMostBytes = u64{2} << 30;
constexpr int kMostDeep = 5;

struct Reader {
    PartsList* list;
    std::stop_token stop;
    u64 unpacked = 0;
    bool told = false;

    void add(P p, const std::string& in, std::string how) {
        p.found.push_back({in, std::move(how)});
        parts_add(list, std::move(p));
    }

    // The texts the table has, wherever they are.
    void texts(std::string_view b, const std::string& in) {
        // (Told by their first two bytes, so that each byte is looked at once.)
        static const std::vector<u8> starts = [] {
            std::vector<u8> s(65536);
            for (const TextRow& r : kTexts) s[static_cast<u8>(r.text[0]) | static_cast<size_t>(static_cast<u8>(r.text[1])) << 8] = 1;
            for (const std::string_view more : {"\x32\x54\xCD\xAB"sv, "\xFF Go"sv, "/r"sv}) s[static_cast<u8>(more[0]) | static_cast<size_t>(static_cast<u8>(more[1])) << 8] = 1;
            return s;
        }();
        for (size_t i = 0; i + 2 <= b.size(); ++i) {
            if (!(i & 0xFFFFF) && stop.stop_requested()) return;
            if (!starts[static_cast<u8>(b[i]) | static_cast<size_t>(static_cast<u8>(b[i + 1])) << 8]) continue;
            const std::string_view t = b.substr(i);
            for (const TextRow& r : kTexts)
                if (t.starts_with(r.text)) text(r, t.substr(r.text.size(), 200), in);
            if (t.starts_with("\x32\x54\xCD\xAB")) esp_app(t, in);
            else if (t.starts_with("\xFF Go buildinf:")) go(t, in);
            else if (t.starts_with("/registry/src/")) crate(t.substr(14, 200), in);
        }
    }

    void text(const TextRow& r, std::string_view after, const std::string& in) {
        const std::string_view line = after.substr(0, after.find_first_of("\0\n"sv));
        if (r.fixed == "-") return add(part_of(r.part, ""), in, "a text it leaves in a program");
        if (!r.fixed.empty() && std::isdigit(static_cast<unsigned char>(r.fixed[0]))) return add(part_of(r.part, std::string(r.fixed)), in, "a text it leaves in a program");
        std::string_view at = line;
        if (!r.fixed.empty()) {  // (further on in the line: the last of them)
            const size_t p = line.rfind(r.fixed);
            if (p == std::string_view::npos) return;
            at = line.substr(p + r.fixed.size());
        }
        const std::string v = version_at(at);
        if (v.empty()) return;
        if (!r.then.empty()) {
            const size_t end = at.find(v) + v.size();
            if (!at.substr(end).starts_with(r.then)) return;
        }
        add(part_of(r.part, v), in, r.part.is == P::kTool ? "what the compiler says of itself" : "a text it leaves in a program");
    }

    // esp_app_desc_t: the project, its version, ESP-IDF's.
    void esp_app(std::string_view t, const std::string& in) {
        if (t.size() < 256) return;
        const auto field = [&](size_t at) { return nest_plain(t.substr(at, 32), 32); };
        const std::string project = field(48), idf = field(112);
        // (Four bytes that are its mark by chance: what it keeps for later is
        // not zeros, or its names are not names.)
        const auto name = [](const std::string& s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c > ' ' && c < 0x7F; }); };
        if (!name(project) || !name(idf) || t[47] || t.substr(8, 8) != std::string_view("\0\0\0\0\0\0\0\0", 8)) return;
        P app;
        app.name = project, app.version = field(16), app.is = P::kFirmware;
        add(std::move(app), in, "the application's own description");
        P p;
        p.name = "ESP-IDF", p.is = P::kSystem, p.licence = "Apache-2.0";
        p.version = idf.starts_with('v') ? idf.substr(1) : idf;
        p.purl = parts_purl("github", "espressif", "esp-idf", idf), p.cpe = part_of({"", P::kApplication, "", "espressif:esp-idf"}, p.version).cpe;
        add(std::move(p), in, "the application's own description");
    }

    // Go's build information (runtime/debug's), as Go 1.18 and later keep it:
    // the compiler's version and the module lines, each with its length.
    void go(std::string_view t, const std::string& in) {
        if (t.size() < 34 || !(static_cast<u8>(t[15]) & 2)) return;
        t.remove_prefix(32);
        const auto next = [&]() -> std::string_view {
            u64 n = 0;
            for (u32 shift = 0; !t.empty() && shift < 35; shift += 7) {
                const u8 c = static_cast<u8>(t[0]);
                t.remove_prefix(1);
                n |= u64{c & 0x7Fu} << shift;
                if (!(c & 0x80)) break;
            }
            const std::string_view s = t.substr(0, static_cast<size_t>(std::min<u64>(n, t.size())));
            t.remove_prefix(s.size());
            return s;
        };
        const std::string_view compiler = next();
        std::string_view modules = next();
        if (!compiler.starts_with("go")) return;
        P tool = part_of({"Go", P::kLibrary, "BSD-3-Clause", "golang:go"}, std::string(compiler.substr(2, compiler.find(' ') - 2)));
        tool.purl = parts_purl("golang", "", "stdlib", tool.version);
        add(std::move(tool), in, "Go's build information");
        if (modules.size() > 32) modules = modules.substr(16, modules.size() - 32);
        for (const std::string_view line : str_split(modules, '\n')) {
            const std::vector<std::string_view> cells = str_split(line, '\t');
            if (cells.size() < 3 || (cells[0] != "mod" && cells[0] != "dep" && cells[0] != "=>")) continue;
            P p;
            p.name = cells[1], p.version = cells[2] == "(devel)" ? "" : cells[2];
            p.is = cells[0] == "mod" ? P::kApplication : P::kLibrary;
            const size_t slash = p.name.rfind('/');
            p.purl = slash == std::string::npos ? parts_purl("golang", "", p.name, p.version) : parts_purl("golang", std::string_view(p.name).substr(0, slash), std::string_view(p.name).substr(slash + 1), p.version);
            add(std::move(p), in, cells[0] == "=>" ? "Go's build information, in another's place" : "Go's build information");
        }
    }

    void cargo(std::string name, std::string version, const std::string& in, std::string how, bool ours = true) {
        P p;
        p.name = std::move(name), p.version = std::move(version);
        if (ours) p.purl = parts_purl("cargo", "", p.name, p.version);
        add(std::move(p), in, std::move(how));
    }
    // A crate's source file, as a panic's message has it:
    // "index.crates.io-6f17d22bba15001f/serde-1.0.190/src/de.rs".
    void crate(std::string_view t, const std::string& in) {
        const size_t slash = t.find('/');
        if (slash == std::string_view::npos || slash > 80) return;
        t = t.substr(slash + 1);
        t = t.substr(0, t.find('/'));
        for (size_t i = 1; i + 1 < t.size(); ++i)
            if (t[i] == '-' && std::isdigit(static_cast<unsigned char>(t[i + 1])) && !version_at(t.substr(i + 1)).empty() && std::ranges::all_of(t.substr(0, i), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; }))
                return cargo(std::string(t.substr(0, i)), version_at(t.substr(i + 1)), in, "a source file's path in it");
    }

    // What a program's own format says: its sections and its symbols.
    void program(const BinFile& f, const std::string& in) {
        for (const BinSection& s : f.sections) {
            if (s.name == ".dep-v0" || s.name.ends_with(",.dep-v0")) {  // (cargo auditable's)
                std::string text, why;
                u64 used = 0;
                json::Doc d;
                if (!unpack_zlib(s.bytes, 64u << 20, &text, &used, &why) || !d.parse(std::move(text))) continue;
                for (const json::Value p : d.root()["packages"]) {
                    const bool build = p["kind"].str() == "build";
                    if (!build) cargo(std::string(p["name"].str()), std::string(p["version"].str()), in, "cargo auditable's list", p["source"].str() == "crates.io");
                }
            } else if (s.name == ".note.package") {  // (systemd's, as Fedora and Debian write it)
                const size_t open = s.bytes.find('{');
                json::Doc d;
                if (open == std::string_view::npos || !d.parse(std::string(s.bytes.substr(open, s.bytes.find('\0', open) - open)))) continue;
                P p;
                p.name = d.root()["name"].str(), p.version = d.root()["version"].str(), p.is = P::kPackage;
                p.purl = parts_purl(d.root()["type"].str(), d.root()["os"].str(), p.name, p.version);
                if (!p.name.empty()) add(std::move(p), in, "its package note");
            }
        }
        // (Asked for each symbol there is: thousands, and twenty names.)
        static const std::map<std::string_view, const NameRow*> names = [] {
            std::map<std::string_view, const NameRow*> m;
            for (const NameRow& r : kNames) m[r.symbol] = &r;
            return m;
        }();
        for (const BinSymbol& s : f.symbols) {
            if (s.needed || s.name.empty()) continue;
            const auto it = names.find(f.prefix && s.name[0] == f.prefix ? s.name.substr(1) : s.name);
            if (it == names.end()) continue;
            std::string version;
            for (const BinSymbol& v : f.symbols)
                if (!it->second->version.empty() && !v.needed && v.section < f.sections.size() && (v.name == it->second->version || (f.prefix && v.name.substr(1) == it->second->version))) {
                    const BinSection& at = f.sections[v.section];
                    if (v.addr >= at.addr && v.addr - at.addr < at.bytes.size()) version = version_at(at.bytes.substr(static_cast<size_t>(v.addr - at.addr), 40));
                }
            add(part_of(it->second->part, version), in, "its function " + std::string(it->first));
        }
    }

    // The libraries a linker map took members of.
    void map(const SizeTree& t, const std::string& in) {
        std::map<std::string, size_t> seen;
        for (u32 i = 1; i < t.nodes.size(); ++i) {
            const SizeNode& n = t.nodes[i];
            const size_t open = n.name.find(".a(");
            if (n.kind != SizeNode::kObject || open == std::string::npos) continue;
            bool kept = true;
            for (u32 up = i; up; up = t.nodes[up].parent) kept = kept && t.nodes[up].kind != SizeNode::kDiscarded;
            if (kept) ++seen[std::string(path_base(std::string_view(n.name).substr(0, open + 2)))];
        }
        for (const auto& [file, n] : seen) {
            const auto row = std::ranges::find(kArchives, std::string_view(file), &ArchiveRow::file);
            P p;
            if (row != std::end(kArchives)) p = part_of(row->part, "");
            else p.name = file;
            add(std::move(p), in, "the linker map: " + file);
        }
    }

    // A program among the bytes: what its symbols and its packages' notes say.
    void elf(std::string_view b, const std::string& in) {
        BinInput one;
        std::string why;
        one.name = in, one.bytes = std::make_shared<const std::string>(b);
        if (const auto p = bin_read(std::move(one), &why)) program(*p, in);
    }

    // Bytes, whatever they are: their texts, and what is inside them.
    void bytes(std::string_view b, std::shared_ptr<const void> held, const std::string& in, int deep) {
        if (stop.stop_requested()) return;
        ++list->files;
        const std::vector<NestFound> found = nest_find(b, stop);
        // (A container's own bytes are left for when it is open: what is
        // stored in it as it is would be found twice.)
        const auto opens = [](const NestFound& f) { return f.kind && f.kind->open && f.size; };
        u64 from = 0;
        for (const NestFound& f : found) {
            if (!opens(f) || f.at < from) continue;
            texts(b.substr(static_cast<size_t>(from), static_cast<size_t>(f.at - from)), in);
            from = f.at + f.size;
        }
        if (from < b.size()) texts(b.substr(static_cast<size_t>(from)), in);
        if (deep && b.starts_with("\x7F" "ELF")) elf(b, in);
        for (const NestFound& f : found) {
            if (stop.stop_requested()) return;
            if (f.kind == &kNestElf) elf(b.substr(static_cast<size_t>(f.at), static_cast<size_t>(f.size)), in);
            if (!opens(f)) continue;
            // (Its name: a partition's, else what it is and where.)
            const bool whole = nest_whole(f, b);
            const std::string name = whole ? in : in + "/" + (f.name.empty() ? std::string(f.kind->name) + " at " + hex_u64(f.at) : f.name);
            if (deep >= kMostDeep) {
                list->notes.push_back(name + " was not opened: it is " + std::to_string(kMostDeep) + " deep");
                continue;
            }
            Archive a;
            std::string why;
            if (!nest_open(f, b, held, std::string(path_base(in)), &a, &why)) {
                list->notes.push_back(name + " was not opened: " + why);
                continue;
            }
            archive(a, name, deep + 1);
        }
    }

    void archive(const Archive& a, const std::string& in, int deep) {
        parts_packages(a, in, list, stop);
        for (const ArchiveEntry& e : a.entries) {
            if (e.dir || !e.link.empty() || e.size < 16) continue;
            if (stop.stop_requested()) return;
            if (unpacked >= kMostBytes) {
                if (!told) list->notes.push_back("only the first 2 GB of what is packed inside were looked through"), told = true;
                return;
            }
            auto held = std::make_shared<std::string>();
            std::string why;
            const std::string name = a.entries.size() == 1 ? in : in + "/" + e.path;
            if (!archive_take(a, e, held.get(), &why)) {
                list->notes.push_back(name + " was not read: " + why);
                continue;
            }
            unpacked += held->size();
            // (Text says what others are, not what it is: a changelog, a licence.)
            if (held->find('\0') == std::string::npos) {
                ++list->files;
                continue;
            }
            bytes(*held, held, name, deep);
        }
    }
};

}  // namespace

const char* parts_is(P::Is is) {
    static constexpr const char* kWords[] = {"library", "system", "firmware", "program", "package", "build tool"};
    return kWords[is];
}

std::string parts_purl(std::string_view type, std::string_view space, std::string_view name, std::string_view version) {
    const auto put = [](std::string_view s, bool path) {
        std::string out;
        for (const char c : s) {
            if (std::isalnum(static_cast<unsigned char>(c)) || std::string_view(".-_~").find(c) != std::string_view::npos || (path && c == '/')) out += c;
            else {
                char hex[4];
                std::snprintf(hex, sizeof hex, "%%%02X", static_cast<u8>(c));
                out += hex;
            }
        }
        return out;
    };
    return "pkg:" + std::string(type) + "/" + (space.empty() ? "" : put(space, true) + "/") + put(name, false) + (version.empty() ? "" : "@" + put(version, false));
}

void parts_add(PartsList* list, P p) {
    if (p.name.empty()) return;
    // (Its name alone says it is the same: OpenSSL found by a function is
    // the OpenSSL whose version a text says; two versions are two parts.)
    P* same = nullptr;
    for (P& q : list->parts)
        if (q.name == p.name && q.is == p.is && q.shared == p.shared && (q.version == p.version || q.version.empty() || p.version.empty())) {
            same = &q;
            if (q.version == p.version) break;
        }
    if (!same) return void(list->parts.push_back(std::move(p)));
    if (same->version.empty() && !p.version.empty()) same->version = p.version, same->purl = p.purl, same->cpe = p.cpe;
    if (same->licence.empty()) same->licence = p.licence;
    if (same->purl.empty()) same->purl = p.purl;
    for (auto& f : p.found)
        if (same->found.size() < 50 && std::ranges::find(same->found, f) == same->found.end()) same->found.push_back(std::move(f));
}

PartsList parts_of(const BinFile& f, const std::string& name, const SizeTree* map, std::stop_token stop) {
    PartsList out;
    out.name = name, out.kind = f.kind;
    if (f.bytes) {
        Sha256 sha;
        sha.add(f.bytes->data(), f.bytes->size());
        uint8_t digest[32];
        sha.done(digest);
        for (const uint8_t b : digest) out.sha256 += hex_u64(b, 2).substr(2);
    }
    Reader r{&out, stop};
    const std::string base(path_base(name));
    for (const BinPiece& p : bin_pieces(f)) r.bytes(p.bytes, nullptr, f.ranges && !p.name.empty() ? base + "/" + p.name : base, 0);
    r.program(f, base);
    if (map) r.map(*map, base);
    for (const BinLibrary& l : f.needs) {
        P p;
        p.name = path_base(l.name), p.shared = true;
        r.add(std::move(p), base, "asked for when it starts" + (l.note.empty() ? "" : " (" + l.note + ")"));
    }
    std::ranges::stable_sort(out.parts, [](const P& a, const P& b) {
        const auto rank = [](const P& p) { return p.is == P::kFirmware ? 0 : p.is == P::kSystem ? 1 : p.is == P::kApplication ? 2 : p.is == P::kLibrary ? (p.shared ? 4 : 3) : p.is == P::kPackage ? 5 : 6; };
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return str_lower(a.name) < str_lower(b.name);
    });
    return out;
}

}  // namespace blit
