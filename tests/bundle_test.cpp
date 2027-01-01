// Debug bundles (bundle.hpp): what must not leave a machine taken out of
// logs, sources, settings, JSON, a program and a stop's variables; a whole
// bundle made of a made-up project and read again; the stop answered for by
// blit's own debug adapter (bundledap.hpp). Every secret here is made up.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <zlib.h>

#include "../src/archive/archive.hpp"
#include "../src/archive/elfunpack.hpp"
#include "base64.hpp"
#include "bundle.hpp"
#include "bundleclean.hpp"
#include "bundledap.hpp"
#include "bundlemake.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "stoprecord.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

namespace {

constexpr const char* kPass = "correct-horse-42";

BundleCleaner cleaner() {
    BundleCleaner c;
    c.home = "/home/casey", c.root = "/work/acme/pump", c.users = {"casey", "Casey Example"}, c.machines = {"bench-7"};
    c.values.insert(kPass);
    return c;
}

std::string log(const char* s) {
    BundleCleaner c = cleaner();
    return c.text(s, CleanAs::kLog);
}
std::string source(const char* s) {
    BundleCleaner c = cleaner();
    return c.text(s, CleanAs::kSource);
}
std::string values(const char* s, CleanAs as) {
    std::set<std::string> v;
    secret_values(s, as, &v);
    std::string out;
    for (const std::string& x : v) out += x + "|";
    return out;
}

// A small 64-bit ELF: a segment that is read only at 0x8000 (`rom`), one
// that is written at 0x20000 (`ram`), .debug_str (packed by zlib) and
// .comment.
std::string elf(const std::string& rom, const std::string& ram, const std::string& debug, bool pack = true) {
    std::string b(64 + 2 * 56, '\0');
    const auto put = [&b](size_t at, int n, u64 v) {
        for (int i = 0; i < n; ++i) b[at + static_cast<size_t>(i)] = static_cast<char>(v >> (8 * i));
    };
    b.replace(0, 7, std::string("\177ELF\2\1\1", 7));
    const size_t rom_at = b.size();
    b += rom;
    const size_t ram_at = b.size();
    b += ram;
    std::string packed(24, '\0');
    packed[0] = 1;  // (zlib)
    for (int i = 0; i < 8; ++i) packed[8 + static_cast<size_t>(i)] = static_cast<char>(debug.size() >> (8 * i));
    packed[16] = 1;
    uLongf n = compressBound(debug.size());
    std::string body(n, '\0');
    compress(reinterpret_cast<Bytef*>(body.data()), &n, reinterpret_cast<const Bytef*>(debug.data()), debug.size());
    packed += body.substr(0, n);
    const std::string& held = pack ? packed : debug;
    const size_t debug_at = b.size();
    b += held;
    const std::string comment("GCC: (made up) 16.1.0\0", 22), names("\0.shstrtab\0.debug_str\0.comment\0", 31);
    const size_t comment_at = b.size();
    b += comment;
    const size_t names_at = b.size();
    b += names;
    b.resize((b.size() + 7) / 8 * 8, '\0');
    const size_t table = b.size();
    b.resize(table + 4 * 64, '\0');
    put(0x20, 8, 64), put(0x28, 8, table), put(0x36, 2, 56), put(0x38, 2, 2), put(0x3A, 2, 64), put(0x3C, 2, 4), put(0x3E, 2, 1);
    const auto segment = [&](size_t i, u32 flags, u64 off, u64 addr, u64 size) { put(64 + i * 56, 4, 1), put(68 + i * 56, 4, flags), put(72 + i * 56, 8, off), put(80 + i * 56, 8, addr), put(96 + i * 56, 8, size), put(104 + i * 56, 8, size); };
    segment(0, 5, rom_at, 0x8000, rom.size()), segment(1, 6, ram_at, 0x20000, ram.size());
    const auto section = [&](size_t i, u32 name, u64 flags, u64 off, u64 size) { put(table + i * 64, 4, name), put(table + i * 64 + 4, 4, 1), put(table + i * 64 + 8, 8, flags), put(table + i * 64 + 0x18, 8, off), put(table + i * 64 + 0x20, 8, size); };
    section(1, 1, 0, names_at, names.size()), section(2, 11, pack ? 0x800 : 0, debug_at, held.size()), section(3, 22, 0, comment_at, comment.size());
    return b;
}

StopVar var(const char* name, const char* value, const char* type = "", std::vector<StopVar> in = {}) { return {name, value, type, name, 0, std::move(in)}; }

StopRecord stop() {
    StopRecord r;
    r.reason = "breakpoint", r.debugger = "gdb", r.thread = 2;
    StopFrame read{"read_sensor", "/work/acme/pump/src/main.c", {}, 7, 0x8004, {}};
    read.scopes.push_back({"Locals", "locals",
                           {var("count", "3", "int"), var("wifi_pass", "0x8010 \"correct-horse-42\"", "char *"), var("copy", "\"join correct-horse-42 now\"", "char [32]", {var("[0]", "106 'j'"), var("[1]", "111 'o'")}),
                            var("rx", "{...}", "u8 [16]",
                                {var("[0]", "0x63"), var("[1]", "0x6f"), var("[2]", "0x72"), var("[3]", "0x72"), var("[4]", "0x65"), var("[5]", "0x63"), var("[6]", "0x74"), var("[7]", "0x2d"), var("[8]", "0x68"), var("[9]", "0x6f"),
                                 var("[10]", "0x72"), var("[11]", "0x73"), var("[12]", "0x65"), var("[13]", "0x2d"), var("[14]", "0x34"), var("[15]", "0x32")}),
                            var("cfg", "{...}", "struct cfg", {var("aes_key", "{0x2b, 0x7e, 0x15, 0x16}", "u8 [4]"), var("retries", "5", "int")}), var("log", "0x9000 \"/home/casey/x.log\"", "char *")}});
    read.scopes.push_back({"Registers", "registers", {var("r0", "0x72726f63"), var("r1", "0x3"), var("pc", "0x8004")}});
    StopFrame top{"main", "/work/acme/pump/src/main.c", {}, 12, 0x8020, {}}, lib{"start_thread", "/usr/src/libc/start.c", {}, 90, 0x7000, {}};
    r.threads.push_back({2, "sensor", {read, top, lib}, false});
    r.threads.push_back({1, "idle", {lib}, true});
    return r;
}

std::string ask(BundleSession& s, const std::string& command, const std::string& args) {
    json::Doc doc;
    if (!doc.parse("{\"seq\":1,\"type\":\"request\",\"command\":\"" + command + "\",\"arguments\":" + args + "}")) return "no JSON";
    std::string out;
    for (const std::string& m : s.request(doc.root())) out += (out.empty() ? "" : "\n") + m;
    return out;
}
std::string body(const std::string& message) {
    const size_t at = message.find(",\"body\":");
    return at == std::string::npos ? message.substr(message.find("\"success\"")) : message.substr(at + 8, message.size() - at - 9);
}

}  // namespace

