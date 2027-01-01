#pragma once
// A Gitea or a Forgejo (Codeberg's, a school's own) as a ForgeServer: its
// pull requests and the runs of its Actions, over its API.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "forgeserver.hpp"
#include "gitaccess.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class GiteaServer final : public ForgeServer {
public:
    GiteaServer(TaskRunner& tasks, Workspace& workspace, GitAccess& repo) : tasks_(tasks), workspace_(workspace), repo_(repo) {}

    // The address of the server origin is on ("": origin names none).
    std::string address();

    std::string name() override;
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
    class Talk;  // requests one after another, on a worker
    // `work` on a worker, with the server origin is on; what it made and
    // what went wrong given to `got` on the main thread.
    template <class T>
    void ask(std::function<ForgeFault(Talk&, T*)> work, Got<T> got);
    void tell(std::function<ForgeFault(Talk&)> work, Done done);
    TaskRunner& tasks_;
    Workspace& workspace_;
    GitAccess& repo_;
};

}  // namespace blit
