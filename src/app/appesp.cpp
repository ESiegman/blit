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
#include "build.hpp"
#include "espparts.hpp"
#include "fsio.hpp"
#include "remote.hpp"

#include <unistd.h>

namespace blit {

namespace {

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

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
    } else if (!sdk.empty()) {
        text = esp_parts_builtin("single"), *from = "ESP-IDF's single-app table (sdkconfig)";
    } else {
        return status_.notify("No partition table: open partitions.csv, or a folder with an ESP-IDF project's sdkconfig", 1), false;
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
    const std::string dir = cache_dir() + "/nvs";
    std::string why;
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    const std::string out = dir + "/" + nvs->name + ".bin";
    char range[64];
    std::snprintf(range, sizeof range, "0x%x 0x%x", nvs->offset, nvs->size);
    const std::string cmd = "if command -v esptool >/dev/null 2>&1; then E=esptool; else E=esptool.py; fi; \"$E\"" +
                            (chip.starts_with("esp32") ? " --chip " + sh_word(chip) : std::string()) + (port.empty() ? std::string() : " -p " + sh_word(port)) + " read_flash " +
                            range + " " + sh_word(out);
    ::unlink(out.c_str());
    device_run(devices_, tasks_, status_, claim(port, "reading its NVS"), root.empty() ? dir : root, cmd, "Read the NVS (" + nvs->name + ")", DeviceAfter::kAsWas, [this, out, name = nvs->name](int status) {
        if (status != 0) return status_.notify("esptool could not read the " + name + " partition: its output is in its tab", 1);
        nvs_show_file(out);
    });
}

}  // namespace blit
