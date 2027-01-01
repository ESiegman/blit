#pragma once
// What the forges answer, read (apppr.cpp, appci.cpp, appissues.cpp and
// appgitlab.cpp show it): gh's JSON of pull requests and their line
// comments, of the runs of the actions, their jobs and artefacts, of
// issues; glab's of merge requests; a runner's paths and a job's log made
// the repository's here. Gitea's and Forgejo's are read into the same
// (giteaapi.hpp).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A pull request as gh lists it.
struct PrInfo {
    i64 number = 0;
    std::string title, author, branch, base, decision;
    bool draft = false;
    std::string url;  // its page ("": not said)
    std::string state;  // "open", "closed", "merged" ("": not said, so open)
    bool over() const { return state == "closed" || state == "merged"; }
};

// A comment on a line of a pull request, as GitHub's API gives it.
struct PrComment {
    i64 id = 0, reply_to = 0;
    std::string path, author, body;
    i64 line = 0;  // in the pull request's version of the file (0: the line has changed since: not placed)
    bool taken_out = false;  // on a line the pull request takes out (its side is LEFT, its line the base's): listed, not placed
};

// A check of a pull request's: a CI job's, or a status another service set.
enum class CheckState : u8 { kWaiting, kRunning, kPassed, kFailed, kSkipped };
struct PrCheck {
    std::string name;  // "tests / macos"
    CheckState state = CheckState::kWaiting;
    i64 run = 0;  // the CI run it is of (0: none, or not known)
};

// A pull request as its tab shows it.
struct PrView {
    i64 number = 0;
    std::string title, body, author, head, base;
    std::string state;     // "open", "closed", "merged", "draft"
    std::string decision;  // "approved", "changes requested", "review required" ("": none)
    std::string merges;    // "mergeable", "conflicting" ("": not known)
    std::string url;       // its page
    i64 additions = 0, deletions = 0;
    struct File {
        std::string path;
        i64 additions = 0, deletions = 0;
    };
    struct Said {
        std::string author, when, body;  // (when: an ISO time)
    };
    std::vector<PrCheck> checks;
    std::vector<File> files;
    std::vector<Said> conversation;
};

// `gh pr view --json number,title,body,author,state,isDraft,reviewDecision,headRefName,
// baseRefName,additions,deletions,files,statusCheckRollup,comments,mergeable,url`.
// False where the answer is not JSON.
bool pr_view_read(std::string_view json, PrView* out);

// `gh pr list --json number,title,author,headRefName,baseRefName,isDraft,reviewDecision,url,state`.
std::vector<PrInfo> pr_list_read(std::string_view json);

// A repository as GitHub's API and Gitea's both say it: its default branch,
// which a pull request goes into, and its name ("owner/name"). False where
// the answer has no such branch.
bool pr_base_read(std::string_view json, std::string* branch, std::string* repo);

// Why git could not push, from all it said, in a line: the server's own word
// (a hook's, a protected branch's) where it has one, else git's.
std::string push_refusal(std::string_view said);

// Checks counted, as the Git tab's branch line and the status bar say them:
// " ✓3 ✗1 ●1", passed, failed and not over yet. One skipped, cancelled or
// neutral is over, and left out.
std::string checks_said(const std::vector<PrCheck>& checks);

// The pages `gh api --paginate` and `glab api --paginate` print, one array
// after another ("[1,2][3]"), as one array. What is anything else is as it was.
std::string json_pages(std::string_view text);

// `gh api repos/{owner}/{repo}/pulls/N/comments`.
std::vector<PrComment> pr_comments_read(std::string_view json);

// A run of a workflow's, as `gh run list --json
// databaseId,number,status,conclusion,workflowName,displayTitle,headBranch,event,createdAt`
// lists it.
struct CiRun {
    i64 id = 0, number = 0;
    std::string status, conclusion, workflow, title, branch, event, created;
};
std::vector<CiRun> ci_runs_read(std::string_view json);

// A run as `gh run view --json
// jobs,displayTitle,status,conclusion,headBranch,headSha,event,url` says it:
// its jobs and their steps.
struct CiStep {
    std::string name, status, conclusion;
};
struct CiJob {
    i64 id = 0;
    std::string name, status, conclusion;
    std::vector<CiStep> steps;
};
struct CiRunView {
    std::string title, status, conclusion, branch, sha, event;
    std::vector<CiJob> jobs;
    std::string url;  // its page
};
// False where the answer is not JSON.
bool ci_run_read(std::string_view json, CiRunView* out);

// A run's artefacts, as repos/{owner}/{repo}/actions/runs/N/artifacts has them.
struct CiArtefact {
    i64 id = 0;
    std::string name;
    u64 size = 0;
    bool expired = false;
};
// (Or the lists alone, one for each page: gh api --paginate --jq .artifacts.)
std::vector<CiArtefact> ci_artefacts_read(std::string_view json);

// A job's log by its lines: the step each is of ("": not known), and its
// text, the time the runner wrote before it left out.
struct CiLogLine {
    std::string step, text;
};
// As `gh run view --log` writes one: "JOB\tSTEP\tTIME text".
std::vector<CiLogLine> ci_log_read(std::string_view log);
// A job's log as its tab shows it: each line without its escape sequences
// (colours the server's page would draw), a step's name before its lines.
// off and style: where each colour starts (3: a step's name); line_of: each
// line of the log, its line in the text (from 0).
struct CiLogTab {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<u64> line_of;
};
CiLogTab ci_log_tab(const std::vector<CiLogLine>& log);
// A line without the time a runner wrote before it ("2026-01-02T03:04:05.1234567Z text").
std::string_view ci_untimed(std::string_view line);

// A log's line, or a whole report, as the runner wrote it, with its paths as the repository's
// here: the checkout's folder on a runner (/home/runner/work/R/R/,
// /Users/runner/work/R/R/, D:\a\R\R\, D:/a/R/R/), or named with nothing after it, is `root`.
std::string ci_path_map(std::string_view text, const std::string& root);
// Whether a folder's name written in a text ends at `at` (what follows is none of a name's letters).
bool path_name_ends(std::string_view text, size_t at);

// An issue as `gh issue list --json
// number,title,author,labels,comments,updatedAt,stateReason` lists it: its
// labels' names joined ("bug, ui"); unplanned: closed as not planned.
struct IssueRow {
    i64 number = 0;
    std::string title, author, labels;
    size_t comments = 0;
    bool unplanned = false;
};
std::vector<IssueRow> issues_read(std::string_view json);

// An issue's number as typed, "12" or "#12" (0: not one).
i64 issue_number(std::string_view typed);

// An open merge request as `glab mr list -F json` lists it.
struct GitLabMr {
    i64 iid = 0;
    std::string title, author, source, target, url;
    bool draft = false;
    bool fork = false;  // (its branch is another project's)
};
std::vector<GitLabMr> gitlab_mrs_read(std::string_view json);

// Whether what glab wrote says GitLab does not know who asks (HTTP's 401),
// and not only a number with 401 in it (a job's, a merge request's).
bool gitlab_not_signed_in(std::string_view said);

// A pipeline as projects/:id/pipelines lists it (glab api).
struct GitLabPipelineRow {
    i64 id = 0;
    std::string status, ref, source, created, url;
};
std::vector<GitLabPipelineRow> gitlab_pipelines_read(std::string_view json);

// A branch's state as the Git tab and the status bar say it, of its open
// merge request (0: none) and its latest pipeline's status ("": none):
// "!7 ✓", "!7", "CI ✗"; ✓ passed, ✗ failed, ⊘ cancelled or skipped, ○
// waiting for someone to start it, ● not over. "" where there is neither.
std::string gitlab_branch_said(i64 mr, std::string_view status);

// A pipeline's job, as projects/:id/pipelines/N/jobs lists them; read
// oldest first (GitLab lists the newest first). False where the answer is
// not JSON.
struct GitLabJob {
    i64 id = 0;
    std::string name, stage, status;
    double seconds = 0;
    bool allow_failure = false;
};
bool gitlab_jobs_read(std::string_view json, std::vector<GitLabJob>* out);

// A merge request's comments, as projects/:id/merge_requests/N/discussions
// has them, every page of it (json_pages): GitLab's own notes ("added 1
// commit") left out. first: it starts a thread; path, line: what it is on
// (the new side's line, else the old side's; "" and 0: on no line). False
// where the answer is not JSON.
struct GitLabNote {
    std::string author, body, path;
    i64 line = 0;
    bool first = false;
};
bool gitlab_notes_read(std::string_view json, std::vector<GitLabNote>* out);

// The project's path on its GitLab (group/sub/project) from origin's URL,
// whatever form it takes ("": none).
std::string gitlab_project_path(std::string_view url);

// Text a GitLab runner wrote (a log), its checkout's paths
// (/builds/GROUP/PROJECT/x.c) those of the repository at `root`.
std::string gitlab_path_map(std::string_view text, const std::string& project, const std::string& root);

// A job's log as it is shown: GitLab's section markers
// ("section_start:1700000000:build_script\r\e[0K") and colours out. (A log's
// alone: a diff is shown as it is.)
std::string gitlab_log_tidy(std::string_view raw);

}  // namespace blit
