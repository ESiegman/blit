#pragma once
// The Python project's tools (its packages, its builds and wheels, a
// notebook's outputs kept out of commits), Valgrind's memcheck, and a commit
// its pre-commit hook stopped (apppytools.cpp): a feature of its own,
// through AppCore.
#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

class PyToolsFeature {
public:
    explicit PyToolsFeature(AppCore& core) : core_(core) {}
    void py_packages();
    void py_add_dependency(const std::string& module = {});  // (none: the import at the cursor)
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
    AppCore& core_;
    std::shared_ptr<PyTools> pytools_;
};

}  // namespace blit
