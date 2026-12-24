// libFuzzer: what is inside a file (nest.hpp): everything found among the
// bytes, each opened down to its files, a kind the search would not have
// chosen tried too (the first byte says which), and the checks stored in
// them (checksum.hpp) worked out.
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "archive.hpp"
#include "checksum.hpp"
#include "fsio.hpp"
#include "nest.hpp"

// (Nothing is written: stood in for here rather than fsio.cpp and all it takes.)
bool blit::fs_mkdirs(const std::string&, std::string*) { return false; }
bool blit::fs_write(const std::string&, std::string_view, std::string*, unsigned) { return false; }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    const auto held = std::make_shared<const std::string>(reinterpret_cast<const char*>(data + 1), size - 1);
    std::vector<blit::NestFound> found = blit::nest_find(*held, {});
    blit::NestFound chosen;
    chosen.kind = blit::nest_kinds()[data[0] % blit::nest_kinds().size()], chosen.size = held->size();
    found.push_back(chosen);
    for (const blit::NestFound& f : found) {
        blit::Archive a;
        std::string why, out;
        if (!blit::nest_open(f, *held, held, "a", &a, &why)) continue;
        int taken = 0;
        for (const blit::ArchiveEntry& e : a.entries)
            if (e.size <= (16u << 20) && ++taken <= 50) (void)blit::archive_take(a, e, &out, &why);
    }
    (void)blit::check_stored(*held, {});
    return 0;
}
