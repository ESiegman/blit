// Filesystem images (fsimage.hpp). "Build the filesystem image…" makes
// one from a folder of files (data/, unless another is picked): for an
// ESP-IDF project, for a partition of its table that holds one (spiffs,
// littlefs or fat), its size and kind from there; for an RP2040 or RP2350
// (or another board), the kind, size and flash address typed. "Flash the
// filesystem image" writes the last one built (esptool, picotool). "Show a
// filesystem image…" unpacks an image into a folder and lists its files;
// "Read the filesystem from the board (ESP-IDF)" reads the partition off
// the board first.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "amount.hpp"
#include "appesp.hpp"
#include "boardcmd.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "flash.hpp"
#include "build.hpp"
#include "espparts.hpp"
#include "esptools.hpp"
#include "fsimage.hpp"
#include "fsio.hpp"
#include "uri.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string host_of(const std::string& path) {
    std::string host, there;
    split_remote(path, &host, &there);
    return host;
}

u64 fs_size(const std::string& path) {
    std::error_code ec;
    const auto n = std::filesystem::file_size(path, ec);
    return ec ? 0 : static_cast<u64>(n);
}

}  // namespace

// The ESP32's chip and port (the board's run configuration), "" for none.
bool EspFeature::board(std::string* chip, std::string* port) {
    const std::string root = workspace_.work_root();
    std::string sdk;
    if (!root.empty()) fs_read(root + "/sdkconfig", &sdk, 1 << 20);
    if (const BuildTask* c = build_.board_config()) *chip = c->board.chip, *port = c->board.port;
    for (char& ch : *chip) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    std::erase(*chip, '-');
    if (chip->empty()) *chip = sdkconfig_value(sdk, "CONFIG_IDF_TARGET");
    if (!is_remote(root) && (!sdk.empty() || chip->starts_with("esp32"))) *port = esp_port_here(*chip, *port);
    return !sdk.empty() || chip->starts_with("esp32");
}

// The board for a while, all of it (devicedesk.hpp): esptool or picotool
// resets it, and takes the port a serial monitor may have.
DeviceClaim EspFeature::claim(const std::string& port, std::string what) const {
    Board b;
    if (const BuildTask* c = build_.board_config()) b = c->board;
    if (!port.empty()) b.port = port;
    return board_claim(b, workspace_.work_root(), std::move(what));
}

// An ESP-IDF project's partitions that hold a filesystem (then fn), the
// one picked when there are several.
void EspFeature::fs_partition_then(std::function<void(const EspPart&, FsKind)> fn) {
    std::vector<EspPart> parts, found;
    std::vector<std::string> errors;
    std::string from;
    u32 flash = 0;
    if (!parts_find(&parts, &from, &flash, &errors)) return;
    for (const EspPart& p : parts)
        if (p.type == "data" && (p.subtype == "spiffs" || p.subtype == "littlefs" || p.subtype == "fat" || p.subtype == "0x83")) found.push_back(p);
    if (found.empty()) {
        // (A line of the table that could not be read may have been it.)
        std::string unread;
        for (const std::string& e : errors) unread += (unread.empty() ? ". " + leaf(from) + ", " : "; ") + e;
        return status_.notify("The partition table has no filesystem partition (data, spiffs, littlefs or fat)" + unread, 1);
    }
    // (A spiffs partition with esp_littlefs in the project holds LittleFS: the component says so.)
    const std::string root = workspace_.work_root();
    std::string deps;
    fs_read(root + "/main/idf_component.yml", &deps);
    const bool littlefs = deps.find("littlefs") != std::string::npos || fs_kind(root + "/managed_components/joltwallet__littlefs") == 2 ||
                          fs_kind(root + "/components/esp_littlefs") == 2;
    auto kind_of = [littlefs](const EspPart& p) {
        return p.subtype == "fat" ? FsKind::kFat : p.subtype == "littlefs" || p.subtype == "0x83" || littlefs ? FsKind::kLittlefs : FsKind::kSpiffs;
    };
    if (found.size() == 1) return fn(found.front(), kind_of(found.front()));
    std::vector<std::string> items;
    for (const EspPart& p : found) items.push_back(p.name + "  \xC2\xB7 " + fs_kind_name(kind_of(p)) + "  \xC2\xB7 " + hex_u64(p.offset) + ", " + size_text(p.size));
    status_.choose("Partition", items, [found, fn, kind_of](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) fn(found[static_cast<size_t>(i)], kind_of(found[static_cast<size_t>(i)]));
    });
}

