#pragma once
// GCC and Clang as makers of IRs and syntax trees, for the adapters of what
// each writes (irgimple.cpp, irrtl.cpp and irgcctree.cpp; irllvm.cpp,
// irmlir.cpp and irclangast.cpp): which of a machine's compilers are one of
// them for a file's target, and GCC's names for its dumps. Only adapters
// include this: the viewer knows no compiler.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// Whether a compiler is GCC, by what its --version says.
bool is_gcc(std::string_view version);
// IrAdapter::compilers for each (ir.hpp).
std::vector<std::vector<std::string>> gcc_compilers(const std::vector<std::string>& command);
std::vector<std::vector<std::string>> clang_compilers(const std::vector<std::string>& command);
// Whether a file has the name GCC gives a pass's dump, by the kind of pass:
// sum.cpp.007t.gimple is a tree's ('t'), sum.cpp.274r.expand RTL's ('r').
bool gcc_dump_file(std::string_view name, char kind);

}  // namespace blit
