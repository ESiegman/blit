#pragma once
// C++20 modules: each source's module declaration (export module a.b;,
// module a.b:part;, module a.b; for an implementation unit) and imports
// (import a.b;, import :part; as the module's partition, import std;,
// header units), put together as the project's module graph; whether a
// compile database builds modules, and whether a clangd is new enough to
// be told so (--experimental-modules-support, clangd 19 on).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct CxxUnit {
    std::string path;
    std::string module;     // "a.b", "a.b:part"; "" not a module unit
    bool exported = false;  // an interface (export module), else an implementation unit
    std::vector<std::pair<std::string, u32>> imports;  // each module imported (":part" made "a.b:part"; "<vector>" a header unit), its line (from 1)
};
// A source's module declaration and imports (its comments and strings left out by the reader).
CxxUnit cxx_module_unit(std::string_view text);
// Whether a file's extension is a module unit's (.cppm, .ixx, .mpp, .cxxm, .ccm).
bool cxx_module_ext(std::string_view path);
// A page: each module, its interface and partitions, its implementation
// units, what imports it; imports no unit here declares (std and header
// units said as such); cycles.
std::string cxx_modules_markdown(const std::vector<CxxUnit>& units, const std::string& root);
// The file that declares a module's interface (a partition's: its own), "" none.
std::string cxx_module_file(const std::vector<CxxUnit>& units, std::string_view module);
// A compile database's text builds modules (a module unit's file, or
// -fmodule-file, @...modmap, -fmodules-ts in a command).
bool cxx_compdb_has_modules(std::string_view json);
// "clangd version 19.1.7 ...", "Ubuntu clangd version 21.1.8": 19, 21; 0 if not said.
int clangd_major(std::string_view version_text);

}  // namespace blit
