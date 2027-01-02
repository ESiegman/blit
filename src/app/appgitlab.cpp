// GitLab, through its own command, glab (its sign-in, its idea of which
// project this is; a self-hosted GitLab as glab is set up for it): merge
// requests and pipelines, as apppr.cpp and appci.cpp have GitHub's.
//
// "Show the merge requests (GitLab)" lists the open ones; for the one
// chosen: check it out, its changes in a tab, its comments (those on lines
// in the quickfix list, gone to with Enter, ]q and [q; the rest on a page),
// approve it or comment on it (each asked first), its pipelines, or its
// page in the browser. "Show the pipelines (GitLab)" lists the latest; one
// chosen opens a tab of its jobs by stage, Enter on a job opens its log,
// read as a build's output is (its paths on the runner, /builds/GROUP/
// PROJECT/..., taken as the repository's here); r runs its failed jobs
// again and x cancels it (each asked first). Where origin is on a host
// named gitlab (or git.forge, git.forges say it is GitLab's), "Git: Pull
// requests" and "CI: Show the runs" come here.

#include <SDL3/SDL.h>

#include <cstdlib>
#include <ctime>
#include <memory>

#include "amount.hpp"
#include "appgitlab.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "forgeread.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "json.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "uri.hpp"

namespace blit {

struct GitlabPipeline {
    i64 id = 0;
    std::string title, url;
    std::vector<i64> job_of_line;  // (each line of its tab: the job on it, or 0)
    std::vector<std::string> name_of_line;
};

namespace {

std::string glab_program() {
    const char* own = std::getenv("BLIT_GLAB");  // (the tests: a stand-in)
    return own && *own ? own : "glab";
}

std::string glab_failed(int code, const std::string& out, const std::string& err) {
    const std::string& said = err.empty() ? out : err;
    const std::string first = said.substr(0, said.find('\n'));
    if (code < 0 || code == 127) return not_installed("glab", "") + " (GitLab's command)";
    if (gitlab_not_signed_in(said)) return "glab is not signed in to GitLab: run glab auth login in a terminal";
    if (said.find("none of the git remotes") != std::string::npos || said.find("no git remotes") != std::string::npos) return "This repository has no GitLab remote";
    return "glab: " + first;
}

// ✓ passed, ✗ failed, ⊘ cancelled or skipped, … still going, · anything else.
std::string mark(std::string_view status) {
    if (status == "success") return "\xE2\x9C\x93";
    if (status == "failed") return "\xE2\x9C\x97";
    if (status == "canceled" || status == "skipped") return "\xE2\x8A\x98";
    if (status == "running" || status == "pending" || status == "created" || status == "preparing" || status == "waiting_for_resource") return "\xE2\x80\xA6";
    return "\xC2\xB7";
}

std::string ago(std::string_view iso) {
    std::tm tm{};
    if (iso.size() < 19 || std::sscanf(std::string(iso).c_str(), "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return {};
    tm.tm_year -= 1900, tm.tm_mon -= 1;
    const i64 s = static_cast<i64>(std::time(nullptr)) - static_cast<i64>(timegm(&tm));
    return ago_text(s);
}

std::string pipeline_title(i64 id) { return "pipeline #" + std::to_string(id); }

}  // namespace

// (Origin on a host named gitlab, or one git.forge or git.forges says is GitLab's.)
bool GitLabFeature::origin() const { return forge_.git_forge() == "gitlab"; }

// glab run in the repository (where it is: another machine's on that machine).
void GitLabFeature::glab_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) {
    const std::string root = workspace_.git_root();
    if (root.empty()) return status_.notify("Not in a git repository");
    glab_at(root, std::move(args), std::move(done));
}

void GitLabFeature::glab_at(const std::string& root, std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) {
    std::string host, there = root;
    split_remote(root, &host, &there);
    args.insert(args.begin(), glab_program());
    tasks_.host_run(host, std::move(args), there, std::move(done));
}

// "Show the merge requests (GitLab)": the open ones, then what to do with the one chosen.
void GitLabFeature::mrs() {
    glab_run({"mr", "list", "-F", "json", "--per-page", "50"}, [this](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        std::vector<std::string> rows;
        const std::vector<GitLabMr> mrs = gitlab_mrs_read(out);
        for (const GitLabMr& m : mrs)
            rows.push_back("!" + std::to_string(m.iid) + "  " + m.title + "  \xC2\xB7 " + m.author + ", " + m.source + " \xE2\x86\x92 " + m.target + (m.draft ? "  \xC2\xB7 draft" : ""));
        if (mrs.empty()) return status_.notify("No open merge requests");
        status_.choose("Merge requests", std::move(rows), [this, mrs](int k) {
            if (k < 0 || static_cast<size_t>(k) >= mrs.size()) return;
            const GitLabMr m = mrs[static_cast<size_t>(k)];
            const std::string n = std::to_string(m.iid);
            status_.choose("!" + n + "  " + m.title,
                             {"Check it out", "Show its changes", "Show its comments", "Approve it\xE2\x80\xA6", "Comment on it\xE2\x80\xA6", "Show its pipelines", "Open it in the browser"},
                             [this, m, n](int what) {
                                 switch (what) {
                                     case 0:
                                         glab_run({"mr", "checkout", n}, [this, n](int c, const std::string& o, const std::string& e) {
                                             if (c != 0) return status_.notify(glab_failed(c, o, e), 1);
                                             repo_.git_switch_mark();  // (its branch's working set back without asking, as a pull request's: apppr.cpp)
                                             repo_.git_refresh();
                                             session_.reload_changed();  // (the files are the merge request's now)
                                             status_.notify("Checked out !" + n);
                                         });
                                         break;
                                     case 1: mr_diff(m.iid, m.title); break;
                                     case 2: mr_comments(m.iid); break;
                                     case 3:
                                         if (!status_.confirm("Approve !" + n + " on GitLab?", "Approve")) return;
                                         glab_run({"mr", "approve", n}, [this, n](int c, const std::string& o, const std::string& e) {
                                             if (c != 0) return status_.notify(glab_failed(c, o, e), 1);
                                             status_.notify("Approved !" + n);
                                         });
                                         break;
                                     case 4:
                                         status_.ask("Comment on !" + n, {}, [this, n](const std::string& text) {
                                             if (text.empty() || !status_.confirm("Post the comment on !" + n + " to GitLab?", "Post")) return;
                                             glab_run({"mr", "note", n, "-m", text}, [this, n](int c, const std::string& o, const std::string& e) {
                                                 if (c != 0) return status_.notify(glab_failed(c, o, e), 1);
                                                 status_.notify("Commented on !" + n);
                                             });
                                         });
                                         break;
                                     case 5: pipelines(m.iid); break;
                                     case 6: panels_.open_link_outside(m.url); break;
                                     default: break;
                                 }
                             });
        });
    });
}

// A merge request's changes, in a tab: glab mr diff's, coloured.
void GitLabFeature::mr_diff(i64 iid, const std::string& title) {
    glab_run({"mr", "diff", std::to_string(iid), "--color", "never"}, [this, iid, title](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        std::string text = out;
        std::vector<u32> off;
        std::vector<u8> style;
        diff_colours(text, &off, &style);
        u64 id = 0;
        Doc* d = panels_.view_open(&id, ("!" + std::to_string(iid) + " " + title + " (changes)").c_str());
        panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
        d->style_bits[1] = kInkAdded << kCellInkShift;
        d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    });
}

// Its comments: those on lines in the quickfix list (the new side's line,
// else the old side's), every one on a page, as threads.
void GitLabFeature::mr_comments(i64 iid) {
    glab_run({"api", "projects/:id/merge_requests/" + std::to_string(iid) + "/discussions?per_page=100", "--paginate"}, [this, iid](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        std::vector<GitLabNote> notes;
        if (!gitlab_notes_read(out, &notes)) return status_.notify("glab's answer could not be read", 1);
        const std::string root = workspace_.git_root();
        std::vector<ResultHit> hits;
        std::string md = "# !" + std::to_string(iid) + ": comments\n";
        for (const GitLabNote& n : notes) {
            if (n.first) md += "\n---\n\n" + (n.path.empty() ? std::string() : "**" + n.path + (n.line ? ":" + std::to_string(n.line) : std::string()) + "**\n\n");
            md += (n.first ? "" : "> ") + std::string("**") + n.author + "**: " + n.body + "\n\n";
            if (!n.path.empty() && n.line > 0) {
                ResultHit h;
                h.path = root + "/" + n.path;
                h.line = static_cast<u32>(n.line - 1);
                h.label = n.author + ": " + n.body.substr(0, n.body.find('\n'));
                hits.push_back(std::move(h));
            }
        }
        if (notes.empty()) return status_.notify("No comments on !" + std::to_string(iid));
        panels_.open_page("!" + std::to_string(iid) + " comments", md);
        if (!hits.empty()) {
            const std::string title = "!" + std::to_string(iid) + ": " + std::to_string(hits.size()) + (hits.size() == 1 ? " comment on a line" : " comments on lines");
            panels_.quickfix(title, std::move(hits));
        }
    });
}

// "Show the pipelines (GitLab)": the latest (a merge request's, given one), the newest first.
void GitLabFeature::pipelines(i64 mr) {
    const std::string what = mr ? "projects/:id/merge_requests/" + std::to_string(mr) + "/pipelines" : "projects/:id/pipelines?per_page=30";
    glab_run({"api", what}, [this](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        std::vector<std::string> rows;
        std::vector<GitLabPipelineRow> all = gitlab_pipelines_read(out);
        for (const GitLabPipelineRow& p : all) {
            const std::string title = pipeline_title(p.id);
            const std::string when = ago(p.created);
            rows.push_back(mark(p.status) + " " + title + "  \xC2\xB7 " + p.ref + ", " + p.source + (when.empty() ? "" : ", " + when));
        }
        if (all.empty()) return status_.notify("No pipelines");
        status_.choose("Pipelines", std::move(rows), [this, all = std::move(all)](int k) {
            if (k < 0 || static_cast<size_t>(k) >= all.size()) return;
            const GitLabPipelineRow& p = all[static_cast<size_t>(k)];
            pipeline(p.id, pipeline_title(p.id), p.url);
        });
    });
}

// A pipeline's tab: its jobs by stage, each marked, the cursor on the first that failed.
void GitLabFeature::pipeline(i64 id, const std::string& title, const std::string& url) {
    glab_run({"api", "projects/:id/pipelines/" + std::to_string(id) + "/jobs?per_page=100", "--paginate"}, [this, id, title, url](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        std::vector<GitLabJob> jobs;
        if (!gitlab_jobs_read(out, &jobs)) return status_.notify("glab's answer could not be read", 1);
        auto p = std::make_shared<GitlabPipeline>();
        p->id = id, p->title = title, p->url = url;
        // (the stages in the order their first job came, the jobs in each as GitLab lists them, oldest first)
        std::vector<std::string> stages;
        for (const GitLabJob& j : jobs)
            if (std::ranges::find(stages, j.stage) == stages.end()) stages.push_back(j.stage);
        std::string text;
        std::vector<u32> off;
        std::vector<u8> style;
        i64 failed_at = -1, first_job = -1;
        auto put = [&](const std::string& l, u8 st, i64 job, const std::string& name) {
            off.push_back(static_cast<u32>(text.size()));
            style.push_back(st);
            text += l + "\n";
            p->job_of_line.push_back(job);
            p->name_of_line.push_back(name);
        };
        put(title + "  \xC2\xB7 Enter: a job's log; r runs the failed jobs again, x cancels", 3, 0, {});
        if (!url.empty()) put(url, 4, 0, {});
        for (const std::string& s : stages) {
            put("", 0, 0, {});
            put(s, 3, 0, {});
            for (const GitLabJob& j : jobs) {
                if (j.stage != s) continue;
                const bool failed = j.status == "failed" && !j.allow_failure;
                if (failed && failed_at < 0) failed_at = static_cast<i64>(p->job_of_line.size());
                if (first_job < 0) first_job = static_cast<i64>(p->job_of_line.size());
                put("  " + mark(j.status) + " " + j.name + (j.seconds > 0 ? "  " + std::to_string(static_cast<i64>(j.seconds)) + " s" : std::string()) +
                        (j.status == "failed" && j.allow_failure ? "  (allowed to fail)" : ""),
                    failed ? 3 : 0, j.id, j.name);
            }
        }
        u64& tab = tabs_[id];
        Doc* d = panels_.view_open(&tab, ("GitLab: " + title).c_str());
        pipes_[d->id] = p;
        panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), failed_at >= 0 ? failed_at : first_job >= 0 ? first_job : 0, 0);
    });
}

