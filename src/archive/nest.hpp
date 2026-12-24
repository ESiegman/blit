#pragma once
// What is inside a file: the archives, filesystems, packed streams, boot
// images and programs found among its bytes wherever they start, and each
// opened down to its files. A kind is a NestKind (nest_kinds() lists them; a
// new one is a file of its own here and a row there): the bytes it is known
// by, a check of its header strict enough that chance does not pass it, and
// how it is opened, as an Archive (archive.hpp), so that what is done with
// an archive's files is done with a filesystem's. Pure: bytes in, no disk,
// no window. All of it is read from files nobody vouches for: every offset
// is checked against the bytes there are.
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "archive.hpp"
#include "common.hpp"

namespace blit {

struct NestKind;

// A piece of the bytes a partition table gives a name to.
struct NestRegion {
    std::string name;  // "storage"
    std::string what;  // its type as the table says it ("spiffs", "Linux filesystem")
    u64 at = 0, size = 0;
};

struct NestFound {
    const NestKind* kind = nullptr;  // (null: a partition of a kind not known)
    u64 at = 0, size = 0;            // (in the bytes looked through)
    std::string what;                // its header in words ("4.0, xz, 214 files")
    std::string name;                // what a partition table calls it, or its own header
    std::vector<NestRegion> regions;  // (a partition table's)
};

struct NestKind {
    enum Is : u8 { kFilesystem, kArchive, kPacked, kImage, kProgram, kTable };
    const char* name;    // "SquashFS"
    Is is;
    const char* ending;  // what a file of its own is called by (".squashfs")
    std::vector<std::string_view> magics;  // ({}: none; found only by `hint`, or as a whole file)
    u32 magic_at;                          // where they are from its start
    // Whether one starts at all[at], its header read into *f (size, what);
    // it may be asked of any bytes the magic is in.
    bool (*here)(std::string_view all, u64 at, NestFound* f);
    // Its files, `held` keeping `bytes` (a view of what is there from its
    // start to its end) alive. Null: it is no container; its bytes are the file.
    bool (*open)(std::string_view bytes, std::shared_ptr<const void> held, const std::string& name, Archive* out, std::string* why);
    const char* hint;  // the partition type that says it is one ("spiffs"; "": none does)
};
// All of them, in the order they are asked.
const std::vector<const NestKind*>& nest_kinds();
const char* nest_is(NestKind::Is is);  // "filesystem"

// What a whole file is, by its content (no kind: none of them).
NestFound nest_of(std::string_view bytes);
// Whether one is all there is of the bytes, but for what fills a block up
// after it (zeros, or an erased flash's ones).
bool nest_whole(const NestFound& f, std::string_view all);
// Everything found in the bytes, by where it starts. What is inside another
// is left for when that one is opened; a partition table's pieces are looked
// in, and named. Of a program, what is in it: it is not itself in the list.
std::vector<NestFound> nest_find(std::string_view bytes, std::stop_token stop);
// One of them opened.
bool nest_open(const NestFound& f, std::string_view all, std::shared_ptr<const void> held, const std::string& name, Archive* out, std::string* why);

// The hashes a FIT image (.itb) says each of its images has, by the bytes
// of both in the file (`b` from its start).
struct NestFitHash {
    std::string image, kind;  // "kernel", "sha256"
    u64 at = 0, size = 0, from = 0, len = 0;
};
std::vector<NestFitHash> nest_fit_hashes(std::string_view b);

// The kinds, a file to each or to a few alike.
extern const NestKind kNestSquashfs, kNestLittlefs, kNestSpiffs, kNestFat, kNestExt;
extern const NestKind kNestZip, kNestTar, kNestCpio, kNestAr;
extern const NestKind kNestUimage, kNestDeviceTree, kNestMcuboot, kNestEsp, kNestElf;
extern const NestKind kNestEspTable, kNestMbr, kNestGpt;

// What the readers share.
constexpr u64 kNestMost = u64{1} << 30;       // (one file, or one stream, unpacked)
constexpr size_t kNestFiles = 200'000;        // (entries read of one)
std::string nest_plain(std::string_view text, size_t most = 64);  // a header's text made fit to show: its NUL the end, no control characters
bool nest_name_ok(std::string_view name);     // a file's name in a folder (not "", ".", "..", nor with a slash)
// Archive::take where a file's bytes are `size` of `b` from `at`, as they are.
decltype(Archive::take) nest_slices(std::string_view b, std::shared_ptr<const void> held);
void nest_sort(Archive* a);                   // its entries by path, each folder before what is in it

}  // namespace blit
