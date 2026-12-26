#pragma once
// "Add a library to the project…" (appfwlibs.cpp), a firmware project's
// from its registry, a CMake one's from vcpkg: a feature of its own,
// through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class FwLibsFeature {
public:
    FwLibsFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, PanelHost& panels, LayoutAccess& layout, SessionAccess& session)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), build_(build), panels_(panels), layout_(layout), session_(session) {}
    // Whether the project's system is one that libraries can be added with.
    bool here();
    // (header: one not found, whose library is looked for; else the #include line's at the cursor.)
    void add(const std::string& header = {});

private:
    void search_run(const std::string& query);
    void found(const std::string& system, const std::string& query, const std::string& out, bool ok);
    bool system_task(BuildTask* build, BuildTask* compile_db);
    std::string cmake_folder();
    void port_pick(const std::string& folder, const std::string& typed);
    void port_add(const std::string& folder, const std::string& vcpkg, const struct VcpkgPort& port);
    void install_run(const std::string& system, const struct FwLib& lib);
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    PanelHost& panels_;
    LayoutAccess& layout_;
    SessionAccess& session_;
};

}  // namespace blit
