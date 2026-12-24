// What is inside a file (src/archive/nest.hpp, unpack.hpp): the streams and
// images of tests/nest, each made by the tool that makes such files for
// real, found, opened and each file in them compared with what went in; and
// the same cut short and damaged, which must be an answer and no more.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <random>
#include <string>

#include "fsio.hpp"
#include "nest.hpp"
#include "sign.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}

std::shared_ptr<const std::string> file(const std::string& name) {
    std::string b, why;
    check("read " + name, fs_read_whole(dir + "/" + name, &b, &why, u64{64} << 20, {}), why);
    return std::make_shared<const std::string>(std::move(b));
}

std::string sha(const std::string& s) {
    Sha256 h;
    h.add(s.data(), s.size());
    uint8_t d[32];
    h.done(d);
    std::string out;
    for (const uint8_t b : d) out += hex_u64(b, 2).substr(2);
    return out;
}

std::string said(const std::vector<NestFound>& found) {
    std::string out;
    for (const NestFound& f : found) out += hex_u64(f.at) + " " + (f.kind ? f.kind->name : "-") + " " + std::to_string(f.size) + " (" + f.what + ")" + (f.name.empty() ? "" : " [" + f.name + "]") + "\n";
    return out;
}

// The one found at `n`, opened.
Archive opened(const std::string& name, const std::shared_ptr<const std::string>& b, size_t n = 0) {
    Archive a;
    std::string why;
    const std::vector<NestFound> found = nest_find(*b, {});
    check(name + ": found", n < found.size(), said(found));
    if (n < found.size()) check(name + ": opened", nest_open(found[n], *b, b, name, &a, &why), why);
    return a;
}

std::shared_ptr<const std::string> taken(const std::string& name, const Archive& a, const std::string& path) {
    std::string out, why;
    const auto e = std::ranges::find(a.entries, path, &ArchiveEntry::path);
    std::string all;
    for (const ArchiveEntry& x : a.entries) all += x.path + "\n";
    check(name + ": has " + path, e != a.entries.end(), all);
    if (e != a.entries.end()) check(name + ": took out " + path, archive_take(a, *e, &out, &why), why);
    return std::make_shared<const std::string>(std::move(out));
}

// A stream's one file, whatever its name.
std::shared_ptr<const std::string> unpacked(const std::string& name) {
    const Archive a = opened(name, file(name));
    return a.entries.size() == 1 ? taken(name, a, a.entries[0].path) : std::make_shared<const std::string>();
}

// Every file of the tree make.sh packs, as it was.
void whole_tree(const std::string& name, const Archive& a, const char* link) {
    for (const std::string_view l : str_split(str_trim(*file("root.sha256")), '\n')) {
        const std::string path(l.substr(66));
        check(name + ": " + path + " is as it was", sha(*taken(name, a, path)) == l.substr(0, 64));
    }
    const auto sh = std::ranges::find(a.entries, std::string("bin/sh"), &ArchiveEntry::path);
    check(name + ": its link", link ? sh != a.entries.end() && sh->link == link : sh == a.entries.end());
    std::string out, why;
    if (link && sh != a.entries.end()) check(name + ": a link is not taken out", !archive_take(a, *sh, &out, &why) && why == std::string("bin/sh is a link to ") + link, why);
    check(name + ": a folder", std::ranges::any_of(a.entries, [](const ArchiveEntry& e) { return e.dir && e.path == "a folder/deeper"; }));
}

void streams() {
    const std::string plain = *file("plain");
    for (const char* f : {"plain.gz", "plain.bz2", "plain.zst", "plain.lz4", "linked.lz4", "legacy.lz4", "plain.xz", "plain.lzma", "lc0.xz", "delta.xz", "x86.xz", "arm.xz", "armthumb.xz", "arm64.xz", "powerpc.xz", "sparc.xz", "plain.zlib"}) {
        const std::string b = *file(std::string("packed/") + f);
        const Packing* const p = packing_of(b);
        check(std::string(f) + ": known", p != nullptr);
        if (!p) continue;
        std::string out, why;
        u64 used = 0;
        check(std::string(f) + ": unpacked", p->unpack(b, u64{1} << 20, &out, &used, &why) && out == plain, why);
        check(std::string(f) + ": ends where it does", used == b.size(), std::to_string(used));
        // (Among other bytes: found where it starts, and its end.)
        const std::string among = std::string(777, '\xFF') + b + std::string(4000, '\xFF');
        const std::vector<NestFound> found = nest_find(among, {});
        check(std::string(f) + ": found among others", found.size() == 1 && found[0].at == 777 && found[0].size == b.size(), said(found));
        out.clear();
        check(std::string(f) + ": no more than asked", !p->unpack(b, 1000, &out, &used, &why) && why == "larger than blit unpacks" && out.size() <= 1000, why + " " + std::to_string(out.size()));
        out.clear();
        check(std::string(f) + ": cut short", !p->unpack(std::string_view(b).substr(0, b.size() / 2), u64{1} << 20, &out, &used, &why) || out.size() < plain.size(), why);
    }
    // LZO, as squashfs has it, is tested by root-lzo; its end mark alone here.
    std::string out, why;
    check("LZO's shortest", unpack_lzo_block(std::string_view("\x12" "a\x11\0\0", 5), 10, &out, &why) && out == "a", why + out);
}

