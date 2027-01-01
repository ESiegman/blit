#pragma once
// "Check the Python environment" (pyenvcheck.hpp), "Time a Python import…"
// (importtime.hpp) and "Check the project's types" (typecheck.hpp)
// (apppyenv.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <functional>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct PyFound;

class PyEnvFeature {
public:
    PyEnvFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python, PerfAccess& perf)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python), perf_(perf) {}
    void check();        // what is wrong with the project's environment: a page, and Problems
    void import_time();  // a module's import, or a file's, as a flame graph
    void types();        // the project's own type checkers over all of it, in the Build tab

private:
    // `go` given the Python of the file in front's project, once it is known.
    void with_python(std::function<void(const PyFound&)> go);
    void import_run(const PyFound& py, const std::string& target);
    // A program of blit's run by that Python, on its machine, with these
    // arguments (options: Python's own, before -c).
    void run_script(const PyFound& py, const std::string& options, const char* script, const std::vector<std::string>& args, std::function<void(int, const std::string&, const std::string&)> done);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    PerfAccess& perf_;
    u64 problems_ = 0;
};

}  // namespace blit