bool GitLabFeature::key(const SDL_KeyboardEvent& k) {
    const auto it = pipes_.find(docs_.front_doc()->id);
    if (it == pipes_.end() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const std::shared_ptr<GitlabPipeline> p = it->second;
    const u64 line = docs_.front_cursor_line();
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (line == 1 && !p->url.empty()) panels_.open_link_outside(p->url);
            else if (line < p->job_of_line.size() && p->job_of_line[line]) log(p->job_of_line[line], p->title + " " + p->name_of_line[line]);
            return true;
        case SDLK_R:
        case SDLK_X: {
            panels_.key_taken();
            const bool cancel = k.key == SDLK_X;
            if (!status_.confirm(cancel ? "Cancel " + p->title + "?" : "Run the failed jobs of " + p->title + " again?", cancel ? "Cancel it" : "Run again")) return true;
            glab_run({"api", "-X", "POST", "projects/:id/pipelines/" + std::to_string(p->id) + (cancel ? "/cancel" : "/retry")},
                     [this, p, cancel](int c, const std::string& o, const std::string& e) {
                         if (c != 0) return status_.notify(glab_failed(c, o, e), 1);
                         status_.notify(cancel ? p->title + " cancelled" : "The failed jobs of " + p->title + " run again");
                     });
            return true;
        }
        default: return false;
    }
}

