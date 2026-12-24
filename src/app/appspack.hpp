#pragma once
// The project's Spack environment (appspack.cpp): the one its folder has, or
// one of Spack's chosen for it, given to all blit starts there.
#include <set>
#include <string>

#include "buildaccess.hpp"
#include "lspaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class SpackFeature {
public:
    SpackFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, LspAccess& code)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), code_(code) {}
    // "Choose the Spack environment…": the folder's own, Spack's by name, none.
    void choose();
    // A project's environment has come: what its Spack had to say, once.
    void env_came();
    // A build task ended (`cmd`: what it ran): after one of Spack's own, what
    // it installed is given to what starts next, the language servers now.
    void built(const std::string& cmd);

private:
    void changed(const std::string& root);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    LspAccess& code_;
    std::set<std::string> said_;
};

}  // namespace blit
