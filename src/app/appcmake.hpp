#pragma once
// CMake (appcmake.cpp): the configuration chosen (its presets, or a new build
// folder), what clangd is told of it, the programs the build made: a feature
// of its own, through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "buildaccess.hpp"
#include "inputaccess.hpp"
#include "lspaccess.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "testaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct LspServer;

class CmakeFeature {
public:
    CmakeFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, LspAccess& code, TestAccess& tests, PerfAccess& perf,
                 InputAccess& input)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), code_(code), tests_(tests), perf_(perf), input_(input) {}
    std::vector<std::string> programs();  // every program the build makes that is there: the one it made, CMake's executables
    void choose();
    void server_args(LspServer* s, const std::string& folder);
    std::string dump(const std::string& what = {});

private:
    void new_config(const std::string& root);  // a build folder with a compiler and build type chosen, configured
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    LspAccess& code_;
    TestAccess& tests_;
    PerfAccess& perf_;
    InputAccess& input_;
};

}  // namespace blit
