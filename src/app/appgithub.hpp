#pragma once
// GitHub as a ForgeServer: its pull requests and CI runs through its own
// command, gh (its sign-in, its idea of which repository this is).
#include <functional>
#include <string>
#include <vector>

#include "forgeserver.hpp"
#include "gitaccess.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class GitHubServer final : public ForgeServer {
public:
    GitHubServer(Status& status, Workspace& workspace, GitAccess& repo, ScriptAccess& scripts)
        : status_(status), workspace_(workspace), repo_(repo), scripts_(scripts) {}

    // gh run in the repository with `args`, `done` given its status, output
    // and errors. A repository on another machine: gh runs here, pointed at
    // it by -R (its origin's GitHub name), and gh api's {owner}/{repo} spelt out.
    void run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);

    std::string name() override { return "GitHub"; }
    void pr_list(bool closed, Got<std::vector<PrInfo>> got) override;
    void pr_view(i64 n, Got<PrView> got) override;
    void pr_comments(i64 n, Got<std::vector<PrComment>> got) override;
    void pr_diff(i64 n, Got<std::string> got) override;
    void pr_checkout(i64 n, Done done) override;
    void pr_comment(i64 n, const std::string& text, Done done) override;
    void pr_review(i64 n, PrVerdict verdict, const std::string& body, std::vector<PrComment> lines, Done done) override;
    void pr_answer(i64 n, const PrComment& to, const std::string& text, Done done) override;
    void pr_merge(i64 n, PrMerge how, Done done) override;
    void pr_create(const PrNew& pr, Got<i64> got) override;
    void pr_base(Got<PrBase> got) override;
    std::string pr_remote(const GitStatus& st) override;
    void pr_of_branch(const std::string& root, const std::string& branch, std::function<void(i64, const std::vector<PrCheck>&)> got) override;
    void ci_runs(const std::string& branch, int most, Got<std::vector<CiRun>> got) override;
    void ci_run(i64 run, Got<CiRunView> got) override;
    void ci_artefacts(i64 run, Got<std::vector<CiArtefact>> got) override;
    void ci_artefact(i64 run, const CiArtefact& a, const std::string& dir, Done done) override;
    void ci_job_log(i64 run, i64 job, Got<std::vector<CiLogLine>> got) override;
    void ci_rerun(i64 run, Done done) override;
    void ci_cancel(i64 run, Done done) override;
    std::string ci_here(std::string_view text, const std::string& root) override;

private:
    bool there(std::vector<std::string>& args, std::string* cwd);  // (a repository on another machine: gh -R, run here)
    void tell(std::vector<std::string> args, Done done);           // (nothing of its output wanted)
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    ScriptAccess& scripts_;
};

}  // namespace blit
