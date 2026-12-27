// The files in a filesystem image (fsfiles.hpp), from images the
// filesystems' own tools made (tests/nest) and an ESP32-S3 wrote
// (tests/fsfiles: its FAT partition after forty appends to a file, which
// moved ESP-IDF's wear levelling five sectors on; its SPIFFS partition,
// built by ESP-IDF's spiffsgen.py and appended to).
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include "fsfiles.hpp"
#include "fsio.hpp"
#include "unpack.hpp"

using namespace blit;

static int failed = 0;
static std::string dir;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::shared_ptr<const std::string> image(const std::string& name) {
    std::string packed, out, why;
    u64 used = 0;
    if (!fs_read_whole(dir + "/" + name, &packed, &why, u64{16} << 20, {}) || !unpack_xz(packed, u64{16} << 20, &out, &used, &why)) check(name.c_str(), why, "read");
    return std::make_shared<const std::string>(std::move(out));
}

// Each file, its size and its last line; or why there are none.
static std::string files(const std::shared_ptr<const std::string>& bytes, FsKind kind) {
    Archive a;
    std::string why, out;
    if (!fs_image_files(bytes, kind, &a, &why)) return why;
    std::ranges::sort(a.entries, {}, &ArchiveEntry::path);
    for (const ArchiveEntry& e : a.entries) {
        std::string b;
        if (e.dir) continue;
        out += e.path + " " + std::to_string(e.size);
        if (!archive_take(a, e, &b, &why)) {
            out += " " + why + "\n";
            continue;
        }
        while (b.ends_with('\n')) b.pop_back();
        out += " " + b.substr(b.rfind('\n') + 1) + "\n";
    }
    return out;
}

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests";
    const auto fat = image("fsfiles/esp32s3-fat.bin.xz");
    check("a FAT its wear levelling has moved", files(fat, FsKind::kFat),
          "LOG.TXT 304 started\nReadings of today.txt 430 reading 39\nhello.txt 21 hello from the image\npid.json 12 {\"kp\": 1.5}\n");
    check("a board's SPIFFS", files(image("fsfiles/esp32s3-spiffs.bin.xz"), FsKind::kSpiffs), "hello.txt 21 hello from the image\nlog.txt 312 started\npid.json 12 {\"kp\": 1.5}\n");
    check("FAT with no layer under it", files(image("nest/root.fat12.xz"), FsKind::kFat).substr(0, 1), "a");
    check("LittleFS", files(image("nest/root.littlefs.xz"), FsKind::kLittlefs).substr(0, 1), "a");
    check("not what it is said to be", files(fat, FsKind::kLittlefs), "no LittleFS filesystem is in it");
    check("nor anything", files(std::make_shared<const std::string>(), FsKind::kFat), "no FAT filesystem is in it");
    if (!failed) std::printf("fsfiles: all passed\n");
    return failed ? 1 : 0;
}