void EspFeature::fs_build() {
    const std::string root = workspace_.work_root();
    if (root.empty()) return status_.notify("Open a project's folder first", 1);
    std::string chip, port;
    const bool esp = board(&chip, &port);
    auto with_folder = [this, root](std::function<void(const std::string&)> fn) {
        status_.ask_folder("Files for the image", root + "/" + (fs_kind(root + "/data") == 2 ? "data/" : ""), [this, root, fn](const std::string& p) {
            if (p.empty()) return;
            const std::string dir = full_path(p);
            if (fs_kind(dir) != 2) return status_.notify(dir + " is not a folder", 1);
            if (host_of(dir) != host_of(root)) return status_.notify(dir + " is not on the project's machine, where the image is built", 1);
            fn(dir);
        });
    };
    auto go = [this, root, esp](FsKind kind, u32 size, u32 offset, const std::string& name, const std::string& dir) {
        FsBuild b;
        b.kind = kind, b.dir = path_there(dir), b.size = size;
        // (ESP-IDF's scripts, from the ESP-IDF that builds the project: blit
        // is seldom started from a shell that has its IDF_PATH.)
        if (esp && workspace_.build_root() == root)
            for (const BuildTask& t : build_.build_tasks())
                if (t.system == "ESP-IDF" && b.idf_setup.empty()) b.idf_setup = t.setup;
        if (const char* idf = std::getenv("IDF_PATH"); b.idf_setup.empty() && idf && *idf && esp && !is_remote(root)) b.idf_path = idf;  // (this machine's)
        const std::string outdir = root + "/build";
        std::string why;
        (void)fs_mkdirs(outdir, &why);  // (what is made in it says if this failed)
        const std::string out = outdir + "/" + esp_part_file(name) + ".bin";
        b.out = path_there(out);
        // (What is flashed is an image built well, at the address it was built
        // for: one being written over is that no more.)
        if (fs_last_.out == out) fs_last_ = {};
        tasks_.run_command(root, esp_tools_sh() + fs_build_command(b), std::string("Build the ") + fs_kind_name(kind) + " image (" + name + ")", [this, last = FsLast{kind, out, size, offset, esp, name}, kind](int status) {
            if (status == 127)
                return status_.notify(std::string(kind == FsKind::kLittlefs ? "mklittlefs" : kind == FsKind::kSpiffs ? "mkspiffs (or ESP-IDF's spiffsgen.py)" : "mtools (or ESP-IDF's fatfsgen.py)") +
                                  " is not installed",
                              1);
            if (status != 0) return status_.notify("The image was not built: the output is in its tab", 1);
            fs_last_ = last;
            status_.notify(std::string(fs_kind_name(kind)) + " image built: " + last.out + " (\"Flash the filesystem image\" writes it)");
        });
    };
    if (esp) {
        return fs_partition_then([with_folder, go](const EspPart& p, FsKind kind) {
            with_folder([go, p, kind](const std::string& dir) { go(kind, p.size, p.offset, p.name, dir); });
        });
    }
    status_.ask("Image: KIND SIZE ADDRESS (littlefs, spiffs or fat; for an RP2040 or RP2350 the flash address, 0x10...)",
                fs_typed_.empty() ? std::string("littlefs 1M 0x10100000") : fs_typed_,
                [this, with_folder, go](const std::string& typed) {
                    char kind[32] = "", size[32] = "", addr[32] = "";
                    if (std::sscanf(typed.c_str(), "%31s %31s %31s", kind, size, addr) != 3) return status_.notify("Type the kind, size and address: littlefs 1M 0x10100000", 1);
                    const FsKind k = fs_kind_of(kind);
                    const u32 s = fs_size_of(size), a = static_cast<u32>(std::strtoul(addr, nullptr, 0));
                    if (k == FsKind::kUnknown || !s) return status_.notify("Not a kind (littlefs, spiffs, fat) and a size: " + typed, 1);
                    fs_typed_ = typed;
                    with_folder([go, k, s, a](const std::string& dir) { go(k, s, a, "filesystem", dir); });
                });
}

void EspFeature::fs_flash() {
    if (!status_.hardware_armed("flash the filesystem image")) return;
    if (fs_last_.out.empty()) return status_.notify("Build the filesystem image first (Build the filesystem image…)", 1);
    if (fs_kind(fs_last_.out) != 1) return status_.notify(fs_last_.out + " is not there: build it again", 1);
    std::string chip, port;
    board(&chip, &port);
    if (!fs_last_.esp && fs_last_.offset < 0x10000000) return status_.notify("The image's address " + hex_u64(fs_last_.offset) + " is not in an RP2040's or RP2350's flash (0x10000000 on)", 1);
    device_run(devices_, tasks_, status_, claim(port, "flashing its filesystem image"), workspace_.work_root(), fs_flash_command(fs_last_.esp, chip, port, fs_last_.offset, path_there(fs_last_.out)), "Flash the filesystem image (" + fs_last_.name + ")", DeviceAfter::kAsWas, [this, esp = fs_last_.esp](int status) {
        if (status == 127) return status_.notify(esp ? "esptool is not installed" : "picotool is not installed", 1);
        if (status != 0) return status_.notify("The filesystem image was not written: the output is in its tab", 1);
        status_.notify("The filesystem image is on the board");
    });
}

