#pragma once
// Files of many named arrays in groups (netCDF, HDF5, Zarr), as one model:
// what is in one (ArrayNode, a group, an array or a dimension each, in the
// order a tree shows them), and any box of an array's cells read on its own
// (ArrayStore::read), so that a file larger than memory opens as fast as a
// small one. The table over an array is arraytable.hpp's, what its chunks
// cost to read chunkadvice.hpp's; neither knows a format.
//
// A format is a row of array_formats(), known by the file's first bytes (not
// its name: a .nc may be either of two), with a reader in a file of its own:
// netcdf.cpp (the classic format, read here), zarrstore.cpp (versions 2 and
// 3, a folder or a zip, read here), hdfstore.cpp (HDF5 and so netCDF-4,
// through h5py where the file is).
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct ArrayField;

// What an array's cells are. Its kind, as NumPy names it: 'f' 'i' 'u' 'b'
// 'c' numbers, 'S' and 'U' text of a fixed length, 'M' a date and 'm' a
// length of time (`unit`); and 'T', text of any length (given as text), 'V',
// a record of fields, 0, one that is not read.
struct ArrayType {
    char kind = 0;
    u32 size = 0;       // bytes a cell ('T': none)
    bool swap = false;  // its bytes the other way round from this machine's
    std::string unit;   // ('M', 'm': "ns", "s", "D")
    std::string name;   // as it is shown: "float32", "int16"
    std::vector<ArrayField> fields;
    bool number() const { return kind == 'f' || kind == 'i' || kind == 'u'; }
};
struct ArrayField {
    std::string name;
    ArrayType type;
    u32 at = 0;  // where it is in the record
};
// NumPy's name for a type ("<f4", "|S8", ">M8[ns]") read; a kind of 0 for one that is not known.
ArrayType array_type(std::string_view descr);
// A cell's bytes as text (every kind but 'T' and 'V'); a number, exactly but no longer than needs be.
std::string array_value_text(const ArrayType& t, const char* p);
bool array_value_number(const ArrayType& t, const char* p, double* out);  // false for one that is not a number
std::string array_number_text(double v);

// One step of what is done to a chunk's bytes before they are kept.
struct ArrayFilter {
    enum Does : u8 { kPacks, kShuffles, kChecks, kOther } does = kOther;
    std::string name;   // "gzip", "blosc lz4", "shuffle"
    i64 level = -1;     // (a compressor's, where it says)
    std::string text() const { return level >= 0 ? name + " " + std::to_string(level) : name; }
};

// How an array is kept in its file.
struct ArrayStorage {
    static constexpr u64 kNotKnown = ~0ull;
    std::vector<u64> chunk;             // its chunks' shape (none: in one piece)
    std::vector<u64> shard;             // (chunks kept several to a file: that file's shape)
    std::vector<ArrayFilter> filters;   // in the order they are done
    bool records = false;               // one piece a record, other arrays' records between
    bool file_each = false;             // a file for each chunk (or shard)
    // Measured (ArrayStore::measure):
    u64 stored = kNotKnown;        // its bytes in the file
    u64 there = kNotKnown;         // chunks written (the rest are all the fill value)
    u64 least = kNotKnown, most = kNotKnown;  // the smallest and the largest of them, bytes
    u64 cache = 0;                 // bytes of unpacked chunks the format's library keeps by default (0: it keeps none)
    std::string filters_text() const;  // "shuffle, gzip 4"; "none"
};

struct ArrayNode {
    enum Kind : u8 { kGroup, kArray, kDimension } kind = kArray;  // (kDimension: a length with a name and no cells)
    std::string path;                  // "/ocean/temp"; "/" the file itself
    std::vector<u64> shape;
    std::vector<std::string> dims;     // the axes' names ("" for one without), or none
    std::vector<bool> grows;           // the axes that may still grow, or none
    ArrayType type;
    ArrayStorage storage;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::string fill;                  // what cells never written read as, as text ("" not said)
    // The CF conventions' attributes: a value is kept * scale + offset, and
    // one equal to `missing` is none.
    double scale = 1, offset = 0;
    bool packed = false;               // (it has a scale or an offset)
    std::optional<double> missing;

