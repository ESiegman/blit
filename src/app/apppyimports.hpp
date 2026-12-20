#pragma once
// "Show the Python import graph" and "Try a regular expression (Python's re)…"
// (apppyimports.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class PyImportsFeature {
public:
    PyImportsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python,
                     PerfAccess& perf)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python), perf_(perf) {}
    void show();  // the project's Python import graph, cycles and import-linter contracts
    void regex_test();  // a regular expression tried with Python's re on the selection or the file

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    PerfAccess& perf_;
    u64 problems_ = 0;
    std::string regex_last_;
};

}  // namespace blit
