#pragma once
// "Check a GPU program for memory errors and races…" (appgpucheck.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "buildaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class GpuCheckFeature {
public:
    GpuCheckFeature(Status& status, Workspace& workspace, BuildAccess& build, TaskRunner& tasks) : status_(status), workspace_(workspace), build_(build), tasks_(tasks) {}
    void check();

private:
    void choose(const std::string& command, const std::string& cwd);
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    TaskRunner& tasks_;
};

}  // namespace blit
