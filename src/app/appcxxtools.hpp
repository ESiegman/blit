#pragma once
// C and C++ projects' tools around the build (appcxxtools.cpp): CMake's
// cache, variables, generator expressions and targets; Conan; a compiler
// cache's hits; ELF files; undefined references: a feature of its own,
// through AppCore.
#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class CxxToolsFeature {
public:
    explicit CxxToolsFeature(AppCore& core) : core_(core) {}
    void cmake_cache_show();
    void cmake_variable_show();
    void genex_eval_here();
    void cmake_targets_show();
    void cmake_add_to_target();
    void conan_install();
    void cache_stats_before(const std::string& dir, const std::string& cmd);  // (before the run is started)
    void cache_stats_start(u64 doc);  // (and once it has its terminal)
    void cache_stats_end(u64 doc);
    void elf_inspect(const std::string& path = {});
    void elf_compare(const std::string& a = {}, const std::string& b = {});
    void link_symbol_find();
    std::string cxxtools_dump();

private:
    void cmake_cache_edit(const std::string& name);
    AppCore& core_;
    std::shared_ptr<struct CxxToolsUi> cxxtools_;
};

}  // namespace blit