void filesystems() {
    for (const char* c : {"gzip", "xz", "zstd", "lz4", "lzo"}) {
        const std::string name = std::string("root-") + c + ".squashfs";
        const auto b = file(name);
        const std::vector<NestFound> found = nest_find(*b, {});
        check(name + ": what it is", found.size() == 1 && found[0].what == std::string("4.0, packed by ") + c + ", 16 files and folders", said(found));
        whole_tree(name, opened(name, b), "busybox");
    }
    for (const char* f : {"root.ext2.xz", "root.ext4.xz"}) whole_tree(f, opened(f, unpacked(f)), "busybox");
    for (const char* f : {"root.fat12.xz", "root.fat16.xz", "root.fat32.xz"}) whole_tree(f, opened(f, unpacked(f)), nullptr);
    whole_tree("root.cpio.gz", opened("root.cpio.gz", unpacked("root.cpio.gz")), "busybox");
    whole_tree("root.tar.bz2", opened("root.tar.bz2", unpacked("root.tar.bz2")), nullptr);  // (archive_read lists no links)
    whole_tree("root.zip", opened("root.zip", file("root.zip")), nullptr);
    const Archive l = opened("root.littlefs", unpacked("root.littlefs.xz"));
    whole_tree("root.littlefs", l, nullptr);
    size_t scratch = 0;
    for (const ArchiveEntry& e : l.entries) scratch += e.path.starts_with("scratch/file");
    check("LittleFS: what was deleted is gone, what was not is there", scratch == 100 && *taken("LittleFS", l, "scratch/file199") == "xxxxxxxxx", std::to_string(scratch));
    const auto spiffs = unpacked("www.spiffs.xz");
    check("SPIFFS has no magic to be found by", nest_find(*spiffs, {}).empty());
    const NestFound f = nest_of(*spiffs);
    check("SPIFFS as a whole file", f.kind == &kNestSpiffs && f.what == "pages of 256, blocks of 4096", f.what);
    Archive a;
    std::string why, page;
    for (int i = 0; i < 100; ++i) page += "<h1>served</h1>\n";
    check("SPIFFS opened", nest_open(f, *spiffs, spiffs, "www", &a, &why) && a.entries.size() == 2, why);
    check("SPIFFS's files", *taken("SPIFFS", a, "www/index.html") == page && *taken("SPIFFS", a, "wifi.json") == "{\"ssid\": \"test\"}\n");
}

void images() {
    const std::string kernel = *file("../binaries/prog-rv32.elf");
    const auto flash = unpacked("esp-flash.bin.xz");
    std::vector<NestFound> found = nest_find(*flash, {});
    check("an ESP32's flash", said(found) ==
              "0x1000 ESP image 2416 (weather 1.4.0, 2 segments)\n0x8000 ESP-IDF partitions 3072 (5 partitions)\n0x9000 - 24576 (nvs, empty) [nvs]\n0x10000 ESP image 2416 (weather 1.4.0, 2 segments) [factory]\n"
              "0x30000 SPIFFS 65536 (pages of 256, blocks of 4096) [storage]\n0x40000 LittleFS 524288 (2.1, 128 blocks of 4096) [files]\n0xc0000 - 4096 (data, empty) [spare]\n",
          said(found));
    whole_tree("the flash's LittleFS", opened("flash", flash, 5), nullptr);
    taken("the flash's SPIFFS", opened("flash", flash, 4), "wifi.json");
    const auto from_table = std::make_shared<const std::string>(flash->substr(0x8000));  // (read back from the table on)
    found = nest_find(*from_table, {});
    check("the same from its table on", found.size() == 6 && found[2].at == 0x8000 && found[2].name == "factory", said(found));

    // Down to a file: a router's flash, its root filesystem, a file of it; the kernel through two packings.
    const auto router = file("router.bin");
    found = nest_find(*router, {});
    check("a router's flash", said(found) == "0x4000 U-Boot image 2142 (kernel) [Linux-6.1.0]\n0x10000 SquashFS 16384 (4.0, packed by xz, 16 files and folders)\n", said(found));
    whole_tree("the router's SquashFS", opened("router.bin", router, 1), "busybox");
    const auto gz = taken("uImage", opened("router.bin", router, 0), "kernel.gz");
    check("the kernel, unpacked", *taken("kernel.gz", opened("kernel.gz", gz), "kernel") == kernel);

    for (const char* name : {"fit.itb", "fit-outside.itb"}) {
        const Archive fit = opened(name, file(name));
        check(std::string(name) + ": its images", *taken(name, fit, "fdt.dtb") == *file("board.dtb"));
        const auto cpio = taken("the ramdisk", opened("ramdisk.gz", taken(name, fit, "ramdisk.gz")), "ramdisk");
        whole_tree(std::string(name) + "'s ramdisk", opened("ramdisk", cpio), "busybox");
        check(std::string(name) + ": its tree, no image's bytes in it", taken(name, fit, "tree.dts")->size() < 2000 && taken(name, fit, "tree.dts")->contains("description = \"Test release 7\";"));
    }
    const Archive multi = opened("multi.uimage", file("multi.uimage"));
    check("a uImage of two files", *taken("multi", multi, "file2.bin") == *file("board.dtb"));
    const std::string dts = *taken("board.dtb", opened("board.dtb", file("board.dtb")), "board.dts");
    check("a device tree's source", dts == "/dts-v1/;\n\n/ {\n\tmodel = \"Test board \\\"A\\\"\";\n\tcompatible = \"test,board-a\", \"test,board\";\n\t#address-cells = <0x1>;\n\n\tuart@4000 {\n\t\treg = <0x4000 0x100>;\n\t\tstatus = \"okay\";\n"
                                         "\t\tmac = [02 00 5e];\n\t\tno-loopback-test;\n\t};\n};\n",
          dts);
    found = nest_find(*file("mcuboot.signed.bin"), {});
    check("MCUboot's", said(found).starts_with("0x0 MCUboot image ") && found[0].what == "version 1.2.3+4", said(found));
    check("MCUboot's firmware", taken("MCUboot", opened("m", file("mcuboot.signed.bin")), "firmware.bin")->size() == 3000);
    found = nest_find(kernel + std::string(100, '\0') + *file("../binaries/libprog.a"), {});
    check("a program and a library among others", found.size() == 2 && found[0].kind == &kNestElf && found[0].size == kernel.size() && found[1].kind == &kNestAr && found[1].what == "2 members", said(found));

    for (const auto& [name, table, first] : {std::tuple{"card-gpt.img.xz", "GPT, 2 partitions", "boot"}, std::tuple{"card-mbr.img.xz", "MBR, 2 partitions", "partition 1"}}) {
        const auto card = unpacked(name);
        found = nest_find(*card, {});
        check(std::string(name) + ": its partitions", found.size() == 3 && found[0].what == table && found[1].kind == &kNestFat && found[1].name == first && found[1].at == 0x100000 && found[2].kind == &kNestExt, said(found));
        whole_tree(name, opened(name, card, 1), nullptr);
        whole_tree(name, opened(name, card, 2), "busybox");
    }
}

