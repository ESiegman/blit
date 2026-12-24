#pragma once
// Zarr, versions 2 and 3, read here: a folder (or a zip of one) with a
// small JSON file for each group and array, and a file for each chunk, or
// for each shard of many. A box reads only the chunks it lies on; a chunk
// with no file is all the fill value. Chunks unpacked are kept a while.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "arraystore.hpp"
#include "chunkcodec.hpp"

namespace blit {

// The files of a store by their keys ("temp/0.0", '/' between folders).
class ZarrFiles {
public:
    virtual ~ZarrFiles() = default;
    enum Got : u8 { kGot, kMissing, kFailed };
    // `length` bytes from `at` on (~0: to its end); with `from_end`, its last `length`.
    virtual Got get(const std::string& key, u64 at, u64 length, bool from_end, std::string* out, std::string* why, std::stop_token stop) = 0;
    virtual Got size(const std::string& key, u64* bytes) = 0;
    virtual std::vector<std::string> folders(const std::string& key) = 0;  // the folders in one
    virtual u64 sizes_most() const = 0;  // how many sizes are asked for at most (each is a question to another machine)
};
std::shared_ptr<ZarrFiles> zarr_folder(const std::string& path);
std::shared_ptr<ZarrFiles> zarr_zip(const std::string& path, std::stop_token stop, std::string* why);

// An array's metadata: how its chunks are named and packed.
struct ZarrArray {
    std::string key;                 // where it is ("" the store itself)
    std::vector<u64> shape, chunk;   // (chunk: the ones unpacked, inside a shard)
    std::vector<u64> shard;
    ArrayType type;
    std::string fill;                // the fill value's bytes (a cell's), or its text ('T')
    std::string before, separator;   // chunk (1, 2): before + "1" + separator + "2"
    bool only_c = false;             // (version 3's own names: "c/1/2")
    std::vector<u32> order;          // the axes as a chunk has them, slowest first
    std::vector<ChunkCodec> codecs;  // in the order they were done
    bool texts = false;              // text of any length, each with its length before it
    std::vector<ChunkCodec> index_codecs;  // (a shard's index: what checks it)
    bool index_first = false;
};
// An array's metadata read (.zarray, or an array's zarr.json) into a node
// and what reads it; false with *why (the node is still named and shaped,
// where that much could be read).
bool zarr_array(int version, std::string_view json, ArrayNode* node, ZarrArray* a, std::string* why);

std::shared_ptr<ArrayStore> zarr_store(std::shared_ptr<ZarrFiles> files, std::stop_token stop, std::string* why);

}  // namespace blit
