#pragma once
// NumPy's array files (.npy): the one reader of their header, and the one
// writer. What the values are read as is the reader's: a table
// (datafile.cpp), numbers to compare (arraycmp.cpp), a picture
// (texdata.cpp).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// "(480, 640, 3)", "(5,)", "()": a shape as NumPy writes it.
std::string npy_shape_text(const std::vector<u64>& shape);

// A .npy's header: what its values are and how they are laid out.
struct NpyHeader {
    std::string descr;          // "<f4", "|u1", "<c16", "|b1", "<U8"
    bool fortran = false;
    std::vector<u64> shape;     // () for a single value
    size_t data_at = 0;         // where its values start
    char kind = 0;              // 'f' 'i' 'u' 'b' 'c' 'U' 'S' (with kAnyType, others: 'V')
    u32 size = 0;               // bytes a value
    bool swap = false;          // its bytes the other way round from this machine's
    u64 count() const;          // values in all
    std::string shape_text() const { return npy_shape_text(shape); }
};

enum class NpyCheck : u8 {
    kWhole,    // its values all there, of a type blit reads
    kHeader,   // its header alone, of a type blit reads
    kAnyType,  // its values all there, of any type of a fixed size (ml_dtypes' small floats: V1, V2, f1)
};
bool npy_header(std::string_view bytes, NpyHeader* out, std::string* why, NpyCheck check = NpyCheck::kWhole);

// A .npy of values as they are in memory, rows first. `descr`: their type,
// npy_descr's.
std::string npy_write(std::string_view descr, const std::vector<u64>& shape, std::string_view values);
// "<f4", "|u1": a kind and a size in this machine's order (`swap`: the other).
std::string npy_descr(char kind, u32 size, bool swap = false);
std::string npy_write(const std::vector<u64>& shape, const std::vector<float>& values);

}  // namespace blit
