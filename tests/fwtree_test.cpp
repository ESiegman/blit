// What is inside firmware images as a tree (fwtree.hpp): the images of
// tests/nest, each made by the tool that makes such files for real, browsed
// as fw:// addresses: filesystems of several kinds from end to end, a router's
// image with its parts, a flash and a card by their partition tables, one
// packed in another, and one image inside another's filesystem.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "fsio.hpp"
#include "fwtree.hpp"
#include "nest.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "vfs.hpp"

using namespace blit;
namespace fs = std::filesystem;

namespace {

int failed = 0;
std::string nest, dir;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
void check(const std::string& what, bool ok, const std::string& got = {}) { check(what, ok ? "yes" : "no " + got, "yes"); }

std::string bytes_of(const std::string& path) {
    std::string b, why;
    check("read " + path, fs_read_whole(path, &b, &why, u64{64} << 20, {}), why);
    return b;
}

// One of tests/nest, unpacked where it is packed.
std::string image(const std::string& name) {
    std::string b = bytes_of(nest + "/" + name);
    std::string out = name;
    if (name.ends_with(".xz")) {
        Archive a;
        std::string why, plain;
        const NestFound f = nest_of(b);
        check("unpacked " + name, f.kind && nest_open(f, b, nullptr, name, &a, &why) && a.entries.size() == 1 && archive_take(a, a.entries[0], &plain, &why), why);
        b = plain, out = name.substr(0, name.size() - 3);
    }
    std::ofstream(dir + "/" + out, std::ios::binary) << b;
    return dir + "/" + out;
}

std::shared_ptr<TreeHost> tree(const std::string& path) {
    std::string why;
    auto t = fw_tree(path);
    check(path + " opened", t->open({}, &why), why);
    return t;
}

std::string text_of(TreeHost& t, const std::string& path) {
    std::string out;
    const int r = t.read(path, 0, ~0ull, 1u << 24, &out, {});
    return r == kReadOk ? out : "read says " + std::to_string(r);
}

std::string top_of(TreeHost& t, const std::string& at = "/") {
    std::vector<RemoteEntry> in;
    std::string out;
    if (!t.list(at, &in)) return "no folder";
    for (const RemoteEntry& e : in) out += e.name + (e.dir ? "/|" : "|");
    return out;
}

// The tree every one of the filesystems holds, under `at`.
void whole(TreeHost& t, const std::string& name, const std::string& at, bool links) {
    check(name + ": a file", text_of(t, at + "/etc/motd"), "hello from the inside\n");
    check(name + ": a name with spaces", str_split(text_of(t, at + "/a folder/deeper/long name with spaces.txt"), '\n').size() == 701);
    const std::string busybox = text_of(t, at + "/bin/busybox");
    check(name + ": a large one", busybox.size() > 200'000 && busybox.substr(1, 7) == "BusyBox", std::to_string(busybox.size()));
    if (links) check(name + ": by its link", text_of(t, at + "/bin/sh") == busybox);
    RemoteStat st;
    check(name + ": its size", t.stat(at + "/bin/busybox", &st) && st.kind == 1 && st.size == busybox.size() && t.stat(at + "/etc", &st) && st.kind == 2);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: %s tests/nest\n", argv[0]), 2;
    nest = argv[1];
    dir = (fs::canonical(fs::temp_directory_path()) / "blit-fwtree").string();
    fs::remove_all(dir);
    fs::create_directories(dir);

    // A filesystem from end to end: its files are the tree.
    for (const auto& [name, links] : {std::pair{"root-xz.squashfs", true}, std::pair{"root-zstd.squashfs", true}, std::pair{"root.ext4.xz", true}, std::pair{"root.fat16.xz", false}, std::pair{"root.littlefs.xz", false}, std::pair{"root.zip", false}})
        whole(*tree(image(name)), name, "", links);

    // What an image holds, by where it is, by its partition table's names.
    for (const char* name : {"router.bin", "esp-flash.bin.xz", "card-gpt.img.xz", "card-mbr.img.xz", "fit.itb", "root.cpio.gz"}) std::printf("%s: %s\n", name, top_of(*tree(image(name))).c_str());

    // Through its address, as everything asks; read again once it has been built again.
    set_tree_maker([](const TreeAddress& a) { return fw_tree(a.of); });
    const std::string at = fw_address(image("root.zip"), "");
    check("by its address", bytes_of(at + "/etc/motd"), "hello from the inside\n");
    fs::copy_file(nest + "/root-xz.squashfs", dir + "/root.zip", fs::copy_options::overwrite_existing);
    fs::last_write_time(dir + "/root.zip", fs::last_write_time(dir + "/root.zip") + std::chrono::seconds(5));
    std::vector<RemoteEntry> all;
    std::string there, why, b;
    const std::shared_ptr<Remote> r = remote_for(at, &there, 5000);
    check("built again: read again", r && r->list("/bin", &all) && all.size() == 2, std::to_string(all.size()));

    // An image inside an image.
    const std::string outer = dir + "/outer.bin";
    fs::create_directories(dir + "/pack");
    check("packed", std::system(("cd '" + dir + "' && cp root-zstd.squashfs pack/rootfs.img && tar -cf outer.bin pack").c_str()) == 0);
    check("one in another", bytes_of(fw_address(fw_address(outer, "/pack/rootfs.img"), "/etc/motd")), "hello from the inside\n");

    // What holds nothing, what is not there, what is damaged.
    std::ofstream(dir + "/noise.bin") << std::string(100'000, 'n');
    check("nothing inside", !fw_tree(dir + "/noise.bin")->open({}, &why) && why == "No filesystem, archive or image was found inside noise.bin", why);
    check("no such image", !fw_tree(dir + "/nowhere.bin")->open({}, &why) && !why.empty());
    const std::string good = bytes_of(nest + "/router.bin");
    for (size_t cut = 0; cut < good.size(); cut += 9973) {
        std::string bad = good;
        for (size_t i = cut; i < std::min(cut + 40, bad.size()); ++i) bad[i] = static_cast<char>(bad[i] ^ 0x5A);
        std::ofstream(dir + "/bad.bin", std::ios::binary) << bad;
        auto t = fw_tree(dir + "/bad.bin");
        if (t->open({}, &why))
            for (const TreeHost::Entry* e : t->under("/")) text_of(*t, "/" + e->path);  // (an answer, whatever it is)
        std::ofstream(dir + "/bad.bin", std::ios::binary) << good.substr(0, cut);
        (void)fw_tree(dir + "/bad.bin")->open({}, &why);
    }
    Remote::close_all(false, true);
    fs::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("fwtree: all passed\n");
    return failed ? 1 : 0;
}
