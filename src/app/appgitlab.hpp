#pragma once
// GitLab through glab: its merge requests and pipelines, their jobs and logs,
// in tabs (appgitlab.cpp): a feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "forgeaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct GitlabPipeline;  // a pipeline's tab

class GitLabFeature {
public:
    GitLabFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
                  ForgeAccess& forge, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), forge_(forge), session_(session) {}
    bool origin() const;  // (the repository's origin is on GitLab)
    void mrs();
    void pipelines(i64 mr = 0);
    bool key(const SDL_KeyboardEvent& k);
    bool browse();  // the page of the pipeline whose tab is in front (false: none is)
    void branch_state(const std::string& root, const std::string& branch, std::function<void(const std::string&)> got);
    void branch_open();  // the branch's pipeline's tab, else the merge requests
    std::string dump();

private:
    void glab_at(const std::string& root, std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);
    void glab_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);
    void mr_diff(i64 iid, const std::string& title);
    void mr_comments(i64 iid);
    void pipeline(i64 id, const std::string& title, const std::string& url);
    void log(i64 job, const std::string& title);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    ForgeAccess& forge_;
    SessionAccess& session_;
    std::map<i64, u64> tabs_;                          // (a pipeline's tab, by its id)
    std::map<u64, std::shared_ptr<GitlabPipeline>> pipes_;  // (by the tab's document)
    std::map<std::string, u64> logs_;
    struct {
        std::string root;
        i64 id = 0;
        std::string url;
    } branch_;  // (the pipeline branch_state last found: 0, none)
};

}  // namespace blit
