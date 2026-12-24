#pragma once
// "Try a regular expression in each engine…" (appregexengines.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <string>

#include "bufferaccess.hpp"
#include "docsaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class RegexEnginesFeature {
public:
    RegexEnginesFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python, DocsAccess& pages)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python), pages_(pages) {}
    void ask();

private:
    struct Trial;
    void start(const std::string& pattern);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    DocsAccess& pages_;
    std::string last_;
    u64 trials_ = 0;
};

}  // namespace blit
