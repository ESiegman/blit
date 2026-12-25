#pragma once
// Two arrays compared numerically, as numpy.allclose would and more: how
// many values differ past a tolerance (|a - b| <= atol + rtol * |b|, or
// within so many units in the last place), the largest differences
// (absolute, relative, ULPs), NaNs in one and not the other, and where the
// worst ones are (their index in the array's shape). The arrays: NumPy's
// .npy, raw binary (.f32, .f64, .bin as float32 unless said), or text
// (.csv, .txt: numbers, rows by lines).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct NumArray {
    std::vector<double> v;
    std::vector<u64> shape;  // (row-major; a text file's rows and columns; raw: its count)
    char kind = 'f';         // 'f' float, 'i' signed, 'u' unsigned, 'b' bool
    u32 size = 8;            // bytes a value as it was stored (4: float32's ULPs)
    std::string what;        // "npy <f4 (512, 512)", "text (3, 4)"
};

// `dtype`: for raw files, "f4" "f8" "i4" "u8" ..., or a float's name as
// numformat.hpp knows it ("bf16", "e4m3"); "" from the extension (.f64: f8;
// else f4). A .npy tells its own, except bfloat16's and most 8-bit floats':
// `dtype` is theirs.
bool array_read(const std::string& name, std::string_view bytes, const std::string& dtype, NumArray* out, std::string* why);

struct ArrayTolerance {
    double rtol = 1e-5, atol = 1e-8;  // (numpy's defaults)
    i64 ulp = -1;                      // >= 0: within this many ULPs instead
    bool nan_equal = true;             // NaN against NaN is the same
};
// "rtol=1e-4 atol=0", "ulp=4", "" (the defaults); false and why.
bool read_tolerance(std::string_view text, ArrayTolerance* out, std::string* why);

struct ArrayDiff {
    u64 n = 0, differ = 0, nan_only_one = 0;
    double max_abs = 0, max_rel = 0, mean_abs = 0;
    u64 max_ulp = 0;
    bool ulps = false;          // (both floats of one size: ULPs known)
    u64 at_abs = 0, at_rel = 0; // where the largest are
    std::vector<u64> worst;     // the worst differing, largest |a - b| first (at most 20)
    std::vector<float> diff;    // |a - b| everywhere (NaN where one is NaN), for a picture
};
// false and why when they cannot be set side by side (their counts differ).
bool array_compare(const NumArray& a, const NumArray& b, const ArrayTolerance& tol, ArrayDiff* out, std::string* why);
// An index into the shape: "[3, 17]".
std::string array_index(const std::vector<u64>& shape, u64 flat);
// A comparison as a page, whoever made it (pyarrays.hpp's is made where the
// arrays are): values and places as they are said.
struct ArrayReport {
    std::string a_name, b_name, a_what, b_what;
    u64 n = 0, seen = 0, differ = 0, nan_only_one = 0;  // (seen: how many of the n were compared)
    struct Most {
        double value = 0;
        std::string at, a, b;
    } abs, rel;  // the largest differences
    double mean_abs = 0;
    std::string max_ulp;  // ("": not floats of one size)
    struct Worst {
        std::string at, a, b;
        double abs = 0;
        std::string ulp;
    };
    std::vector<Worst> worst;
};
std::string array_report_markdown(const ArrayReport& r, const ArrayTolerance& tol);
std::string array_compare_markdown(const std::string& a_name, const NumArray& a, const std::string& b_name, const NumArray& b, const ArrayTolerance& tol, const ArrayDiff& d);
// float32 values as a .npy of that shape.
std::string npy_f32(const std::vector<u64>& shape, const std::vector<float>& v);

}  // namespace blit
