#pragma once

// An ESP32's partition table and NVS (appesp.cpp): partitions.csv read as
// ESP-IDF's gen_esp32part.py reads it (offsets left out worked out, sizes
// with K and M), the binary table as the build or the board has it, and an
// NVS partition's pages read into its namespaces' keys and values, as
// ESP-IDF's nvs_flash writes them. Nothing here runs anything.

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct EspPart {
    std::string name, type, subtype;  // (type and subtype by name where they have one, else as numbers: "0x40")
    u32 offset = 0, size = 0;
    bool encrypted = false, readonly = false;
    int line = 0;          // (the CSV's line, from 1; 0 from a binary table)
    std::string problem;   // what is wrong with it ("" none)
};

// partitions.csv: its partitions, offsets filled in; what could not be read
// goes in errors ("line 4: ..."). flash: the flash's size in bytes (0: not
// known), for partitions that run past its end. table_offset: where the
// table itself is (CONFIG_PARTITION_TABLE_OFFSET, 0x8000 by default).
std::vector<EspPart> esp_parts_csv(std::string_view text, u32 flash, std::vector<std::string>* errors, u32 table_offset = 0x8000);
// The name of a file kept for a partition: its own, with what a path or a
// shell would read otherwise (a slash, a dot first) as "_".
std::string esp_part_file(std::string_view name);
// The binary table (partition-table.bin, or 0xC00 bytes read at 0x8000).
std::vector<EspPart> esp_parts_bin(std::string_view bytes);
// ESP-IDF's built-in tables (CONFIG_PARTITION_TABLE_SINGLE_APP, _LARGE, _TWO_OTA).
std::string esp_parts_builtin(std::string_view which);
// The flash's size from sdkconfig (CONFIG_ESPTOOLPY_FLASHSIZE="4MB"), 0 if none.
u32 esp_flash_size(std::string_view sdkconfig);
// sdkconfig's value of a key ("" if none; quotes taken off).
std::string sdkconfig_value(std::string_view sdkconfig, std::string_view key);
std::string esp_parts_markdown(const std::string& title, const std::vector<EspPart>& parts, u32 flash, const std::vector<std::string>& errors);

struct NvsEntry {
    std::string ns, key, type;  // type: u8 i8 u16 ... str blob
    std::string value;          // as text: a number, a string, a blob's bytes in hex (the first 32)
    u32 size = 0;               // (a string's or a blob's bytes)
};
struct NvsImage {
    std::vector<NvsEntry> entries;
    u32 pages = 0, active = 0, full = 0, empty = 0, erased_entries = 0, used_entries = 0;
    std::string problem;  // ("" none: what could not be read)
};
NvsImage nvs_read(std::string_view bytes);
std::string nvs_markdown(const std::string& title, const NvsImage& nvs);

}  // namespace blit
