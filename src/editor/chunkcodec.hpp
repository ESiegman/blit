#pragma once
// What a chunk of an array is packed with, undone (zarrstore.cpp's): each a
// row of a table by its name, its bytes in and out. gzip, zlib, zstd, lz4 as
// numcodecs frames it, Blosc's container (its shuffles, and the packers in
// it), the byte shuffle on its own, delta, and checksums, which are checked.
#include <string>
#include <string_view>
#include <vector>

#include "arraystore.hpp"

namespace blit {

struct ChunkCodec {
    std::string name;     // "gzip", "blosc", "shuffle", "crc32c"
    ArrayType type;       // (delta: the numbers it is of)
    u32 element = 0;      // (shuffle: bytes a cell)
};
// Whether there is a row for it.
bool chunk_codec_known(std::string_view name);
// `bytes` unpacked in place; no more than `most` bytes come of it. False, with *why.
bool chunk_unpack(const ChunkCodec& c, std::string* bytes, u64 most, std::string* why);

// A Blosc container's bytes, and on its own the packer it was named for
// having ("blosclz", "lz4", "zlib", "zstd").
bool blosc_unpack(std::string_view in, std::string* out, u64 most, std::string* why);
// A zip's deflate (no header round it), to exactly `size` bytes.
bool deflate_undone(std::string_view in, u64 size, std::string* out);
u32 crc32c(std::string_view bytes);

}  // namespace blit