// A job's log, in a tab of its own, read as a build's output is: its
// problems in the Problems tab, in the files here.
void GitLabFeature::log(i64 job, const std::string& title) {
    status_.notify("Reading the log of " + title + "\xE2\x80\xA6");
    glab_run({"api", "projects/:id/jobs/" + std::to_string(job) + "/trace"}, [this, title](int code, const std::string& out, const std::string& err) {
        status_.unnotify("Reading the log of " + title + "\xE2\x80\xA6");
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        const std::string root = workspace_.git_root(), project = gitlab_project_path(repo_.git_origin());
        std::string text = gitlab_path_map(gitlab_log_tidy(out), project, root);
        BuildScan scan(root, [](const std::string& p) { return fs_kind(p) == 1; });
        scan.feed(text);
        scan.finish();
        u64& id = logs_[title];
        Doc* d = panels_.view_open(&id, ("GitLab log: " + title).c_str());
        std::vector<BuildProblem> found = std::move(scan.found());
        const i64 first = found.empty() ? -1 : static_cast<i64>(found.front().out_line) - 1;
        panels_.view_fill(d->id, std::move(text), {0}, {0}, first, 0);
        const size_t n = found.size();
        build_.forget_problems(d->id);
        build_.build_crashes(d->id, "GitLab: " + title, std::move(found));
        status_.notify(n ? std::to_string(n) + (n == 1 ? " problem" : " problems") + " in the log of " + title : "The log of " + title + ": no problems found in it");
    });
}

