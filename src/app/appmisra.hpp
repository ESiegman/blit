#pragma once
// "Check the code against MISRA C (cppcheck)" (appmisra.cpp): a feature of
// its own, through the parts of AppCore it takes.
#include <string>

#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class MisraFeature {
public:
    MisraFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void check();  // cppcheck's misra addon over the project, the findings by rule after

private:
    void unused(const std::string& root, const std::string& info);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit
