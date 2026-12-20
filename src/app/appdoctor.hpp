#pragma once
// "Show the toolchains and PATH" (appdoctor.cpp): the compilers, debuggers
// and build tools blit's programs would run, their versions and those
// that disagree, and what PATH's and the library paths' folders hide of
// each other (toolchains.hpp), in a tab; a feature of its own, through the
// parts of AppCore it takes.
#include "layoutaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DoctorFeature {
public:
    DoctorFeature(TaskRunner& tasks, LayoutAccess& layout, Status& status, Workspace& workspace)
        : tasks_(tasks), layout_(layout), status_(status), workspace_(workspace) {}
    void toolchains_show();  // "Show the toolchains and PATH"

private:
    TaskRunner& tasks_;
    LayoutAccess& layout_;
    Status& status_;
    Workspace& workspace_;
    bool asking_ = false;  // (its programs are being asked their versions)
};

}  // namespace blit
