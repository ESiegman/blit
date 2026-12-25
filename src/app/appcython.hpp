#pragma once
// "Annotate the Cython file (cython -a)" (appcython.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class CythonFeature {
public:
    CythonFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, PythonAccess& python)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), python_(python) {}
    void annotate();  // cython -a on the file in front: its lines that call into Python

private:
    void run(const std::string& path);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    PythonAccess& python_;
    u64 problems_ = 0;
};

}  // namespace blit
