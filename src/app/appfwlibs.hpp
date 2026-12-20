#pragma once
// "Add a library to the project…" (appfwlibs.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class FwLibsFeature {
public:
    FwLibsFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
    bool system_task(BuildTask* build, BuildTask* compile_db);
    void add(const std::string& query = {});

private:
    void search_run(const std::string& query);
    void found(const std::string& system, const std::string& query, const std::string& out, bool ok);
    void install_run(const std::string& system, const struct FwLib& lib);
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
};

}  // namespace blit
