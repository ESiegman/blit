#pragma once
// ForgeAccess: the forge the repository's origin is on: the pull requests
// and CI runs of GitHub's, a Gitea's or a Forgejo's (forgeserver.hpp),
// GitHub's issues (gh), GitLab's pipelines and merge requests (glab).
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

class ForgeServer;  // (forgeserver.hpp)

class ForgeAccess {
public:
    virtual ~ForgeAccess() = default;

    // GitHub's gh run in the repository with `args`, `done` given its status,
    // output and errors on the main thread.
    virtual void pr_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // The server origin is on, for its pull requests and CI runs (GitHub's
    // where origin does not say); false, said, where `what` ("Pull requests")
    // is of a server blit has none for (Bitbucket's, sourcehut's).
    virtual ForgeServer& forge_server() = 0;
    virtual bool forge_served(const char* what) = 0;

    // Whether the repository's origin is on GitLab; its pipelines listed in a
    // tab (through glab); the forge the origin is on ("github", "gitlab",
    // "gitea"...; "": not known).
    virtual bool gitlab_origin() = 0;
    virtual void gitlab_pipelines(i64 mr = 0) = 0;
    virtual std::string git_forge() = 0;

    // A branch's pull request's checks, as the Git tab says them (apppr.hpp).
    virtual std::string pr_branch_state(const std::string& root, const std::string& branch) = 0;

    // A CI run's tab (appci.hpp: its jobs, their steps and its artefacts), and a
    // job's log.
    virtual void ci_show_run(i64 run, const std::string& title) = 0;

    virtual void ci_log(i64 run, i64 job, const std::string& title) = 0;

    // GitLab's merge requests (appgitlab.hpp: through glab).
    virtual void gitlab_mrs() = 0;
    // A branch's merge request and its pipeline, as the Git tab says them
    // ("!7 ✓"; "": neither, or glab could not say).
    virtual void gitlab_branch_state(const std::string& root, const std::string& branch, std::function<void(const std::string&)> got) = 0;
};

}  // namespace blit