// Taken out to a folder: no link followed or made, nothing outside it.
void names() {
    check("names a folder may have", nest_name_ok("a") && !nest_name_ok("..") && !nest_name_ok("a/b") && !nest_name_ok("") && !nest_name_ok(std::string_view("a\0b", 3)));
    std::string b = *file("root.cpio.gz");
    const Archive a = opened("x", unpacked("root.cpio.gz"));
    check("a link is no part of what is extracted", std::ranges::none_of(archive_part(a, ""), [](const auto& p) { return p.second == "bin/sh"; }) && archive_part(a, "").size() + 1 == a.entries.size());
}

// Bytes changed at random, and files cut off anywhere: read to the end,
// whatever that is. (Run with BLIT_SANITIZE this finds a read past the end.)
void damaged() {
    std::mt19937 rnd(5);
    for (const char* name : {"root-gzip.squashfs", "root-xz.squashfs", "root-lzo.squashfs", "root-lz4.squashfs", "root-zstd.squashfs", "root.ext2.xz", "root.ext4.xz", "root.fat12.xz", "root.littlefs.xz", "www.spiffs.xz", "root.cpio.gz", "root.zip", "root.tar.bz2", "fit.itb",
                             "board.dtb", "router.bin", "esp-app.bin", "mcuboot.signed.bin", "multi.uimage", "packed/plain.xz", "packed/plain.lzma", "packed/plain.lz4"}) {
        std::shared_ptr<const std::string> whole = file(name);
        if (std::string_view(name).ends_with(".xz") && !std::string_view(name).starts_with("packed")) whole = unpacked(name);
        for (int round = 0; round < 25; ++round) {
            std::string b = *whole;
            if (round % 5 == 4) b.resize(rnd() % b.size());
            // (Half of them where the headers and the tables are.)
            for (int n = 0; n < 1 + round % 4 && !b.empty(); ++n) b[rnd() % (round % 2 ? b.size() : std::min<size_t>(b.size(), 4096))] = static_cast<char>(rnd());
            const auto held = std::make_shared<const std::string>(std::move(b));
            std::vector<NestFound> found = nest_find(*held, {});
            for (const NestKind* k : nest_kinds()) {  // (opened too where the search would not have)
                NestFound f;
                f.kind = k, f.size = held->size();
                if (round % 8 == 0 && k->is != NestKind::kPacked) found.push_back(f);
            }
            for (const NestFound& f : found) {
                Archive a;
                std::string why, out;
                if (!nest_open(f, *held, held, name, &a, &why)) continue;
                size_t taken = 0;
                for (const ArchiveEntry& e : a.entries)
                    if (++taken <= 20) archive_take(a, e, &out, &why);
            }
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/nest";
    streams();
    filesystems();
    images();
    names();
    damaged();
    if (!failed) std::printf("nest: ok\n");
    return failed != 0;
}
