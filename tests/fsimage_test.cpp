// Filesystem images (fsimage.hpp): kinds told from bytes, sizes read, and
// the command lines that build, unpack and flash one.
#include <cstdio>
#include <string>

#include "fsimage.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::string lfs(8192, '\xff');
    lfs.replace(8, 8, "littlefs");
    check("LittleFS", fs_kind_name(fs_image_kind(lfs)), "LittleFS");
    std::string lfs1(8192, '\xff');
    lfs1.replace(4096 + 8, 8, "littlefs");
    check("LittleFS, its superblock in block 1", fs_kind_name(fs_image_kind(lfs1)), "LittleFS");
    std::string fat(4096, '\0');
    fat[510] = '\x55', fat[511] = '\xAA';
    fat.replace(54, 5, "FAT12");
    check("FAT", fs_kind_name(fs_image_kind(fat)), "FAT");
    std::string fat32(4096, '\0');
    fat32[510] = '\x55', fat32[511] = '\xAA';
    fat32.replace(82, 5, "FAT32");
    check("FAT32", fs_kind_name(fs_image_kind(fat32)), "FAT");
    check("SPIFFS: no magic", fs_kind_name(fs_image_kind(std::string(8192, '\xff'))), "unknown");
    check("kinds by name", std::string(fs_kind_name(fs_kind_of("LittleFS"))) + " " + fs_kind_name(fs_kind_of("ffat")) + " " + fs_kind_name(fs_kind_of("spiffs")) + " " +
                               fs_kind_name(fs_kind_of("ext4")),
          "LittleFS FAT SPIFFS unknown");
    check("sizes", std::to_string(fs_size_of("1M")) + " " + std::to_string(fs_size_of("0x60000")) + " " + std::to_string(fs_size_of("512K")) + " " + std::to_string(fs_size_of("100")) + " " +
                       std::to_string(fs_size_of("2G")),
          "1048576 393216 524288 100 0");
    FsBuild b;
    b.dir = "/p/data", b.out = "/p/build/storage.bin", b.size = 0x100000;
    check("mklittlefs", fs_build_command(b), "mklittlefs -c /p/data -s 1048576 -b 4096 -p 256 /p/build/storage.bin");
    b.kind = FsKind::kSpiffs, b.idf_path = "/opt/esp-idf";
    check("spiffsgen.py", fs_build_command(b), "python3 /opt/esp-idf/components/spiffs/spiffsgen.py 1048576 /p/data /p/build/storage.bin --page-size 256 --block-size 4096");
    b.idf_path.clear(), b.idf_setup = "export IDF_PATH=/home/me/esp/esp-idf";
    check("spiffsgen.py of the ESP-IDF that builds the project", fs_build_command(b),
          "export IDF_PATH=/home/me/esp/esp-idf && python3 \"$IDF_PATH/components/spiffs/spiffsgen.py\" 1048576 /p/data /p/build/storage.bin --page-size 256 --block-size 4096");
    b.idf_setup.clear();
    check("mkspiffs", fs_build_command(b), "mkspiffs -c /p/data -s 1048576 -b 4096 -p 256 /p/build/storage.bin");
    b.kind = FsKind::kFat, b.idf_path = "/opt/esp-idf", b.dir = "/p/my files";
    check("wl_fatfsgen.py, a folder with a space", fs_build_command(b), "python3 /opt/esp-idf/components/fatfs/wl_fatfsgen.py '/p/my files' --partition_size 1048576 --output_file /p/build/storage.bin --sector_size 4096");
    // (as ESP-IDF 6.1's own build passes them: without the first, a name longer than 8.3 ends wl_fatfsgen.py)
    fs_fat_config("CONFIG_FATFS_LFN_HEAP=y\n# CONFIG_FATFS_SECTOR_512 is not set\nCONFIG_FATFS_SECTOR_4096=y\n", &b);
    b.dir = "/p/data";
    check("long names, as sdkconfig has them", fs_build_command(b), "python3 /opt/esp-idf/components/fatfs/wl_fatfsgen.py /p/data --long_name_support --partition_size 1048576 --output_file /p/build/storage.bin --sector_size 4096");
    fs_fat_config("CONFIG_FATFS_LFN_NONE=y\nCONFIG_FATFS_SECTOR_512=y\n", &b);
    check("none, and its sectors", std::to_string(b.long_names) + " " + std::to_string(b.sector), "0 512");
    const std::string esp = fs_flash_command(true, "esp32s3", "/dev/ttyACM0", 0x110000, "/p/build/storage.bin");
    check("esptool", esp.substr(esp.find("if command -v esptool ")),  // (after where it may be: esptools_test.cpp)
          "if command -v esptool >/dev/null 2>&1; then E=esptool; else E=esptool.py; fi; \"$E\" --chip esp32s3 -p /dev/ttyACM0 write_flash 0x110000 /p/build/storage.bin");
    check("picotool", fs_flash_command(false, "", "", 0x10100000, "/p/build/filesystem.bin"), "picotool load -t bin -o 0x10100000 /p/build/filesystem.bin && picotool reboot");
    if (!failed) std::printf("fsimage: all passed\n");
    return failed ? 1 : 0;
}
