#pragma once
// "Check the code against MISRA C (cppcheck)", and the file in front alone
// (appmisra.cpp): a feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct MisraInputs;  // (misra.hpp)

class MisraFeature {
public:
    MisraFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void check(bool whole);  // cppcheck's misra addon over the project, or for the file in front; the findings by rule after

private:
    void run(std::shared_ptr<MisraInputs> in);
    void unused(const std::string& root, const std::string& info);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit
