#pragma once
// "Show the Python console's variables" (apppyconsole.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class PyConsoleFeature {
public:
    PyConsoleFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python,
                     ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python), views_(views) {}
    void vars();

private:
    void value(const std::string& var);
    void ask(const std::string& code, const std::string& here, std::function<void(std::string)> done);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    ViewAccess& views_;
};

}  // namespace blit
