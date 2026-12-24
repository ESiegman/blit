#pragma once
// Packed bytes unpacked, whatever packed them: gzip, zlib, xz, LZMA, zstd,
// LZ4 and bzip2, each a row of packings() (a new one is a row there). A
// stream is read from its first byte and says how many it took, so that one
// found in the middle of a firmware image has an end. Pure: bytes in, bytes
// out; a damaged or a lying stream is an answer, never more than `most`
// bytes made of it.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Packing {
    const char* name;                      // "gzip"
    const char* ending;                    // what its files end in (".gz")
    std::vector<std::string_view> magics;  // the bytes a stream starts with, one of these
    bool sure;                             // its first bytes are its own (else others' may look like them: only a whole stream is one)
    // One stream (and those of its kind right after it) from the front of
    // `in`, added to *out; *used: the bytes of `in` it was.
    bool (*unpack)(std::string_view in, u64 most, std::string* out, u64* used, std::string* why);
};
const std::vector<Packing>& packings();
// The one whose stream these bytes start (null: none), by its magic alone.
const Packing* packing_of(std::string_view head);

// Blocks whose size is known, as filesystems keep them: at most `most`
// bytes, added to *out.
bool unpack_zlib(std::string_view in, u64 most, std::string* out, u64* used, std::string* why);
bool unpack_xz(std::string_view in, u64 most, std::string* out, u64* used, std::string* why);
bool unpack_lzma(std::string_view in, u64 most, std::string* out, u64* used, std::string* why);  // (.lzma: its 13-byte head first)
bool unpack_zstd(std::string_view in, u64 most, std::string* out, u64* used, std::string* why);
bool unpack_lz4_block(std::string_view in, u64 most, std::string* out, std::string* why);  // (no frame about it)
bool unpack_lz4_next(std::string_view in, size_t from, u64 most, std::string* out, std::string* why);  // (a block after others: its matches may reach back into *out, to `from`)
bool unpack_lzo_block(std::string_view in, u64 most, std::string* out, std::string* why);  // (LZO1X, the kernel's)

// What the readers here share: a file's integers within its bytes, 0 and
// `ok` false from then on past the end.
struct PackedBytes {
    std::string_view b;
    bool little = true;
    bool ok = true;
    u64 at(u64 off, u32 n);
    u16 u16_at(u64 off) { return static_cast<u16>(at(off, 2)); }
    u32 u32_at(u64 off) { return static_cast<u32>(at(off, 4)); }
    std::string_view cut(u64 off, u64 n) const;  // ("" past the end)
    bool has(u64 off, u64 n) const { return off <= b.size() && n <= b.size() - off; }
};

}  // namespace blit
