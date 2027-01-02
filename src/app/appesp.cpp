// An ESP32's partition table and NVS (espparts.hpp). "Show the partition
// table (ESP-IDF)" reads the project's: the CSV in front, else the one
// sdkconfig names (CONFIG_PARTITION_TABLE_CUSTOM_FILENAME) or ESP-IDF's
// built-in one it picks, else partitions.csv; offsets worked out, each
// partition's end and size, and what is wrong (overlaps, alignment, past
// the end of the flash sdkconfig sets) on a page. "Read the NVS from the
// board (ESP-IDF)" reads the nvs partition off the board with esptool (the
// board's port and chip from its run configuration) and shows its
// namespaces, keys and values; "Show an NVS image…" does the same for a
// file (nvs_partition_gen.py's, or a dump).

#include "appesp.hpp"
#include "strutil.hpp"
#include "flash.hpp"
#include "flashparts.hpp"
#include "build.hpp"
#include "espparts.hpp"
#include "esptools.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"

#include <unistd.h>

namespace blit {

namespace {

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

// The table Arduino's ESP32 core chose for a sketch, as its build leaves it
// beside the ELF ("": none).
std::string EspFeature::arduino_table(const std::string& root) {
    if (root.empty()) return {};
    std::vector<std::string> dirs = {root + "/build"};
    if (const BuildTask* c = build_.board_config()) dirs.insert(dirs.begin(), parent_of(c->elf(root)));
    for (const std::string& d : dirs)
        if (fs_kind(d + "/flash_args") == 1 && fs_kind(d + "/partitions.csv") == 1) return d + "/partitions.csv";
    return {};
}

// The project's partition table: its parts, where it came from, the flash's size.
bool EspFeature::parts_find(std::vector<EspPart>* parts, std::string* from, u32* flash, std::vector<std::string>* errors) {
    const std::string front = docs_.front_path();
    const std::string* rootp = workspace_.open_folder();
    std::string root = workspace_.build_root();
    if (root.empty() && rootp) root = *rootp;
    std::string sdk;
    if (!root.empty()) fs_read(root + "/sdkconfig", &sdk, 1 << 20);
    *flash = esp_flash_size(sdk);
    u64 table_offset = 0x8000;
    if (const std::string o = sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_OFFSET"); !o.empty()) table_offset = std::strtoull(o.c_str(), nullptr, 0);
    std::string text;
    if (front.ends_with(".csv") && fs_read(front, &text) && (text.find(", app") != std::string::npos || text.find(",app") != std::string::npos ||
                                                                                                        text.find("nvs") != std::string::npos)) {
        *from = front;
    } else if (sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_CUSTOM") == "y") {
        *from = root + "/" + sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME");
        if (!fs_read(*from, &text)) return status_.notify("sdkconfig names " + *from + ", which is not there", 1), false;
    } else if (sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_TWO_OTA") == "y") {
        text = esp_parts_builtin("two_ota"), *from = "ESP-IDF's two-OTA table (sdkconfig)";
    } else if (sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE") == "y") {
        text = esp_parts_builtin("large"), *from = "ESP-IDF's large single-app table (sdkconfig)";
    } else if (!root.empty() && fs_read(root + "/partitions.csv", &text)) {
        *from = root + "/partitions.csv";
    } else if (const std::string built = sdk.empty() ? arduino_table(root) : std::string(); !built.empty() && fs_read(built, &text)) {
        *from = built;
        FlashImage img;
        std::string name, why;
        if (const std::string dir = parent_of(built); esp_build_image(dir, dir, &img, &name, &why))
            for (size_t k = 0; k + 1 < img.options.size(); ++k)
                if (u64 size = 0; img.options[k] == "--flash-size" && flash_number(img.options[k + 1], &size)) *flash = static_cast<u32>(size);
    } else if (!sdk.empty()) {
        text = esp_parts_builtin("single"), *from = "ESP-IDF's single-app table (sdkconfig)";
    } else {
        return status_.notify("No partition table: open partitions.csv, a folder with an ESP-IDF project's sdkconfig, or an Arduino sketch that is built", 1), false;
    }
    *parts = esp_parts_csv(text, *flash, errors, static_cast<u32>(table_offset));
    return true;
}

void EspFeature::parts_show() {
    std::vector<EspPart> parts;
    std::vector<std::string> errors;
    std::string from;
    u32 flash = 0;
    if (!parts_find(&parts, &from, &flash, &errors)) return;
    panels_.open_page("Partitions: " + leaf(from), esp_parts_markdown(from, parts, flash, errors));
}

void EspFeature::nvs_show_file(const std::string& path) {
    std::string bytes;
    if (!fs_read(path, &bytes, 64u << 20)) return status_.notify("Cannot read " + path, 1);
    panels_.open_page("NVS: " + leaf(path), nvs_markdown(path, nvs_read(bytes)));
}

void EspFeature::nvs_pick() {
    const std::string* root = workspace_.open_folder();
    status_.ask_file("NVS image", root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (!p.empty()) nvs_show_file(full_path(p));
    });
}

// The nvs partition read off the board with esptool, then shown.
void EspFeature::nvs_read_board() {
    std::vector<EspPart> parts;
    std::vector<std::string> errors;
    std::string from;
    u32 flash = 0;
    if (!parts_find(&parts, &from, &flash, &errors)) return;
    const EspPart* nvs = nullptr;
    for (const EspPart& p : parts)
        if (p.type == "data" && p.subtype == "nvs" && (!nvs || p.name == "nvs")) nvs = &p;
    if (!nvs) return status_.notify("The partition table has no nvs partition", 1);
    std::string chip, port;
    if (const BuildTask* c = build_.board_config()) chip = c->board.chip, port = c->board.port;
    for (char& ch : chip) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    std::erase(chip, '-');
    std::string root = workspace_.build_root();
    if (root.empty() && workspace_.open_folder()) root = *workspace_.open_folder();
    if (!is_remote(root)) port = esp_port_here(chip, port);
    char range[64];
    std::snprintf(range, sizeof range, "0x%x 0x%x", nvs->offset, nvs->size);
    part_read("Read the NVS (" + nvs->name + ")", *nvs, "nvs", claim(port, "reading its NVS"), [chip, port, range = std::string(range)](const std::string& file) {
        return esptool_sh(chip.starts_with("esp32") ? chip : std::string(), port) + " read_flash " + range + " " + sh_word(file);
    }, [this](const std::string& file) { nvs_show_file(file); });
}

void EspFeature::part_read(const std::string& what, const EspPart& p, const std::string& kept, DeviceClaim claim, const std::function<std::string(const std::string& file)>& command,
                           std::function<void(const std::string& file)> then) {
    std::string root = workspace_.work_root();
    const std::string dir = cache_dir() + "/" + kept, name = esp_part_file(p.name) + ".bin";
    std::string why;
    if (cache_dir().empty() || !fs_mkdirs(dir, &why)) return status_.notify("Nowhere to keep what is read" + (why.empty() ? std::string() : ": " + why), 1);
    if (root.empty()) root = dir;
    // (A project on another machine: esptool runs there, so it writes there,
    // and the file is fetched, and not left behind: an NVS holds passwords.)
    const std::string file = dir + "/" + name, out = is_remote(root) ? project_state(root, kept) + "/" + std::to_string(::getpid()) + "-" + name : file;
    if (is_remote(out) && !fs_mkdirs(parent_of(out), &why)) return status_.notify("Nowhere to keep what is read: " + why, 1);
    fs_forget(file);
    device_run(devices_, tasks_, status_, claim, root, command(path_there(out)), what, DeviceAfter::kAsWas, [this, out, file, part = p.name, then = std::move(then)](int status) {
        if (status == 127) return status_.notify(not_installed_for("esptool", workspace_.work_root()), 1);
        if (status != 0) {
            if (out != file) fs_forget(out);
            return status_.notify("esptool could not read the " + part + " partition: its output is in its tab", 1);
        }
        if (out == file) return then(file);
        tasks_.job([this, out, file, then](std::stop_token stop) -> std::function<void()> {
            std::string err;
            const bool ok = fs_copy(out, file, &err, stop);
            fs_forget(out);
            return [this, ok, err, file, then] {
                if (!ok) return status_.notify("What esptool read could not be fetched: " + err, 1);
                then(file);
            };
        });
    });
}

}  // namespace blit
