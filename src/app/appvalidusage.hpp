#pragma once
// "Show the Vulkan spec's statement of the picked problem's VUID"
// (appvalidusage.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

struct VuidStatement;

class ValidUsageFeature {
public:
    ValidUsageFeature(PanelHost& panels, TaskRunner& tasks, Status& status, BuildAccess& build)
        : panels_(panels), tasks_(tasks), status_(status), build_(build) {}
    bool row(size_t i);  // Enter on the build's problem i: its statement, if a VUID names it and it has no place (else false)
    void picked();       // the statement of the problem the Problems tab picked
    void wait();         // (tests) the worker done, and what it read shown

private:
    struct ValidUsage;
    void show(const std::string& vuid);
    void read(const VuidStatement& st);  // what the worker read, shown
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    BuildAccess& build_;
    std::shared_ptr<ValidUsage> validusage_;  // (made the first time a statement is asked for)
};

}  // namespace blit
