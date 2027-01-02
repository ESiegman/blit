// GitHub's pull requests and CI runs, through its own command, gh: what
// ForgeServer asks, as gh's arguments, and gh's JSON read (forgeread.hpp).
// Each runs in the background.
#include "appgithub.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "paths.hpp"
#include "remote.hpp"

namespace blit {

namespace {

std::string gh_program() {
    const char* own = std::getenv("BLIT_GH");  // (the tests: a stand-in)
    return own && *own ? own : "gh";
}

// What went wrong, of gh's status, output and errors.
ForgeFault fault(int code, const std::string& out, const std::string& err) {
    if (code == 0) return {};
    return {gh_failed(code, out, err), code < 0 ? 1 : 0};
}

const ForgeFault kUnread{"gh's answer could not be read", 1};

}  // namespace

void GitHubServer::run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) {
    const std::string root = workspace_.git_root();
    if (root.empty()) return status_.notify("Not in a git repository");
    std::string cwd = root;
    if (!there(args, &cwd)) return;
    args.insert(args.begin(), gh_program());
    scripts_.script_run(std::move(args), cwd, std::move(done));
}

// For a repository on another machine: false, said, when gh cannot be
// pointed at it.
bool GitHubServer::there(std::vector<std::string>& args, std::string* cwd) {
    const std::string root = workspace_.git_root();
    std::string host, path;
    if (!split_remote(root, &host, &path)) return true;
    const std::string repo = github_repo(repo_.git_origin());
    if (repo.empty()) {
        status_.notify("The repository on " + host + " has no origin on GitHub, which gh needs", 1);
        return false;
    }
    for (std::string& a : args)
        for (size_t at = a.find("{owner}/{repo}"); at != std::string::npos; at = a.find("{owner}/{repo}", at + repo.size())) a.replace(at, 14, repo);
    if (!args.empty() && args[0] != "api") args.insert(args.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(2, args.size())), {"-R", repo});
    const std::string home = home_dir();
    *cwd = !home.empty() ? home : "/";
    return true;
}

void GitHubServer::tell(std::vector<std::string> args, Done done) {
    run(std::move(args), [done = std::move(done)](int code, const std::string& out, const std::string& err) { done(fault(code, out, err)); });
}

// (gh's "closed" has the merged ones too.)
void GitHubServer::pr_list(bool closed, Got<std::vector<PrInfo>> got) {
    std::vector<std::string> args = {"pr", "list", "--limit", "50", "--json", "number,title,author,headRefName,baseRefName,isDraft,reviewDecision,url,state"};
    if (closed) args.insert(args.begin() + 2, {"--state", "closed", "--search", "sort:updated-desc"});
    run(std::move(args),
        [got = std::move(got)](int code, const std::string& out, const std::string& err) { got(fault(code, out, err), pr_list_read(out)); });
}

void GitHubServer::pr_view(i64 n, Got<PrView> got) {
    run({"pr", "view", std::to_string(n), "--json", "number,title,body,author,state,isDraft,reviewDecision,headRefName,baseRefName,additions,deletions,files,statusCheckRollup,comments,mergeable,url"},
        [got = std::move(got)](int code, const std::string& out, const std::string& err) {
            PrView v;
            ForgeFault f = fault(code, out, err);
            if (f.ok() && !pr_view_read(out, &v)) f = kUnread;
            got(f, v);
        });
}

