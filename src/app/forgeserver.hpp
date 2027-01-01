#pragma once
// ForgeServer: a server that has the repository's pull requests and CI
// runs, asked for what apppr.cpp and appci.cpp show and told what they
// tell it: GitHub's (appgithub.cpp, through gh), Gitea's and Forgejo's
// (appgitea.cpp, over their API). One more server is one more of these:
// what shows them does not change. (GitLab's, whose merge requests and
// pipelines have tabs of their own, are appgitlab.cpp's.)
// Each call is from the main thread and gives its answer there, later:
// what went wrong first (none: ok()), then what was asked for.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "forgeread.hpp"

namespace blit {

struct ForgeFault {
    std::string why;  // for the user ("": it went well)
    int level = 1;    // (Status::notify's)
    bool ok() const { return why.empty(); }
};

enum class PrVerdict : u8 { kComment, kApprove, kRequestChanges };
enum class PrMerge : u8 { kMerge, kSquash, kRebase };

// The branch a pull request goes into, and the repository that has it
// ("owner/name"; "": origin's).
struct PrBase {
    std::string branch, repo;
};
// A pull request to make: of `branch`, as the server has it.
struct PrNew {
    std::string branch, base, title, body;
};

// Which CI runs to list: of a branch ("": of any), only those that failed.
struct CiRunsWanted {
    std::string branch;
    bool failed = false;
    int most = 30;
};

struct GitStatus;  // (git.hpp)

class ForgeServer {
public:
    using Done = std::function<void(const ForgeFault&)>;
    template <class T>
    using Got = std::function<void(const ForgeFault&, const T&)>;

    virtual ~ForgeServer() = default;

    // What it is called in a question or a message: "GitHub", "codeberg.org".
    virtual std::string name() = 0;

    // The open pull requests, or those closed and merged, the most lately
    // changed first; one as its tab shows it; the comments on its
    // lines (answers with reply_to); its changes, as a diff.
    virtual void pr_list(bool closed, Got<std::vector<PrInfo>> got) = 0;
    virtual void pr_view(i64 n, Got<PrView> got) = 0;
    virtual void pr_comments(i64 n, Got<std::vector<PrComment>> got) = 0;
    virtual void pr_diff(i64 n, Got<std::string> got) = 0;
    // Its branch checked out in the repository.
    virtual void pr_checkout(i64 n, Done done) = 0;
    // A comment on it; a review (its comments on lines: path, line and body);
    // an answer to a line's comment (the first of its thread, or one after it).
    virtual void pr_comment(i64 n, const std::string& text, Done done) = 0;
    virtual void pr_review(i64 n, PrVerdict verdict, const std::string& body, std::vector<PrComment> lines, Done done) = 0;
    virtual void pr_answer(i64 n, const PrComment& to, const std::string& text, Done done) = 0;
    virtual void pr_merge(i64 n, PrMerge how, Done done) = 0;
    // One made of a branch the server has: its number. Where such a one goes
    // into, and the remote its branch is pushed to first ("": not to be told).
    virtual void pr_create(const PrNew& pr, Got<i64> got) = 0;
    virtual void pr_base(Got<PrBase> got) = 0;
    virtual std::string pr_remote(const GitStatus&) { return "origin"; }
    // The open pull request of a branch, and its checks (number 0: none; asked in
    // the background, so nothing said of a fault).
    virtual void pr_of_branch(const std::string& root, const std::string& branch, std::function<void(i64 number, const std::vector<PrCheck>& checks)> got) = 0;

    // The latest CI runs of those wanted, the newest first; one with its jobs;
    // its artefacts, one of them unpacked into a folder; a job's log, each line
    // with its step and time where the server says enough to know them.
    virtual void ci_runs(const CiRunsWanted& want, Got<std::vector<CiRun>> got) = 0;
    virtual void ci_run(i64 run, Got<CiRunView> got) = 0;
    virtual void ci_artefacts(i64 run, Got<std::vector<CiArtefact>> got) = 0;
    virtual void ci_artefact(i64 run, const CiArtefact& a, const std::string& dir, Done done) = 0;
    virtual void ci_job_log(i64 run, i64 job, Got<std::vector<CiLogLine>> got) = 0;
    // Its failed jobs run again; it cancelled.
    virtual void ci_rerun(i64 run, Done done) = 0;
    virtual void ci_cancel(i64 run, Done done) = 0;
    // Text a runner wrote, its checkout's paths those of the repository at `root`.
    virtual std::string ci_here(std::string_view text, const std::string& root) = 0;
};

class GitAccess;

// Pull request `n` checked out by git alone, here and on another machine:
// its head fetched (refs/blit/pr/N), and the branch pr-N made of it, or
// brought up to it where it has nothing of its own.
void pr_checkout_by_git(GitAccess& repo, i64 n, ForgeServer::Done done);

}  // namespace blit
