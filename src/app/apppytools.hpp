#pragma once
// The Python project's tools (its packages, its builds and wheels, a
// notebook's outputs kept out of commits), Valgrind's memcheck, and a commit
// its pre-commit hook stopped (apppytools.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "gitaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class PyToolsFeature {
public:
    PyToolsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                   GitAccess& repo, PythonAccess& python, LayoutAccess& layout)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), python_(python),
          layout_(layout) {}
    void py_packages();
    void py_add_dependency(const std::string& module = {}, const std::string& dir = {});  // (none: the import at the cursor)
    void py_build_dist();
    void py_wheel_contents(const std::string& path = {});  // (none: asked, the dist folder's newest first)
    void py_fixture_goto();
    void nb_strip_filter();  // (git's filter that strips a notebook's outputs as it is staged, set up in the repository)
    void valgrind_run();
    void git_hook_failed(const std::string& said, const std::vector<std::string>& staged, const std::string& root);
    void git_hook_again();  // the files the hook fixed staged again, and the commit tried again
    std::string pytools_dump(const std::string& what);

private:
    struct PyTools;
    PyTools& pytools();
    void py_packages_fill(u64 doc, const std::string& root, const std::string& said, bool ok);
    static bool py_wheel_list(const std::string& dir, const std::string& path, std::string* out);  // (on a worker)
    void py_wheel_show(const std::string& path, bool ok, const std::string& listed);
    void valgrind_take(const std::string& xml, const std::string& dir);
    void git_hook_show(const std::string& said, const std::vector<std::string>& staged, const std::string& root);  // (there is a hook: what it said, in a tab)
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    PythonAccess& python_;
    LayoutAccess& layout_;
    std::shared_ptr<PyTools> pytools_;
};

}  // namespace blit
