#pragma once
// "Annotate the Cython file (cython -a)" (appcython.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class CythonFeature {
public:
    CythonFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}
    void annotate();  // cython -a on the file in front: its lines that call into Python

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    u64 problems_ = 0;
};

}  // namespace blit
