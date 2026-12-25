#pragma once
// What the cells of an array are, whoever wrote it (NumPy, netCDF, HDF5,
// Zarr, Arrow), and one of them, from its bytes, as text or as a number.
#include <string>
#include <string_view>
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

}  // namespace blit
