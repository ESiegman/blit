#pragma once
// GitLab through glab: its merge requests and pipelines, their jobs and
// logs, in tabs (appgitlab.cpp): a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct GitlabPipeline;  // a pipeline's tab

class GitLabFeature {
public:
    explicit GitLabFeature(AppCore& core) : core_(core) {}
    bool origin() const;  // (the repository's origin is on GitLab)
    void mrs();
    void pipelines(i64 mr = 0);
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    void glab_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);
    void mr_diff(i64 iid, const std::string& title);
    void mr_comments(i64 iid);
    void pipeline(i64 id, const std::string& title);
    void log(i64 job, const std::string& title);
    AppCore& core_;
    std::map<i64, u64> tabs_;                          // (a pipeline's tab, by its id)
    std::map<u64, std::shared_ptr<GitlabPipeline>> pipes_;  // (by the tab's document)
    std::map<std::string, u64> logs_;
};

}  // namespace blit