void GitHubServer::pr_comments(i64 n, Got<std::vector<PrComment>> got) {
    run({"api", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/comments", "--paginate"},
        [got = std::move(got)](int code, const std::string& out, const std::string& err) { got(fault(code, out, err), code == 0 ? pr_comments_read(out) : std::vector<PrComment>{}); });
}

void GitHubServer::pr_diff(i64 n, Got<std::string> got) {
    run({"pr", "diff", std::to_string(n), "--color", "never"},
        [got = std::move(got)](int code, const std::string& out, const std::string& err) { got(fault(code, out, err), out); });
}

// (gh makes or updates its branch.)
void GitHubServer::pr_checkout(i64 n, Done done) {
    if (is_remote(workspace_.git_root())) return pr_checkout_by_git(repo_, n, std::move(done));  // (gh would check it out here)
    tell({"pr", "checkout", std::to_string(n)}, std::move(done));
}

void GitHubServer::pr_comment(i64 n, const std::string& text, Done done) { tell({"pr", "comment", std::to_string(n), "--body", text}, std::move(done)); }

void GitHubServer::pr_review(i64 n, PrVerdict verdict, const std::string& body, std::vector<PrComment> lines, Done done) {
    if (lines.empty()) {
        std::vector<std::string> args = {"pr", "review", std::to_string(n), verdict == PrVerdict::kApprove ? "--approve" : verdict == PrVerdict::kRequestChanges ? "--request-changes" : "--comment"};
        if (!body.empty()) args.insert(args.end(), {"--body", body});
        return tell(std::move(args), std::move(done));
    }
    std::vector<std::string> args = {"api", "-X", "POST", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/reviews", "-f",
                                     std::string("event=") + (verdict == PrVerdict::kApprove ? "APPROVE" : verdict == PrVerdict::kRequestChanges ? "REQUEST_CHANGES" : "COMMENT")};
    if (!body.empty()) args.insert(args.end(), {"-f", "body=" + body});
    for (const PrComment& c : lines) args.insert(args.end(), {"-f", "comments[][path]=" + c.path, "-F", "comments[][line]=" + std::to_string(c.line), "-f", "comments[][body]=" + c.body});
    tell(std::move(args), std::move(done));
}

void GitHubServer::pr_answer(i64 n, const PrComment& to, const std::string& text, Done done) {
    const i64 first = to.reply_to ? to.reply_to : to.id;  // (an answer goes to the thread's first comment)
    tell({"api", "-X", "POST", "repos/{owner}/{repo}/pulls/" + std::to_string(n) + "/comments/" + std::to_string(first) + "/replies", "-f", "body=" + text}, std::move(done));
}

void GitHubServer::pr_merge(i64 n, PrMerge how, Done done) {
    tell({"pr", "merge", std::to_string(n), how == PrMerge::kMerge ? "--merge" : how == PrMerge::kSquash ? "--squash" : "--rebase"}, std::move(done));
}

// (gh takes the branch checked out, and finds which repository it was pushed
// to, a fork's or this one; for a repository on another machine it has to be
// told. The base is its own choice too: the one pr_base() says.)
void GitHubServer::pr_create(const PrNew& pr, Got<i64> got) {
    std::vector<std::string> args = {"pr", "create", "--title", pr.title, "--body", pr.body};
    if (is_remote(workspace_.git_root())) args.insert(args.end(), {"--head", pr.branch});
    run(std::move(args), [got = std::move(got)](int code, const std::string& out, const std::string& err) {
        // (its address: .../pull/12)
        const std::string url = out.substr(0, out.find_first_of("\r\n"));
        const size_t slash = url.rfind('/');
        got(fault(code, out, err), slash == std::string::npos ? 0 : std::atoll(url.c_str() + slash + 1));
    });
}

void GitHubServer::pr_base(Got<PrBase> got) {
    run({"api", "repos/{owner}/{repo}"}, [got = std::move(got)](int code, const std::string& out, const std::string& err) {
        PrBase base;
        ForgeFault f = fault(code, out, err);
        if (f.ok() && !pr_base_read(out, &base.branch, &base.repo)) f = kUnread;
        got(f, base);
    });
}

// (A fork's may be another than origin: the one the branch of that name is on
// already, else where the Git tab would push it.)
std::string GitHubServer::pr_remote(const GitStatus& st) {
    if (const std::string same = "/" + st.branch; !st.branch.empty() && st.upstream.ends_with(same)) return st.upstream.substr(0, st.upstream.size() - same.size());
    return gitui::push_remote(st);
}

void GitHubServer::pr_of_branch(const std::string& root, const std::string& branch, std::function<void(i64, const std::vector<PrCheck>&)> got) {
    if (github_repo(repo_.git_origin()).empty()) {
        std::string own, common, config;
        if (is_remote(root) || !git_dirs(root, &own, &common) || !fs_read(common + "/config", &config) || config.find("github.com") == std::string::npos) return got(0, {});  // (not GitHub's: not asked)
    }
    std::vector<std::string> args = {"pr", "view", "--json", "number,statusCheckRollup"};
    std::string cwd = root;
    if (is_remote(root)) args.insert(args.begin() + 2, branch);  // (gh cannot tell the branch checked out there: named)
    if (!there(args, &cwd)) return got(0, {});
    args.insert(args.begin(), gh_program());
    scripts_.script_run(std::move(args), cwd, [got = std::move(got)](int code, const std::string& out, const std::string&) {
        PrView v;
        if (code != 0 || !pr_view_read(out, &v)) return got(0, {});
        got(v.number, v.checks);
    });
}

// (gh lists one result at a time: those that failed are asked for by each way
// there is to, and put together.)
void GitHubServer::ci_runs(const CiRunsWanted& want, Got<std::vector<CiRun>> got) {
    struct Asked {
        size_t left = 0;
        ForgeFault fault;
        std::vector<CiRun> runs;
    };
    std::vector<std::string> results = {""};
    if (want.failed) results = {"failure", "timed_out", "startup_failure"};
    auto asked = std::make_shared<Asked>();
    asked->left = results.size();
    for (const std::string& result : results) {
        std::vector<std::string> args = {"run", "list"};
        if (!want.branch.empty()) args.insert(args.end(), {"--branch", want.branch});
        if (!result.empty()) args.insert(args.end(), {"--status", result});
        args.insert(args.end(), {"--limit", std::to_string(want.most), "--json", "databaseId,number,status,conclusion,workflowName,displayTitle,headBranch,event,createdAt"});
        run(std::move(args), [asked, got, most = static_cast<size_t>(want.most)](int code, const std::string& out, const std::string& err) {
            if (const ForgeFault f = fault(code, out, err); !f.ok() && asked->fault.ok()) asked->fault = f;
            for (CiRun& r : ci_runs_read(out))
                if (!std::ranges::contains(asked->runs, r.id, &CiRun::id)) asked->runs.push_back(std::move(r));
            if (--asked->left) return;
            std::ranges::stable_sort(asked->runs, std::greater<>(), &CiRun::created);
            if (asked->runs.size() > most) asked->runs.resize(most);
            got(asked->fault, asked->runs);
        });
    }
}

void GitHubServer::ci_run(i64 id, Got<CiRunView> got) {
    run({"run", "view", std::to_string(id), "--json", "jobs,displayTitle,status,conclusion,headBranch,headSha,event,url"}, [got = std::move(got)](int code, const std::string& out, const std::string& err) {
        CiRunView v;
        ForgeFault f = fault(code, out, err);
        if (f.ok() && !ci_run_read(out, &v)) f = kUnread;
        got(f, v);
    });
}

void GitHubServer::ci_artefacts(i64 id, Got<std::vector<CiArtefact>> got) {
    run({"api", "repos/{owner}/{repo}/actions/runs/" + std::to_string(id) + "/artifacts?per_page=100", "--paginate", "--jq", ".artifacts"},
        [got = std::move(got)](int code, const std::string& out, const std::string& err) { got(fault(code, out, err), code == 0 ? ci_artefacts_read(out) : std::vector<CiArtefact>{}); });
}

// (gh takes the zip apart: what comes is the folder)
void GitHubServer::ci_artefact(i64 id, const CiArtefact& a, const std::string& dir, Done done) { tell({"run", "download", std::to_string(id), "-n", a.name, "-D", dir}, std::move(done)); }

// (gh does not know the steps of some logs: they are then told by their times.)
void GitHubServer::ci_job_log(i64 id, i64 job, Got<std::vector<CiLogLine>> got) {
    run({"run", "view", std::to_string(id), "--job", std::to_string(job), "--log"}, [this, id, job, got = std::move(got)](int code, const std::string& out, const std::string& err) {
        if (code != 0) return got(fault(code, out, err), {});
        std::vector<CiLogLine> log = ci_log_read(out);
        if (std::ranges::none_of(log, [](const CiLogLine& l) { return l.step.empty() && !l.time.empty(); })) return got({}, log);
        ci_run(id, [job, got, log = std::move(log)](const ForgeFault&, const CiRunView& v) mutable {
            const auto of = std::ranges::find(v.jobs, job, &CiJob::id);
            if (of != v.jobs.end()) ci_log_steps(&log, of->steps);  // (not known: the log is shown all the same)
            got({}, log);
        });
    });
}

void GitHubServer::ci_rerun(i64 id, Done done) { tell({"run", "rerun", std::to_string(id), "--failed"}, std::move(done)); }
void GitHubServer::ci_cancel(i64 id, Done done) { tell({"run", "cancel", std::to_string(id)}, std::move(done)); }

std::string GitHubServer::ci_here(std::string_view text, const std::string& root) { return ci_path_map(text, root); }

}  // namespace blit
