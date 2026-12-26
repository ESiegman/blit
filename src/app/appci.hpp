#pragma once
// CI runs, of the server origin is on, with their jobs, logs and artefacts,
// run again or cancelled (appci.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "forgeaccess.hpp"
#include "forgeserver.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "testaccess.hpp"
#include "workspace.hpp"

namespace blit {

class CiFeature {
public:
    CiFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, ForgeAccess& forge, TestAccess& tests)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), forge_(forge), tests_(tests) {}
    void runs();  // "CI: Show the runs" (GitLab's pipelines on GitLab)
    void show_run(i64 run, const std::string& title);  // a run's tab: its jobs, their steps and its artefacts
    bool key(const SDL_KeyboardEvent& k);
    void log(i64 run, i64 job, const std::string& title);
    void rerun(bool cancel);
    void browse();  // "CI: Open the run in the browser"

private:
    ForgeServer& server();
    bool failed(const ForgeFault& f);  // (said, if anything is)
    void artefact(i64 run, const std::string& title, const CiArtefact& a);  // (Enter on one)
    void artefact_read(i64 run, const std::string& title, const std::string& name, const std::string& dir);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    ForgeAccess& forge_;
    TestAccess& tests_;
    std::map<i64, u64> tabs_;            // (each run's tab, by its id)
    std::map<std::string, u64> logs_;    // (each job's log's tab, by its title)
};

}  // namespace blit
