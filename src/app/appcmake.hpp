#pragma once
// CMake (appcmake.cpp): the configuration chosen (its presets, or a new
// build folder), what clangd is told of it, the programs the build made: a
// feature of its own, through AppCore.
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct LspServer;

class CmakeFeature {
public:
    explicit CmakeFeature(AppCore& core) : core_(core) {}
    std::vector<std::string> programs();  // every program the build makes that is there: the one it made, CMake's executables
    void choose();
    void server_args(LspServer* s);
    std::string dump(const std::string& what = {});

private:
    void new_config(const std::string& root);  // a build folder with a compiler and build type chosen, configured
    AppCore& core_;
};

}  // namespace blit
