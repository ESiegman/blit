#pragma once

// Filesystem images for a board's flash (appfsimage.cpp): LittleFS, SPIFFS
// and FAT, as ESP-IDF's partitions and an RP2040's or RP2350's flash hold
// them. What an image is, told from its bytes; and the command lines that
// build one from a folder (mklittlefs, ESP-IDF's spiffsgen.py and
// fatfsgen.py) and write one to the board (esptool, picotool). Nothing here
// runs anything. (Its files: fsfiles.hpp.)

#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

enum class FsKind { kUnknown, kLittlefs, kSpiffs, kFat };
const char* fs_kind_name(FsKind k);  // "LittleFS", "SPIFFS", "FAT"
FsKind fs_kind_of(std::string_view word);  // "littlefs", "spiffs", "fat" (and "ffat", "vfat")

// LittleFS: "littlefs" in its superblock (bytes 8 to 15 of block 0 or 1);
// FAT: a boot sector (0x55AA at 510, "FAT" in its file system type), or
// ESP-IDF's wear levelling in front of one (a sector of it first);
// else unknown (SPIFFS has no magic).
FsKind fs_image_kind(std::string_view bytes);

struct FsBuild {
    FsKind kind = FsKind::kLittlefs;
    std::string dir, out;  // the folder of files; the image written
    u32 size = 0;          // the partition's (or region's) size
    u32 block = 4096, page = 256;
    std::string idf_path;  // ($IDF_PATH: ESP-IDF's spiffsgen.py and fatfsgen.py)
    std::string idf_setup;  // else a shell command that sets it, and ESP-IDF's Python (its build tasks' own: BuildTask::setup)
    bool wear_levelling = true;  // (FAT for ESP-IDF's esp_vfs_fat_spiflash: in its wear-levelling layer)
    bool long_names = false;     // (FAT: names longer than 8.3)
    u32 sector = 4096;           // (FAT's)
};
// How an ESP-IDF project's sdkconfig has its FAT made, as ESP-IDF's own
// fatfs_create_spiflash_image reads it: long names, and the sector's size.
void fs_fat_config(std::string_view sdkconfig, FsBuild* b);
// A shell command line (its words quoted) that builds the image.
std::string fs_build_command(const FsBuild& b);
// One that writes it to an ESP32: esptool's write_flash at the offset, chip
// and port when known. (An RP2040's or RP2350's: boardcmd.hpp's pico_flash_load.)
std::string fs_flash_command(const std::string& chip, const std::string& port, u32 offset, const std::string& image);

// "1M", "0x100000", "512K", "1048576": bytes; 0 if none.
u32 fs_size_of(std::string_view s);

}  // namespace blit