bool GitLabFeature::browse() {
    const auto it = pipes_.find(docs_.front_doc()->id);
    if (it == pipes_.end()) return false;
    if (it->second->url.empty()) status_.notify("No address known for " + it->second->title, 1);
    else panels_.open_link_outside(it->second->url);
    return true;
}

// The branch's open merge request (not a fork's of the same name), then its
// latest pipeline, or the branch's where it has no merge request. blit asks
// by itself, once a minute: what goes wrong is not said.
void GitLabFeature::branch_state(const std::string& root, const std::string& branch, std::function<void(const std::string&)> got) {
    if (branch.empty()) return got({});
    const std::string ref = percent_encoded(branch);
    glab_at(root, {"api", "projects/:id/merge_requests?state=opened&source_branch=" + ref + "&per_page=20"},
            [this, root, ref, got = std::move(got)](int code, const std::string& out, const std::string&) {
        if (code != 0) return branch_ = {}, got({});
        const std::vector<GitLabMr> mrs = gitlab_mrs_read(out);
        const auto own = std::ranges::find(mrs, false, &GitLabMr::fork);
        const i64 mr = own == mrs.end() ? 0 : own->iid;
        glab_at(root, {"api", mr ? "projects/:id/merge_requests/" + std::to_string(mr) + "/pipelines?per_page=1" : "projects/:id/pipelines?ref=" + ref + "&per_page=1"},
                [this, root, mr, got](int failed, const std::string& said, const std::string&) {
            const std::vector<GitLabPipelineRow> latest = failed ? std::vector<GitLabPipelineRow>{} : gitlab_pipelines_read(said);
            branch_ = {};
            if (!latest.empty()) branch_ = {root, latest[0].id, latest[0].url};
            got(gitlab_branch_said(mr, latest.empty() ? std::string() : latest[0].status));
        });
    });
}

void GitLabFeature::branch_open() {
    if (branch_.id && branch_.root == workspace_.git_root()) pipeline(branch_.id, pipeline_title(branch_.id), branch_.url);
    else mrs();
}

// (The tests.) The pipeline tab in front: each job's line.
std::string GitLabFeature::dump() {
    const auto it = pipes_.find(docs_.front_doc()->id);
    if (it == pipes_.end()) return "no pipeline";
    std::string out;
    for (size_t i = 0; i < it->second->job_of_line.size(); ++i)
        if (it->second->job_of_line[i]) out += (out.empty() ? "" : " | ") + std::to_string(it->second->job_of_line[i]) + " " + it->second->name_of_line[i];
    return out;
}

}  // namespace blit
