#pragma once
// "Run mutation testing (mutmut, mull)" and "Show a mutation report"
// (appmutation.cpp, over mutation.hpp): a feature of its own, through the
// parts of AppCore it takes.
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct MutationReport;

class MutationFeature {
public:
    MutationFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, PythonAccess& python)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), python_(python) {}
    void run();          // mutmut or mull, the survivors as problems
    void report_open();  // a mutation-testing-elements report's
    bool busy() const { return busy_ > 0; }  // (the results being collected)

private:
    void show_report(const MutationReport& r, const std::string& root, const std::string& name);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    PythonAccess& python_;
    u64 problems_ = 0;  // (its set in the Problems list)
    u32 busy_ = 0;
};

}  // namespace blit
