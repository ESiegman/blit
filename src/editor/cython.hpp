#pragma once
// Cython's annotation (cython -a): the HTML it writes beside the C, each
// line of the source with its score, how much of what Cython made of it
// calls into Python's C API (0: plain C; the yellower in Cython's own
// page, the higher). Lines that score are where a loop is still Python.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CythonLine {
    u32 line = 0;
    int score = 0;
    std::string code;  // (its text, tags and entities taken out)
};

// Every line of the annotation, in order (score 0 included).
std::vector<CythonLine> cython_annotation(std::string_view html);
// The command (sh) that annotates `source` into `out_c` (OUT.html beside
// it): the project's .venv's cython, else cython, else python3 -m cython;
// C++ where the source says so (# distutils: language = c++).
std::string cython_command(const std::string& source, std::string_view source_text, const std::string& out_c);
// A page: the lines that call into Python, the worst first.
std::string cython_markdown(const std::vector<CythonLine>& lines, const std::string& name, const std::string& path);

}  // namespace blit
