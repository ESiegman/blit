// libFuzzer: the binary inspector's readers (binfile.hpp), through the one
// entry they have: the bytes read as the format their name and first bytes
// say (ELF, Mach-O and its universal files, an archive, a firmware image,
// what holds other files, a linker's map), then what is worked out of any of
// them: each symbol's name and place, an object file's relocations, its
// bytes in memory, the objects a map gives, what differs between it and
// itself (bindiff.hpp), and the files in it, each read the same way.
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>

#include "bindiff.hpp"
#include "binfile.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "sizemap.hpp"
#include "split.hpp"

// (Taking one of the files out is not what is fuzzed.)
bool blit::fs_mkdirs(const std::string&, std::string*) { return false; }
bool blit::fs_write(const std::string&, std::string_view, std::string*, unsigned) { return false; }

namespace {

volatile size_t kept;  // (so that none of what is worked out is left out)

void look(const blit::BinFile& f, int depth) {
    size_t n = 0;
    for (size_t i = 0; i < f.symbols.size(); ++i) {
        const blit::BinSymbol& s = f.symbols[i];
        n += f.name_of(i).size() + f.places.at(s.from).size() + f.places.at(s.source).size();
        if (i < 64) n += f.symbol_at(s.addr) != nullptr;
    }
    // (Every byte a view points to is there to be read.)
    for (const blit::BinSection& s : f.sections)
        for (const char c : s.bytes.substr(0, 1u << 16)) n += static_cast<unsigned char>(c);
    for (const blit::BinSegment& s : f.segments)
        if (!s.bytes.empty()) n += static_cast<unsigned char>(s.bytes.front()) + static_cast<unsigned char>(s.bytes.back());
    if (f.fixes) n += f.fixes().size();
    if (f.refs) n += f.refs().size();
    if (f.slots) n += f.slots().size();
    if (!depth && f.symbols.size() < 4096) n += blit::bin_diff(f, f).changes.size();
    n += f.loaded() + blit::bin_image(f).total() + blit::bin_pieces(f).size();
    if (f.tree) n += blit::bin_map_objects(f, *f.tree).size();
    kept = n;
    std::string why;
    for (size_t i = 0; i < std::min<size_t>(f.parts.size(), 4) && depth < 2; ++i)
        if (const auto part = blit::bin_part(f, i, &why)) look(*part, depth + 1);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const auto bytes = std::make_shared<const std::string>(fuzz::bytes(data, size));
    for (const char* name : {"image", "image.bin", "image.map"}) {
        blit::BinInput in;
        in.name = name, in.bytes = bytes;
        std::string why;
        if (const auto f = blit::bin_read(std::move(in), &why)) look(*f, 0);
    }
    return 0;
}
