#pragma once
// Memory seen as something (milestone 23): a debugger's bytes read as
// typed values (i8 to u64, f32, f64), little-endian as the machines are,
// in a shape: a row of them, a table of them (rows by columns), or a
// picture (height by width by channels) for the inspector as a NumPy
// array. Nothing here reads memory: the debugger does (debugger.cpp).
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct MemShape {
    char kind = 'u';  // 'i' signed, 'u' unsigned, 'f' floating
    u32 size = 1;     // bytes of each value: 1, 2, 4, 8
    u32 w = 16, h = 1, c = 1;  // columns (width), rows (height), channels
    u64 bytes() const { return static_cast<u64>(w) * h * c * size; }
    std::string type() const;  // "f32"
};

// "f32 640x480x3", "u8 256x256", "i16 8" (a row of 8), "double 4x4": the
// type, then width x height x channels. False, with why, where it is not.
bool mem_shape(std::string_view spec, MemShape* out, std::string* why);

// One value at p, as text ("-3", "0.25", "nan"): a float to six digits, for
// a view; exact, with as many as it takes to read back the same.
std::string mem_value(const MemShape& s, const u8* p, bool exact = false);

// The bytes as a NumPy array file (.npy) of the shape: (h, w), or (h, w, c).
std::string mem_npy(const MemShape& s, std::string_view bytes);

// The bytes as a table (TSV): a row for each of h, its address first, then
// its w values (of c channels each: c columns for each), a float with every
// digit it takes to read back the same.
std::string mem_tsv(const MemShape& s, std::string_view bytes, u64 addr);

}  // namespace blit
