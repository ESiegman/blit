#pragma once
// "Quantize a filter from MATLAB…" and "Quantize a filter from SciPy…"
// (appfilter.cpp): a filter's coefficients rounded to a number format, its
// response before and after, and the source they are written as: a feature
// of its own, through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "lspaccess.hpp"
#include "matlabaccess.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct FilterFound;

class FilterFeature {
public:
    FilterFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, MatlabAccess& matlab, PythonAccess& python, ViewAccess& views, LspAccess& code)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), matlab_(matlab), python_(python), views_(views), code_(code) {}
    void from_matlab();  // one of the workspace's
    void from_python();  // one of those the script in front makes; no script: of a SciPy expression

private:
    void python(const std::string& how, const std::string& text, const std::string& path);
    void choose(std::vector<FilterFound> found, const std::string& where);
    void ask(const FilterFound& f, const std::string& where, const std::string& typed, const std::string& wrong = {});
    void make(const FilterFound& f, const std::string& where, const std::string& typed);
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
    PythonAccess& python_;
    ViewAccess& views_;
    LspAccess& code_;
    std::string options_;     // as last asked for, without the name
    std::string expression_;  // the last one typed
    u64 runs_ = 0;
};

}  // namespace blit