    const std::string* attr(std::string_view name) const;
    u64 cells() const;
    std::string shape_text() const;    // "(12, 180, 360)", "(5,)", "()"
    std::string dims_text() const;     // "time, lat, lon"
    std::string axis(size_t k) const;  // "time", or "axis 0"
    std::string name() const;          // its path's last part
};

// Cells read: their bytes, one after another, or (a type of 'T' or 'V' that
// comes as text) a text each, a record's fields side by side.
struct ArrayCells {
    ArrayType type;
    std::string bytes;
    std::vector<std::string> text;
    std::string cell(u64 i, u32 field = 0) const;
    bool number(u64 i, double* out) const;
};

// A box of an array: from `start`, `count` cells along each axis.
struct ArrayBox {
    std::vector<u64> start, count;
    u64 cells() const;
};

class ArrayStore {
public:
    virtual ~ArrayStore() = default;
    virtual std::string format() const = 0;  // "netCDF (classic, 64-bit offsets)", "Zarr 3"
    const std::vector<ArrayNode>& nodes() const { return nodes_; }
    // The cells of a box, the last axis fastest: only what holds them is
    // read. On any thread (several at once). False with *why; *why empty
    // when it was stopped.
    virtual bool read(size_t node, const ArrayBox& box, std::stop_token stop, ArrayCells* out, std::string* why) = 0;
    // How much of it there is in the file: what its header alone does not say.
    virtual bool measure(size_t node, std::stop_token stop, ArrayStorage* out, std::string* why) = 0;
    // The command that writes it again in chunks of another shape, and its
    // language for a code block; "" for a format that has no chunks.
    virtual std::string rechunk(size_t node, const std::vector<u64>& chunk, std::string* language) const = 0;

protected:
    // The nodes put in a tree's order, each group that is only named in a
    // path added, and the CF attributes read.
    void nodes_done();
    std::vector<ArrayNode> nodes_;
};

struct ArrayAsk {
    std::string path;                       // here, or another machine's with its prefix
    std::function<std::string()> python;    // the Python to ask, where one is needed (may wait)
};
struct ArrayFormat {
    const char* name;
    bool (*is)(std::string_view head, bool folder);  // by its first bytes (kArrayHead of them)
    std::shared_ptr<ArrayStore> (*open)(const ArrayAsk& ask, std::stop_token stop, std::string* why);
    std::vector<const char*> folder;  // files that make the folder they are in one of these
};
inline constexpr u64 kArrayHead = 4096;
const std::vector<ArrayFormat>& array_formats();
// Which of them a file of those first bytes is; null for none.
const ArrayFormat* array_format_of(std::string_view head, bool folder);
// The file or folder at ask.path opened (a worker's call); null with *why.
std::shared_ptr<ArrayStore> array_store_open(const ArrayAsk& ask, std::stop_token stop, std::string* why);

// A box of cells copied, `size` bytes each: `from` and `to` are its first
// cell's places, the steps (bytes) along each axis of each.
void array_copy(const char* from, const std::vector<i64>& from_step, char* to, const std::vector<i64>& to_step, const std::vector<u64>& count, size_t size);
// The steps of an array of `shape` kept whole, the last axis fastest.
std::vector<i64> array_steps(const std::vector<u64>& shape, size_t size);
// Cells times a size, or ~0 where that is more than there is.
u64 array_product(const std::vector<u64>& shape, u64 size = 1);

// A part of a file: false with *why. What the readers are given, so that a
// test needs no other machine.
using ArrayReadAt = std::function<bool(u64 at, u64 length, std::string* out, std::string* why, std::stop_token stop)>;

// A file's size, here or on another machine; false where there is no such
// file or no asking (a worker's call: it waits for the answer).
bool array_file_size(const std::string& path, u64* size);

// The readers (each in its own file).
std::shared_ptr<ArrayStore> netcdf_open(const ArrayAsk& ask, std::stop_token stop, std::string* why);
std::shared_ptr<ArrayStore> zarr_open(const ArrayAsk& ask, std::stop_token stop, std::string* why);
std::shared_ptr<ArrayStore> hdf_open(const ArrayAsk& ask, std::stop_token stop, std::string* why);

}  // namespace blit
