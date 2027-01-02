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
#include "fsfiles.hpp"
#include "fsimage.hpp"
#include "fsio.hpp"
#include "mdtext.hpp"
#include "missing.hpp"
#include "uri.hpp"

namespace blit {

namespace {

constexpr u64 kImageMost = u64{256} << 20;  // (an image read into memory: larger than any board's flash)

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string host_of(const std::string& path) {
    std::string host, there;
    split_remote(path, &host, &there);
    return host;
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
        status_.ask_folder("Files for the image", root + "/" + (fs_kind(root + "/data") == 2 ? "data/" : ""), [root, fn](const std::string& p) -> std::string {
            if (p.empty()) return {};
            const std::string dir = full_path(p);
            if (fs_kind(dir) != 2) return dir + " is not a folder";
            if (host_of(dir) != host_of(root)) return dir + " is not on the project's machine, where the image is built";
            fn(dir);
            return {};
        });
    };
    auto go = [this, root, esp](FsKind kind, u32 size, u32 offset, const std::string& name, const std::string& dir) {
        FsBuild b;
        b.kind = kind, b.dir = path_there(dir), b.size = size;
        if (esp) {
            // (ESP-IDF's scripts, from the ESP-IDF that builds the project:
            // blit is seldom started from a shell that has its IDF_PATH.)
            if (workspace_.build_root() == root)
                for (const BuildTask& t : build_.build_tasks())
                    if (t.system == "ESP-IDF" && b.idf_setup.empty()) b.idf_setup = t.setup;
            if (const char* idf = std::getenv("IDF_PATH"); b.idf_setup.empty() && idf && *idf && !is_remote(root)) b.idf_path = idf;  // (this machine's)
            std::string sdk;
            fs_read(root + "/sdkconfig", &sdk, 1 << 20);
            fs_fat_config(sdk, &b);
        }
        const std::string outdir = root + "/build";
        std::string why;
        (void)fs_mkdirs(outdir, &why);  // (what is made in it says if this failed)
        const std::string out = outdir + "/" + esp_part_file(name) + ".bin";
        b.out = path_there(out);
        // (What is flashed is an image built well, at the address it was built
        // for: one being written over is that no more.)
        if (fs_last_.out == out) fs_last_ = {};
        tasks_.run_command(root, esp_tools_sh() + fs_build_command(b), std::string("Build the ") + fs_kind_name(kind) + " image (" + name + ")", [this, last = FsLast{kind, out, size, offset, esp, name}, kind, host = host_of(root)](int status) {
            if (status == 127)
                return status_.notify(not_installed(kind == FsKind::kLittlefs ? "mklittlefs" : kind == FsKind::kSpiffs ? "mkspiffs" : "mtools", host) +
                                  (kind == FsKind::kSpiffs ? " (nor ESP-IDF's spiffsgen.py)" : kind == FsKind::kFat ? " (nor ESP-IDF's fatfsgen.py)" : ""),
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
                [this, with_folder, go](const std::string& typed) -> std::string {
                    char kind[32] = "", size[32] = "", addr[32] = "";
                    if (std::sscanf(typed.c_str(), "%31s %31s %31s", kind, size, addr) != 3) return "Type the kind, size and address: littlefs 1M 0x10100000";
                    const FsKind k = fs_kind_of(kind);
                    const u32 s = fs_size_of(size), a = static_cast<u32>(std::strtoul(addr, nullptr, 0));
                    if (k == FsKind::kUnknown || !s) return "Not a kind (littlefs, spiffs, fat) and a size: " + typed;
                    fs_typed_ = typed;
                    with_folder([go, k, s, a](const std::string& dir) { go(k, s, a, "filesystem", dir); });
                    return {};
                });
}

void EspFeature::fs_flash() {
    if (!status_.hardware_armed("flash the filesystem image")) return;
    if (fs_last_.out.empty()) return status_.notify("Build the filesystem image first (Build the filesystem image…)", 1);
    if (fs_kind(fs_last_.out) != 1) return status_.notify(fs_last_.out + " is not there: build it again", 1);
    std::string chip, port;
    board(&chip, &port);
    if (!fs_last_.esp && fs_last_.offset < 0x10000000) return status_.notify("The image's address " + hex_u64(fs_last_.offset) + " is not in an RP2040's or RP2350's flash (0x10000000 on)", 1);
    if (fs_last_.esp) return fs_put(claim(port, "flashing its filesystem image"), fs_flash_command(chip, port, fs_last_.offset, path_there(fs_last_.out)));
    // (An RP2040's or RP2350's: the board's of the run configuration or the project's, which picotool finds by its serial number.)
    const std::string root = workspace_.work_root();
    Board b;
    if (const BuildTask* c = build_.board_config()) b = c->board;
    probe_located(tasks_, b, root, [this, root, at = fs_last_.offset, file = path_there(fs_last_.out)](const Board& to) {
        fs_put(board_claim(to, root, "flashing its filesystem image"), pico_flash_load(to, at, file));
    });
}

void EspFeature::fs_put(const DeviceClaim& want, const std::string& command) {
    device_run(devices_, tasks_, status_, want, workspace_.work_root(), command, "Flash the filesystem image (" + fs_last_.name + ")", DeviceAfter::kAsWas, [this, esp = fs_last_.esp](int status) {
        if (status == 127) return status_.notify(not_installed_for(esp ? "esptool" : "picotool", workspace_.work_root()), 1);
        if (status != 0) return status_.notify("The filesystem image was not written: the output is in its tab", 1);
        status_.notify("The filesystem image is on the board");
    });
}

void EspFeature::fs_pick() {
    const std::string root = workspace_.work_root();
    status_.ask_file("Filesystem image", root.empty() ? std::string() : root + "/", [this](const std::string& p) -> std::string {
        if (p.empty()) return {};
        std::string path = full_path(p), head;
        if (is_remote(path)) {  // (unpacked and listed here)
            const std::string here = cache_dir() + "/fsimage/" + leaf(path);
            std::string why;
            if (!fs_mkdirs(parent_of(here), &why) || !fs_copy(path, here, &why, {})) return "Cannot fetch " + path + ": " + why;
            path = here;
        }
        if (!fs_read(path, &head, 64 * 1024)) return "Cannot read " + path;
        const FsKind k = fs_image_kind(head);
        if (k != FsKind::kUnknown) return fs_unpack(path, k), std::string();
        // (no magic: SPIFFS, or one blit cannot tell; asked)
        status_.choose("What is " + leaf(path) + "?", {"SPIFFS", "LittleFS", "FAT"}, [this, path](int i) {
            if (i >= 0) fs_unpack(path, i == 0 ? FsKind::kSpiffs : i == 1 ? FsKind::kLittlefs : FsKind::kFat);
        });
        return {};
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
    fs_save_then([this](const std::string& out, const EspPart&, FsKind kind) {
        std::string head;
        fs_read(out, &head, 64 * 1024);
        const FsKind seen = fs_image_kind(head);
        fs_unpack(out, seen != FsKind::kUnknown ? seen : kind);
    });
}

// An image's files written into a folder in the cache, then listed on a page.
void EspFeature::fs_unpack(const std::string& image, FsKind kind) {
    const std::string dir = cache_dir() + "/fsimage/" + leaf(image) + ".files";
    tasks_.job([this, image, kind, dir](std::stop_token stop) -> std::function<void()> {
        const std::string name = fs_kind_name(kind);
        std::string bytes, why;
        Archive a;
        const bool ok = fs_read_whole(image, &bytes, &why, kImageMost, stop) && fs_image_files(std::make_shared<const std::string>(std::move(bytes)), kind, &a, &why);
        std::string md = "# " + leaf(image) + "\n\nA " + name + " image, unpacked into `" + dir + "`.\n\n| File | Size |\n|---|---|\n";
        if (ok) {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);  // (what an image of that name held before)
            u64 total = 0;
            size_t n = 0;
            for (const auto& [e, to] : archive_part(a, "")) {
                if (stop.stop_requested()) return [] {};
                const std::string path = dir + "/" + to;
                std::string file, no;
                if (e->dir) {
                    (void)fs_mkdirs(path, &no);  // (a file in it says if this failed)
                    continue;
                }
                if (!archive_take(a, *e, &file, &no) || !fs_mkdirs(parent_of(path), &no) || !fs_write(path, file, &no)) {
                    md += "| " + md_cell(md_escape(to)) + " | not read: " + md_cell(md_escape(no)) + " |\n";
                    continue;
                }
                total += file.size(), ++n;
                md += "| " + md_cell(md_link(to, file_uri(path))) + " | " + size_text(file.size()) + " |\n";
            }
            md += "\n" + std::to_string(n) + (n == 1 ? " file, " : " files, ") + size_text(total) + ".\n";
        }
        return [this, ok, why, name, image, md = std::move(md)] {
            if (!ok) return status_.notify(leaf(image) + " could not be read as " + name + ": " + why, 1);
            panels_.open_page("Files: " + leaf(image), md);
        };
    });
}

}  // namespace blit
