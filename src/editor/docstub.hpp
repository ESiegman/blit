#pragma once
// Documentation comments written from a function's signature: a Doxygen
// block for C and C++ (`/** @brief ... @param ... @return */`), a Python
// docstring (Google, NumPy or Sphinx style), a MATLAB help block (the `%`
// lines after the function line). Each as a snippet's body (snippet.hpp):
// its places to type are tab stops.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct DocSig {
    std::string name;
    std::vector<std::string> params;   // in order (C's `void` and Python's self and cls left out)
    std::vector<std::string> outputs;  // MATLAB's output arguments
    bool returns = false;              // it returns something (not C's void, nor Python's -> None)
    bool raises = false;               // (Python) its body raises
};

// From a C or C++ declaration's text, its start to its { or ; (what may
// be before it, a template's header, attributes, is gone past). False if
// it is no function's.
bool docstub_c(std::string_view decl, DocSig* out);
// From a Python def's text (`def f(a, b=1) -> int:`, its lines joined),
// and its body's (for raise). False if it is no def.
bool docstub_python(std::string_view def, std::string_view body, DocSig* out);
// From a MATLAB function line (`function [a, b] = f(x, y)`).
bool docstub_matlab(std::string_view line, DocSig* out);

// The comment's text as a snippet's body, its lines from the first, to go
// at the start of a line (the snippet gives the others the first's indent).
// lang: "c" (also C++, CUDA, HIP...), "python", "matlab"; style for
// Python: "google", "numpy" or "sphinx".
std::string docstub_text(std::string_view lang, const DocSig& s, std::string_view style);

}  // namespace blit
