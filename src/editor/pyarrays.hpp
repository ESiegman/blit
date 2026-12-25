#pragma once
// The arrays of a running Python (a notebook's kernel, or a program paused
// in the debugger), looked at where they are: what one is, the range of its
// values, its NaNs and a small plot of it; and two of them compared, with
// where they differ. The work is done there, by code of blit's own, so that
// an array of a GPU's comes over to that machine's memory a piece at a time
// and never whole, and only what is shown comes here. An array is whatever
// has a shape, a dtype and values at an index: NumPy's, CuPy's, PyTorch's,
// JAX's, TensorFlow's, MLX's, and any other that NumPy can take.
#include <string>
#include <string_view>
#include <vector>

#include "arraycmp.hpp"
#include "common.hpp"

namespace blit {

// The code: Python that defines answer(names, ask), which gives JSON
// (Kernel::python, Debugger::debug_python). `ask` is one of the three below.
std::string_view py_arrays_source();
std::string py_array_ask_look(std::string_view expr);
std::string py_array_ask_list();
std::string py_array_ask_compare(std::string_view a, std::string_view b, const ArrayTolerance& tol);

// What the hover says of an array: rows of runs, each in one of these kinds.
struct ArrayRow {
    enum Kind : u8 { kText, kMuted, kHeading, kPlot, kNan };
    struct Run {
        u32 end = 0;  // (bytes)
        Kind kind = kText;
    };
    std::string text;
    std::vector<Run> runs;
};
// The answer to a look at `expr` ({}: it is no array, or cannot be had).
std::vector<ArrayRow> py_array_rows(std::string_view expr, std::string_view answer);

struct PyArray {
    std::string name, words;  // "float32 (10, 100) on cuda:0"
};
std::vector<PyArray> py_array_list(std::string_view answer);

// The comparison as a page, "" and why when there is none.
std::string py_array_compare_markdown(const std::string& a, const std::string& b, const ArrayTolerance& tol, std::string_view answer, std::string* why);

}  // namespace blit
