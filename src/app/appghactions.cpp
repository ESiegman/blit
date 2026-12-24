// GitHub Actions workflows written here (ghactions.hpp): "Check the
// workflows (actionlint)" runs actionlint in the output terminal, its
// findings Problems rows; "Run a workflow's job here (act)\xE2\x80\xA6" lists the
// jobs of the workflow in front (else of them all), the one at the
// cursor first, and act runs the one chosen in Docker. act runs Linux
// jobs only: a macOS or Windows job is listed, and says so.
#include <algorithm>

#include "appghactions.hpp"
#include "fsio.hpp"
#include "ghactions.hpp"
#include "git.hpp"
#include "missing.hpp"
#include "remote.hpp"

namespace blit {

namespace {

bool workflow_path(const std::string& p) { return p.find("/.github/workflows/") != std::string::npos && (p.ends_with(".yml") || p.ends_with(".yaml")); }

}  // namespace

void GhActionsFeature::check() {
    const std::string root = workspace_.git_root();
    if (root.empty() || is_remote(root)) return status_.notify("Checking the workflows: a git repository on this machine", 1);
    if (fs_kind(root + "/.github/workflows") != 2) return status_.notify("This repository has no .github/workflows", 1);
    const std::string cmd = "command -v actionlint >/dev/null 2>&1 || { echo 'actionlint is not installed (https://github.com/rhysd/actionlint: brew install actionlint, or go install github.com/rhysd/actionlint/cmd/actionlint@latest)' >&2; exit 127; }; " +
                            actionlint_command();
    tasks_.run_command(root, cmd, "Check the workflows (actionlint)", [this](int status) {
        if (status == 0) status_.notify("No problem in the workflows (actionlint)");
        else if (status == 127) status_.notify(not_installed("actionlint", "") + ": its tab says how to get it", 1);
        else status_.notify("actionlint found problems in the workflows: see Problems", 1);
    });
}

void GhActionsFeature::run_job() {
    const std::string root = workspace_.git_root();
    if (root.empty() || is_remote(root)) return status_.notify("Running a workflow's job: a git repository on this machine (act runs it in Docker here)", 1);
    // The workflow in front, where it is the repository's, else every one of those.
    std::vector<std::string> files;
    std::string front;
    u64 cursor_line = 0;
    if (const std::string path = docs_.front_path(); workflow_path(path) && !path_in_repo(root, path).empty()) {
        front = path;
        cursor_line = docs_.front_cursor_line() + 1;
        files.push_back(front);
    } else {
        for (const std::string& f : files_under(root + "/.github/workflows", {".yml", ".yaml"}, 0, 200)) files.push_back(f.starts_with("/") ? f : root + "/.github/workflows/" + f);
    }
    struct Pick {
        std::string rel;
        WorkflowJob job;
    };
    std::vector<Pick> picks;
    for (const std::string& f : files) {
        std::string text;
        if (!fs_read(f, &text, 4u << 20)) continue;
        const std::string rel = f == front ? path_in_repo(root, f) : f.substr(root.size() + 1);
        std::vector<WorkflowJob> jobs = workflow_jobs(text);
        // (The job the cursor is in first: the last one that starts above it.)
        if (f == front && cursor_line)
            for (size_t i = jobs.size(); i-- > 0;)
                if (jobs[i].line <= cursor_line) {
                    std::rotate(jobs.begin(), jobs.begin() + static_cast<std::ptrdiff_t>(i), jobs.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                    break;
                }
        for (WorkflowJob& j : jobs) picks.push_back({rel, std::move(j)});
    }
    if (picks.empty()) return status_.notify(files.empty() ? "This repository has no workflow in .github/workflows" : "No job found in the workflow", 1);
    std::vector<std::string> items;
    for (const Pick& p : picks)
        items.push_back(p.job.id + (p.job.name.empty() || p.job.name == p.job.id ? "" : " \xE2\x80\x94 " + p.job.name) + "  \xC2\xB7 " + p.rel +
                        (p.job.runs_on.empty() ? "" : "  \xC2\xB7 " + p.job.runs_on + (act_can_run(p.job.runs_on) ? "" : " (act runs Linux jobs only)")));
    status_.choose("Run a job here (act)", items, [this, picks, root](int i) {
        if (i < 0 || static_cast<size_t>(i) >= picks.size()) return;
        const Pick& p = picks[static_cast<size_t>(i)];
        if (!act_can_run(p.job.runs_on)) return status_.notify(p.job.id + " runs on " + p.job.runs_on + ": act runs Linux jobs only, in Docker", 1);
        const std::string cmd = "command -v act >/dev/null 2>&1 || { echo 'act is not installed (https://nektosact.com: brew install act)' >&2; exit 127; }; " + act_command(p.rel, p.job.id);
        tasks_.run_command(root, cmd, "act: " + p.job.id, [this, id = p.job.id](int status) {
            if (status == 0) status_.notify("act: " + id + " passed");
            else status_.notify(status == 127 ? not_installed("act", "") + ": its tab says how to get it" : "act: " + id + " failed: its tab has its output", 1);
        });
    });
}

}  // namespace blit
