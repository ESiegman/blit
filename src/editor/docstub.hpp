#pragma once
// Documentation comments written from a function's signature: a Doxygen
// block for C and C++ (`/** @brief ... @param ... @return */`), a Python
// docstring (Google, NumPy or Sphinx style), a MATLAB help block (the `%`
// lines after the function line), a JSDoc block for JavaScript and
// TypeScript, a Javadoc one for Java, and rustdoc's `///` lines for Rust.
// Each as a snippet's body (snippet.hpp):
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
    bool raises = false;               // (Python) its body raises; (JavaScript, TypeScript) throws; (Rust) it returns a Result
    std::vector<std::string> types;    // (Java) its type parameters
    std::vector<std::string> throws;   // (Java) the exceptions it says it throws
    bool unsafe = false;               // (Rust) an unsafe fn
};

// From a C or C++ declaration's text, its start to its { or ; (what may
// be before it, a template's header, attributes, is gone past). False if
// it is no function's: a call (`f(x);`, `n = f(x);`, `return f(x);`) is
// none. `record`: the struct or class it is in, whose constructor has
// nothing before its name either.
bool docstub_c(std::string_view decl, DocSig* out, std::string_view record = {});
// From a Python def's text (`def f(a, b=1) -> int:`, its lines joined),
// and its body's (for raise). False if it is no def.
bool docstub_python(std::string_view def, std::string_view body, DocSig* out);
// The Python def whose first line starts the text (what is before `def`,
// `async` and its indent): its text up to its colon, its lines joined and
// without comments, the line its colon is on, and the line after the last
// one of its body (lines from 0; blank ones at the end are not in it).
// False if it is no def, or no body goes under it (`def f(): pass`).
struct PyDefSpan {
    std::string def;
    size_t colon = 0, end = 0;
};
bool docstub_python_def(std::string_view text, PyDefSpan* out);
// From a MATLAB function line (`function [a, b] = f(x, y)`).
bool docstub_matlab(std::string_view line, DocSig* out);

// From JavaScript's or TypeScript's text at a function (`typed`:
// TypeScript's, whose `f(a): T;` is a declaration), its body with it: a
// function, a method, an accessor, or a name given a function or an arrow.
// A parameter taken apart is param0 by its place, as TypeScript's own are;
// one that can be left out is `[a]` in JavaScript. With no return type,
// it returns something if its body does.
bool docstub_js(std::string_view text, bool typed, DocSig* out);
// From Java's text at a method or a constructor, after its annotations.
bool docstub_java(std::string_view text, DocSig* out);
// From Rust's text at a fn, after its attributes.
bool docstub_rust(std::string_view text, DocSig* out);

// The comment's text as a snippet's body, its lines from the first, to go
// at the start of a line (the snippet gives the others the first's indent).
// lang: "c" (also C++, CUDA, HIP...), "python", "matlab", "javascript"
// (types to fill in), "typescript" (none: the code has them), "java",
// "rust"; style for
// Python: "google", "numpy" or "sphinx".
std::string docstub_text(std::string_view lang, const DocSig& s, std::string_view style);

}  // namespace blit