int main() {
    // ---- a text
    check("a password in a log", log("I (301) wifi: password=hunter2hunter ssid=lab"), "I (301) wifi: password=[left out] ssid=lab");
    check("one with a word before it", log("Authorization: Bearer abcdefabcdef1234 sent"), "Authorization: Bearer [left out] sent");
    check("a value known, wherever it is", log("joined with correct-horse-42!"), "joined with [left out]!");
    check("a token by its shape", log("using ghp_0123456789abcdefghijABCDEFGHIJ012345 for it").find("ghp_") == std::string::npos);
    check("homes and names", log("casey@bench-7 /home/casey/fw /Users/robin/x C:\\Users\\kim\\y"), "user@machine ~/fw ~/x ~\\y");
    check("a name inside a word stays", log("casey2 mybench-70"), "casey2 mybench-70");
    check("the project's folder", log("/work/acme/pump/src/a.c:3 and /work/acme/pumpkin, x/work/acme/pump"), "<project>/src/a.c:3 and /work/acme/pumpkin, x/work/acme/pump");
    check("what says nothing stays", log("password: %s, token: none, psk = \"${WIFI_PSK}\""), "password: %s, token: none, psk = \"${WIFI_PSK}\"");
    check("a cleaned text cleaned again", log("password=[left out]"), "password=[left out]");
    check("a macro", source("#define WIFI_PASS \"open sesame\"\n#define WIFI_SSID \"lab\"\n"), "#define WIFI_PASS \"[left out]\"\n#define WIFI_SSID \"lab\"\n");
    check("a key's bytes, its lines as many", source("static const u8 aes_key[4] = {\n  0x2b, 0x7e,\n  0x15, 0x16 };\nint a;\n"), "static const u8 aes_key[4] = {[left out]\n\n};\nint a;\n");
    check("a table that is none's", source("static const u8 key_map[2] = { 1, 2 };"), "static const u8 key_map[2] = { 1, 2 };");
    check("a private key's body", source("-----BEGIN EC PRIVATE KEY-----\nMHcCAQEE\nabcd\n-----END EC PRIVATE KEY-----\nx\n"), "-----BEGIN EC PRIVATE KEY-----[left out]\n\n\n-----END EC PRIVATE KEY-----\nx\n");
    {
        BundleCleaner c = cleaner();
        c.also = {"Falcon"};
        check("words asked for", c.text("project Falcon, rev 2", CleanAs::kLog), "project [left out], rev 2");
        check("and counted", std::to_string(c.left_out().size()) + " " + std::to_string(c.left_out().begin()->second), "1 1");
    }
    {
        // What cleaning leaves, said by place and kind alone.
        BundleCleaner c = cleaner();
        c.also = {"Falcon"};
        const auto left = [&c](const std::string& s) {
            std::string out;
            for (const CleanLeft& l : c.left(s)) out += std::to_string(l.at) + " " + l.what + "|";
            return out;
        };
        check("a name in capitals, or in a longer one", left("BENCH-7 up, casey2, xbench-7x"), "0 a machine's name|12 a user's name|");
        check("no name between letters, nor what a cleaned text has", left("caseyology user@machine ~/fw <project>/a.c [left out]"), "");
        check("a folder in other capitals", left("see /Work/Acme/Pump/a.c"), "4 a folder of this machine|");
        check("a secret, a word asked for", left("FALCON correct-horse-42"), "0 a word you asked to leave out|7 a value known to be a secret|");
        c.users = {"bo", "root"}, c.machines = {"localhost"};
        check("no short or common name", left("BO ROOT LOCALHOST"), "");
    }
    check("names that hold a secret", secret_name("wifi_psk") && secret_name("aes_key") && secret_name("DeviceKey") && secret_name("api_token") && !secret_name("key_map") && !secret_name("keyboard") && !secret_name("upskill"));

    // ---- the values a project gives
    check("a header's", values("#define WIFI_PASS \"a\\x41 b c d\"\n", CleanAs::kSource), "aA b c d|a\\x41 b c d|");
    check("a table's bytes", values("const uint8_t aes_key[] = { 0x41, 'x' };\nconst uint8_t hmac_key[] = { 65, 66, 67, 68, 69, 70 };", CleanAs::kSource), "ABCDEF|");
    check("a settings file's", values("CONFIG_WIFI_PASSWORD=\"longer-than-six\"\nCONFIG_X=y\n", CleanAs::kConfig), "longer-than-six|");
    check("a short one is not looked for", values("#define PIN_PASS \"1234\"\n", CleanAs::kSource), "");

    // ---- JSON
    {
        BundleCleaner c = cleaner();
        std::string out;
        check("JSON read", c.json(R"({"name":"fw","env":{"PATH":"/x","N":3},"environment":["A=b"],"api_token":"abcdef","cwd":"/work/acme/pump/b"})", &out));
        check("its environment and its secrets", out, R"({"name":"fw","env":{"PATH":"[left out]","N":"[left out]"},"environment":["A=[left out]"],"api_token":"[left out]","cwd":"<project>/b"})");
        check("what is no JSON", !c.json("{ \"token\": ", &out));
    }

    // ---- a program
    {
        const std::string wide = [] {
            std::string s;
            for (const char* p = kPass; *p; ++p) s += *p, s += '\0';
            return s;
        }();
        std::string b = elf(std::string("ssid lab\0correct-horse-42\0", 26) + wide, "ram", "/work/acme/pump/src/main.c casey /home/casey/lib");
        const size_t was = b.size();
        check("its debug information unpacked", elf_unpack_debug(&b) && b.size() > was && b.find("/work/acme/pump/src/main.c") != std::string::npos);
        const size_t size = b.size();
        BundleCleaner c = cleaner();
        c.bytes(&b);
        check("as many bytes", b.size() == size);
        check("no secret, wide or not", b.find("correct") == std::string::npos && b.find(wide.substr(0, 14)) == std::string::npos && b.find("ssid lab") != std::string::npos);
        check("no place", b.find("casey") == std::string::npos && b.find("acme") == std::string::npos && b.find("/xxxx/xxxx/xxxx/src/main.c xxxxx ") != std::string::npos);
        std::string cc;
        for (const std::string& x : elf_compilers(b)) cc += x + "|";
        check("its compiler", cc, "GCC: (made up) 16.1.0|");
        std::string cut = elf("a", "b", "c");
        cut[cut.size() - 4 * 64 + 2 * 64 + 0x20] = 20;  // (.debug_str too short for its heading)
        check("one that can't be unpacked", !elf_unpack_debug(&cut));
    }

    // ---- a stop
    {
        StopRecord r = stop();
        BundleCleaner c = cleaner();
        bundle_clean_stop(&r, &c);
        std::string s;
        for (const StopScope& sc : r.threads[0].frames[0].scopes)
            for (const StopVar& v : sc.vars) {
                s += v.name + "=" + v.value + "(" + std::to_string(v.in.size()) + ") ";
                for (const StopVar& m : v.in) s += m.name + "=" + m.value + " ";
            }
        check("its variables", s, "count=3(0) wifi_pass=[left out](0) copy=\"join [left out] now\"(0) rx=[left out](0) cfg={...}(2) aes_key=[left out] retries=5 log=0x9000 \"~/x.log\"(0) r0=[left out](0) r1=0x3(0) pc=0x8004(0) ");
        BundleCleaner k = cleaner();
        check("registers", bundle_clean_registers("AES  0x5000\n    KEYR0  0x5010  = 0x00000001\n        KEY = 0x1\n    DR  0x5014  = 0x2d656372\n    SR  0x5018  = 0x00000003\n", &k),
              "AES  0x5000\n    KEYR0  0x5010  = [left out]\n        KEY = [left out]\n    DR  0x5014  = 0x2d656372\n    SR  0x5018  = 0x00000003\n");
        check("a fault report's", bundle_clean_registers("r0 0x72726f63  r1 0x00000003", &k), "r0 [left out]  r1 0x00000003");
        StopRecord again;
        check("as JSON and back", stop_parse(stop_json(r), &again) && stop_json(again) == stop_json(r));
        check("what is no stop", !stop_parse("{}", &again));
        check("in a line", stop_words(stop()), "breakpoint in read_sensor (/work/acme/pump/src/main.c:7)");
    }

    // ---- a bundle, whole
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-bundle-test";
    std::filesystem::remove_all(dir);
    std::string why;
    const std::string root = dir + "/pump";
    const auto write = [&](const std::string& path, const std::string& text) { check(path.c_str(), fs_mkdirs(parent_of(root + "/" + path), &why) && fs_write(root + "/" + path, text, &why)); };
    write("src/secrets.h", "#define WIFI_PASS \"correct-horse-42\"\n");
    write("src/main.c", "#include \"secrets.h\"\n// join correct-horse-42\nint read_sensor(void);\n");
    write(".blit/run.json", "// comments are fine\n{\"configs\": [{\"name\": \"fw\", \"env\": {\"API\": \"zzz\"}, \"args\": \"--token=correct-horse-42\",}]}\n");
    write("CMakePresets.json", "{ not json");
    write("out/fw.elf", elf(std::string("\1\2\3\4correct-horse-42\0", 21), std::string("secret ram", 10), root + "/src/main.c"));
    BundleSource src;
    src.about.name = "fw.elf", src.about.when = "2026-12-23 14:02", src.about.steps = bundle_steps("flash it;  press the button ; use correct-horse-42;"), src.about.versions = {{"blit", "9.9"}};
    src.root = root, src.program = root + "/out/fw.elf";
    src.stop = stop();
    for (StopThread& t : src.stop->threads)
        for (StopFrame& f : t.frames)
            if (f.path.starts_with("/work/acme/pump")) f.path = "/build/server" + f.path.substr(15);
    src.here["/build/server/src/main.c"] = root + "/src/main.c";
    src.texts.push_back({"logs/uart.txt", "what the board said", "boot\npassword: correct-horse-42\n", CleanAs::kLog});
    std::vector<BundleLook> look;
    const std::string file = bundle_make(std::move(src), &why, &look);
    check("made", !file.empty());
    check("nothing to look at", std::to_string(look.size()), "0");
    Archive a;
    check("any tar", archive_read(file, "x.tar.gz", &a, &why));
    std::string names, all;
    for (const ArchiveEntry& e : a.entries)
        if (std::string one; !e.dir && archive_take(a, e, &one, &why)) names += e.path + " ", all += one;
    check("its files", names, "bundle.json README.txt sources/src/main.c program/fw.elf stop.json stop.txt registers.txt logs/uart.txt project/blit/run.json ");
    check("no secret in any", all.find("correct") == std::string::npos && all.find("zzz") == std::string::npos);
    check("nor where it was made", all.find(dir) == std::string::npos);
    const std::string to = dir + "/out";
    u32 n = 0;
    check("taken out", archive_extract(a, "", to, &n, &why) && n == 9);
    std::stop_source closed;  // (its tab closed meanwhile)
    closed.request_stop();
    u32 none = 0;
    check("asked to stop: nothing more written", !archive_extract(a, "", dir + "/not", &none, &why, {}, closed.get_token()) && none == 0 && why == "stopped");
    Bundle b;
    StopRecord r;
    std::string text;
    check("its manifest", fs_read(to + "/bundle.json", &text) && bundle_parse(text, &b));
    check("read as it was", bundle_json(b), text);
    check("what it says", b.name + "; " + b.stopped + "; " + b.steps[2] + "; " + b.program + "; " + b.versions.back().second + "; " + b.not_in.back(),
          "fw.elf; breakpoint in read_sensor (src/main.c:7); use [left out]; program/fw.elf; GCC: (made up) 16.1.0; CMakePresets.json: it could not be read, so not looked through for secrets");
    check("its stop", fs_read(to + "/stop.json", &text) && stop_parse(text, &r));
    const BundlePage page = bundle_page(b, &r);
    std::string go;
    for (const BundlePage::Row& row : page.rows)
        if (row.line) go += row.file + ":" + std::to_string(row.line) + " ";
    check("the page's lines that go to a source", go, "sources/src/main.c:7 sources/src/main.c:12 ");
    check("a row for each line", page.rows.size() == static_cast<size_t>(std::ranges::count(page.text, '\n')) && page.off.size() == page.style.size());
    check("the page's steps", page.text.find("\nSteps\n  1  flash it\n  2  press the button\n") != std::string::npos);
    check("a manifest that is none", !bundle_parse("{\"name\":\"x\"}", &b));
    Bundle out;
    check("one that names files outside it", bundle_parse(R"({"blit_bundle":1,"program":"../../bin/sh","files":[{"path":"/etc/passwd"},{"path":"a/../../b"},{"path":"ok.txt"}]})", &out) && out.program.empty() && out.files.size() == 1);

    // ---- canaries: a home folder, a host's alias and a credential, in every field there is
    {
        const auto said = [](const std::vector<BundleLook>& found) {
            std::string s;
            for (const BundleLook& l : found) s += l.file + (l.line ? ":" + std::to_string(l.line) : std::string()) + " " + l.what + "|";
            return s;
        };
        const std::string canary = "/home/casey/fw on bench-7 with ghp_0123456789abcdefghijABCDEFGHIJ012345";
        BundleSource s;
        s.clean = cleaner(), s.clean.root.clear();
        s.about.name = canary, s.about.steps = {canary}, s.about.versions = {{"board", canary}}, s.about.not_in = {canary};
        s.stop = stop();
        s.stop->threads[0].name = canary, s.stop->threads[0].frames[0].path = "/home/casey/fw/main.c", s.stop->details = {canary};
        // (Two tabs whose names are one when cleaned, and a third that is so already.)
        for (const char* name : {"logs/ssh-casey-bench-7.txt", "logs/ssh-user-bench-7.txt", "logs/ssh-user-machine.txt"}) s.texts.push_back({name, canary, canary + "\n", CleanAs::kLog});
        std::vector<BundleLook> places;
        const std::string made = bundle_make(std::move(s), &why, &places);
        Archive in;
        check("one of canaries made", archive_read(made, "x.tar.gz", &in, &why));
        std::string paths, text_all;
        for (const ArchiveEntry& e : in.entries)
            if (std::string one; !e.dir && archive_take(in, e, &one, &why)) paths += e.path + " ", text_all += e.path + "\n" + one;
        check("its files' names cleaned, each its own", paths, "bundle.json README.txt stop.json stop.txt registers.txt logs/ssh-user-machine.txt logs/ssh-user-machine-2.txt logs/ssh-user-machine-3.txt ");
        check("no canary in it", text_all.find("casey") == std::string::npos && text_all.find("bench-7") == std::string::npos && text_all.find("ghp_") == std::string::npos);
        check("so nothing to look at", said(places), "");

        BundleSource t;
        t.clean = cleaner(), t.clean.root.clear();
        t.about.name = "fw", t.about.steps = {"flash", "ask CASEY"}, t.about.versions = {{"board", "BENCH-7"}};
        t.texts.push_back({"logs/a.txt", "a log", "one\nCASEY_DIR on BENCH-7, CASEY again\n\n/HOME/CASEY/x\n", CleanAs::kLog});
        t.texts.push_back({"logs/b.bin", "what BENCH-7 sent", std::string("a\0b\nCASEY", 9), CleanAs::kLog});
        const std::string odd = bundle_make(std::move(t), &why, &places);
        const std::string told = said(places);
        check("what is left said by field and line", told,
              "bundle.json step 2: a user's name|bundle.json the version of the board: a machine's name|bundle.json what file 2 is: a machine's name|"
              "logs/a.txt:2 a user's name|logs/a.txt:2 a machine's name|logs/a.txt:4 a folder of this machine|logs/a.txt:4 a user's name|logs/b.bin a user's name, first at byte 4|");
        Archive o;
        std::string manifest;
        Bundle read;
        check("and not in the file itself", archive_read(odd, "x.tar.gz", &o, &why) && archive_take(o, o.entries.front(), &manifest, &why) && manifest.find("a user's name") == std::string::npos && bundle_parse(manifest, &read));
        const BundlePage shown = bundle_page(read, nullptr, places);
        check("but on the page first", shown.text.find("Look at these before you share it") < shown.text.find("\nSteps") && std::ranges::any_of(shown.rows, [](const BundlePage::Row& w) { return w.file == "logs/a.txt" && w.line == 2; }));
        check("a row for each line of it", shown.rows.size() == static_cast<size_t>(std::ranges::count(shown.text, '\n')));
        check("no such heading without", bundle_page(read, nullptr).text.find("Look at these") == std::string::npos);

        BundleSource many;
        many.clean = cleaner();
        std::string lines;
        for (int i = 0; i < 60; ++i) lines += "CASEY\n";
        many.texts.push_back({"logs/a.txt", "a log", lines, CleanAs::kLog});
        check("no more than a page", !bundle_make(std::move(many), &why, &places).empty() && places.size() == 41 && places.back().what == "and 20 more");
    }

    // ---- the stop answered for
    std::string program;
    check("the program", fs_read(to + "/program/fw.elf", &program));
    BundleSession s(r, "/cache/b", program);
    const std::string begun = ask(s, "initialize", "{}") + ask(s, "attach", "{}") + ask(s, "configurationDone", "{}");
    check("it is stopped at once", begun.find("\"event\":\"initialized\"") != std::string::npos && begun.find(R"("event":"stopped","body":{"reason":"breakpoint","threadId":2)") != std::string::npos);
    check("threads", body(ask(s, "threads", "{}")), R"({"threads":[{"id":2,"name":"sensor"},{"id":1,"name":"idle"}]})");
    check("a stack, its sources where the bundle is", body(ask(s, "stackTrace", R"({"threadId":2,"startFrame":1,"levels":2})")),
          R"({"stackFrames":[{"id":2,"name":"main","line":12,"column":0,"instructionPointerReference":"0x8020","source":{"name":"main.c","path":"/cache/b/sources/src/main.c"}},{"id":3,"name":"start_thread","line":90,"column":0,"instructionPointerReference":"0x7000"}],"totalFrames":3})");
    check("scopes", body(ask(s, "scopes", R"({"frameId":1})")).find(R"({"name":"Registers","variablesReference":2,"namedVariables":3,"expensive":false,"presentationHint":"registers"})") != std::string::npos);
    check("variables", body(ask(s, "variables", R"({"variablesReference":1,"start":4,"count":1})")), R"({"variables":[{"name":"cfg","value":"{...}","type":"struct cfg","evaluateName":"cfg","variablesReference":3,"namedVariables":2}]})");
    check("a member by its expression", body(ask(s, "evaluate", R"({"frameId":1,"expression":" cfg.retries "})")), R"({"result":"5","type":"int","variablesReference":0})");
    check("a register", body(ask(s, "evaluate", R"({"frameId":1,"expression":"$pc"})")), R"({"result":"0x8004","type":"","variablesReference":0})");
    check("what was not written down", ask(s, "evaluate", R"({"frameId":2,"expression":"count + 1"})").find("\"success\":false") != std::string::npos);
    check("memory nothing writes to", body(ask(s, "readMemory", R"({"memoryReference":"0x8000","count":6})")), R"({"address":"0x8000","unreadableBytes":0,"data":")" + to_base64(std::string("\1\2\3\4xx")) + "\"}");
    check("memory something does", ask(s, "readMemory", R"({"memoryReference":"0x20000","count":4})").find("\"success\":false") != std::string::npos);
    check("nothing runs", ask(s, "continue", R"({"threadId":2})").find("nothing runs") != std::string::npos && ask(s, "setVariable", "{}").find("\"success\":false") != std::string::npos);
    check("and it ends", !ask(s, "disconnect", "{}").empty() && s.over());

    std::filesystem::remove_all(dir);
    if (!failed) std::printf("bundle: all good\n");
    return failed ? 1 : 0;
}