void EspFeature::fs_pick() {
    const std::string root = workspace_.work_root();
    status_.ask_file("Filesystem image", root.empty() ? std::string() : root + "/", [this](const std::string& p) {
        if (p.empty()) return;
        std::string path = full_path(p), head;
        if (is_remote(path)) {  // (unpacked and listed here)
            const std::string here = cache_dir() + "/fsimage/" + leaf(path);
            std::string why;
            if (!fs_mkdirs(parent_of(here), &why) || !fs_copy(path, here, &why, {})) return status_.notify("Cannot fetch " + path + ": " + why, 1);
            path = here;
        }
        if (!fs_read(path, &head, 64 * 1024)) return status_.notify("Cannot read " + path, 1);
        const u64 size = fs_size(path);
        const FsKind k = fs_image_kind(head);
        if (k != FsKind::kUnknown) return fs_unpack(path, k, static_cast<u32>(size));
        // (no magic: SPIFFS, or one blit cannot tell; asked)
        status_.choose("What is " + leaf(path) + "?", {"SPIFFS", "LittleFS", "FAT"}, [this, path, size](int i) {
            if (i >= 0) fs_unpack(path, i == 0 ? FsKind::kSpiffs : i == 1 ? FsKind::kLittlefs : FsKind::kFat, static_cast<u32>(size));
        });
    });
}

bool EspFeature::board_of(Board* b) {
    if (const BuildTask* c = build_.board_config()) *b = c->board;
    if (!board(&b->chip, &b->port)) return false;
    b->flash = "esptool";
    return true;
}

bool EspFeature::here() {
    std::string chip, port;
    return board(&chip, &port);
}

void EspFeature::fs_save_then(std::function<void(const std::string&, const EspPart&, FsKind)> fn) {
    fs_partition_then([this, fn](const EspPart& p, FsKind kind) {
        Board b;
        board(&b.chip, &b.port);
        b.flash = "esptool";
        part_read("Read the " + p.name + " partition", p, "fsimage", claim(b.port, "reading its " + p.name + " partition"),
                  [b, p](const std::string& file) { return board_flash_save(b, p.offset, p.size, file).command; }, [fn, p, kind](const std::string& file) { fn(file, p, kind); });
    });
}

void EspFeature::fs_read_board() {
    if (!here()) return status_.notify("Reading the filesystem off a board is for ESP-IDF projects (an RP2040's: picotool save -r, then Show a filesystem image\xE2\x80\xA6)", 1);
    fs_save_then([this](const std::string& out, const EspPart& p, FsKind kind) {
        std::string head;
        fs_read(out, &head, 64 * 1024);
        const FsKind seen = fs_image_kind(head);
        fs_unpack(out, seen != FsKind::kUnknown ? seen : kind, p.size);
    });
}

// An image unpacked into a folder in the cache, then its files listed on a page.
void EspFeature::fs_unpack(const std::string& image, FsKind kind, u32 size) {
    const std::string dir = cache_dir() + "/fsimage/" + leaf(image) + ".files";
    const std::string root = workspace_.work_root();
    tasks_.run_command(root.empty() || is_remote(root) ? cache_dir() : root, esp_tools_sh() + fs_unpack_command(kind, image, size, dir), std::string("Unpack the ") + fs_kind_name(kind) + " image", [this, image, kind, dir](int status) {
        if (status == 127) return status_.notify(std::string(kind == FsKind::kLittlefs ? "mklittlefs" : kind == FsKind::kSpiffs ? "mkspiffs" : "mtools (mcopy)") + " is not installed", 1);
        if (status != 0) return status_.notify("The image could not be unpacked (not " + std::string(fs_kind_name(kind)) + ", or a different block size): the output is in its tab", 1);
        std::string md = "# " + leaf(image) + "\n\nA " + std::string(fs_kind_name(kind)) + " image, unpacked into `" + dir + "`.\n\n| File | Size |\n|---|---|\n";
        u64 total = 0;
        size_t n = 0;
        std::function<void(const std::string&, const std::string&)> walk = [&](const std::string& at, const std::string& rel) {
            for (const FsEntry& e : fs_list(at)) {
                const std::string path = at + "/" + e.name, r = rel.empty() ? e.name : rel + "/" + e.name;
                if (fs_kind(path) == 2) {
                    walk(path, r);
                } else {
                    const u64 s = fs_size(path);
                    total += s, ++n;
                    md += "| [" + r + "](" + file_uri(path) + ") | " + size_text(s) + " |\n";
                }
            }
        };
        walk(dir, "");
        md += "\n" + std::to_string(n) + (n == 1 ? " file, " : " files, ") + size_text(total) + ".\n";
        panels_.open_page("Files: " + leaf(image), md);
    });
}

}  // namespace blit
