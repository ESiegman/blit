// libFuzzer: archives read as folders (archive.hpp): a zip, a tar, a
// .tar.gz or a .tar.zst, by the first byte (as a file's name would say),
// listed, and each file in it taken out.
#include <cstdint>
#include <string>
#include <string_view>

#include "archive.hpp"
#include "fsio.hpp"

// (Taking an archive out into a folder is not fuzzed: what writes files,
// stood in for here rather than fsio.cpp and all it takes.)
bool blit::fs_mkdirs(const std::string&, std::string*) { return false; }
bool blit::fs_write(const std::string&, std::string_view, std::string*, unsigned) { return false; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    static const char* const kNames[] = {"a.zip", "a.tar", "a.tar.gz", "a.tar.zst"};
    const char* name = kNames[data[0] % 4];
    blit::Archive a;
    std::string why;
    if (!blit::archive_read(std::string(reinterpret_cast<const char*>(data + 1), size - 1), name, &a, &why, 64u << 20)) return 0;
    (void)blit::archive_folder(a, "");
    for (const blit::ArchiveEntry& e : a.entries) {
        if (e.dir || e.size > (64u << 20)) continue;
        std::string out;
        (void)blit::archive_take(a, e, &out, &why);
    }
    return 0;
}
