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

#include "appgitlab.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "json.hpp"
#include "look.hpp"
#include "remote.hpp"

namespace blit {

struct GitlabPipeline {
    i64 id = 0;
    std::string title;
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
    if (code < 0 || code == 127) return "glab (GitLab's command) is not installed here";
    if (said.find("glab auth login") != std::string::npos || said.find("401") != std::string::npos) return "glab is not signed in to GitLab: run glab auth login in a terminal";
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
    if (s < 0) return {};
    if (s < 60) return "just now";
    if (s < 3600) return std::to_string(s / 60) + " min ago";
    if (s < 86400) return std::to_string(s / 3600) + " h ago";
    return std::to_string(s / 86400) + " d ago";
}

// The project's path on its GitLab (group/sub/project) from origin's URL,
// whatever form it takes ("": none).
std::string project_path(std::string_view url) {
    if (const size_t scheme = url.find("://"); scheme != std::string_view::npos) {
        url.remove_prefix(scheme + 3);
        const size_t slash = url.find('/');
        if (slash == std::string_view::npos) return {};
        url.remove_prefix(slash + 1);
    } else if (const size_t colon = url.find(':'); colon != std::string_view::npos) {  // (git@host:group/project.git)
        url.remove_prefix(colon + 1);
    } else {
        return {};
    }
    while (url.ends_with('/')) url.remove_suffix(1);
    if (url.ends_with(".git")) url.remove_suffix(4);
    return std::string(url);
}

// A runner's path (/builds/GROUP/PROJECT/x.c) taken as the repository's here.
std::string mapped(std::string_view line, const std::string& project, const std::string& root) {
    std::string out(line);
    if (project.empty() || root.empty()) return out;
    const std::string from = "/builds/" + project + "/";
    for (size_t at = out.find(from); at != std::string::npos; at = out.find(from, at + root.size() + 1)) out.replace(at, from.size(), root + "/");
    return out;
}

// A job's log as it is shown: GitLab's section markers
// ("section_start:1700000000:build_script\r\e[0K") and colours out.
std::string tidy_log(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw.compare(i, 14, "section_start:") == 0 || raw.compare(i, 12, "section_end:") == 0) {
            const size_t cr = raw.find('\r', i);
            i = cr == std::string_view::npos ? raw.size() : cr;
            continue;
        }
        const char c = raw[i];
        if (c == '\x1b') {
            if (i + 1 < raw.size() && raw[i + 1] == '[') {
                i += 2;
                while (i < raw.size() && !(raw[i] >= '@' && raw[i] <= '~')) ++i;
            }
            continue;
        }
        if (c == '\r') continue;
        out += c;
    }
    return out;
}

}  // namespace

// (Origin on a host named gitlab, or one git.forge or git.forges says is GitLab's.)
bool GitLabFeature::origin() const { return forge_.git_forge() == "gitlab"; }

// glab run in the repository (where it is: another machine's on that machine).
void GitLabFeature::glab_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) {
    const std::string root = workspace_.git_root();
    if (root.empty()) return status_.notify("Not in a git repository");
    std::string host, there = root;
    split_remote(root, &host, &there);
    args.insert(args.begin(), glab_program());
    tasks_.host_run(host, std::move(args), there, std::move(done));
}

// "Show the merge requests (GitLab)": the open ones, then what to do with the one chosen.
void GitLabFeature::mrs() {
    glab_run({"mr", "list", "-F", "json", "--per-page", "50"}, [this](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        json::Doc doc;
        std::vector<std::string> rows;
        struct Mr {
            i64 iid;
            std::string title, source, url;
        };
        std::vector<Mr> mrs;
        if (doc.parse(out))
            for (const json::Value m : doc.root()) {
                mrs.push_back({m["iid"].integer(), std::string(m["title"].str()), std::string(m["source_branch"].str()), std::string(m["web_url"].str())});
                const bool draft = m["draft"].boolean() || m["work_in_progress"].boolean();
                rows.push_back("!" + std::to_string(mrs.back().iid) + "  " + mrs.back().title + "  \xC2\xB7 " + std::string(m["author"]["username"].str()) + ", " +
                               mrs.back().source + " \xE2\x86\x92 " + std::string(m["target_branch"].str()) + (draft ? "  \xC2\xB7 draft" : ""));
            }
        if (mrs.empty()) return status_.notify("No open merge requests");
        status_.choose("Merge requests", std::move(rows), [this, mrs](int k) {
            if (k < 0 || static_cast<size_t>(k) >= mrs.size()) return;
            const Mr m = mrs[static_cast<size_t>(k)];
            const std::string n = std::to_string(m.iid);
            status_.choose("!" + n + "  " + m.title,
                             {"Check it out", "Show its changes", "Show its comments", "Approve it\xE2\x80\xA6", "Comment on it\xE2\x80\xA6", "Show its pipelines", "Open it in the browser"},
                             [this, m, n](int what) {
                                 switch (what) {
                                     case 0:
                                         glab_run({"mr", "checkout", n}, [this, n](int c, const std::string& o, const std::string& e) {
                                             if (c != 0) return status_.notify(glab_failed(c, o, e), 1);
                                             repo_.git_refresh();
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
                                     case 6: panels_.open_url(m.url); break;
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
        std::string text = tidy_log(out);
        std::vector<u32> off;
        std::vector<u8> style;
        for (size_t at = 0; at < text.size();) {
            size_t nl = text.find('\n', at);
            if (nl == std::string::npos) nl = text.size();
            const std::string_view l(text.data() + at, nl - at);
            const u8 st = l.starts_with("+++") || l.starts_with("---") || l.starts_with("diff ") || l.starts_with("index ") ? 4
                          : l.starts_with("@@")                                                                              ? 3
                          : l.starts_with("+")                                                                               ? 1
                          : l.starts_with("-")                                                                               ? 2
                                                                                                                             : 0;
            off.push_back(static_cast<u32>(at));
            style.push_back(st);
            at = nl + 1;
        }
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
    glab_run({"api", "projects/:id/merge_requests/" + std::to_string(iid) + "/discussions?per_page=100"}, [this, iid](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        json::Doc doc;
        if (!doc.parse(out)) return status_.notify("glab's answer could not be read", 1);
        const std::string root = workspace_.git_root();
        std::vector<ResultHit> hits;
        std::string md = "# !" + std::to_string(iid) + ": comments\n";
        size_t count = 0;
        for (const json::Value d : doc.root()) {
            bool first = true;
            for (const json::Value n : d["notes"]) {
                if (n["system"].boolean()) continue;
                const std::string who(n["author"]["username"].str()), body(n["body"].str());
                const json::Value pos = n["position"];
                const std::string path(pos["new_path"].str().empty() ? pos["old_path"].str() : pos["new_path"].str());
                const i64 line = pos["new_line"].integer() ? pos["new_line"].integer() : pos["old_line"].integer();
                if (first) md += "\n---\n\n" + (path.empty() ? std::string() : "**" + path + (line ? ":" + std::to_string(line) : std::string()) + "**\n\n");
                md += (first ? "" : "> ") + std::string("**") + who + "**: " + body + "\n\n";
                ++count;
                if (!path.empty() && line > 0) {
                    ResultHit h;
                    h.path = root + "/" + path;
                    h.line = static_cast<u32>(line - 1);
                    h.label = who + ": " + body.substr(0, body.find('\n'));
                    hits.push_back(std::move(h));
                }
                first = false;
            }
        }
        if (!count) return status_.notify("No comments on !" + std::to_string(iid));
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
        json::Doc doc;
        std::vector<std::string> rows;
        std::vector<std::pair<i64, std::string>> ids;
        if (doc.parse(out))
            for (const json::Value p : doc.root()) {
                const std::string title = "pipeline #" + std::to_string(p["id"].integer());
                ids.push_back({p["id"].integer(), title});
                const std::string when = ago(p["created_at"].str());
                rows.push_back(mark(p["status"].str()) + " " + title + "  \xC2\xB7 " + std::string(p["ref"].str()) + ", " + std::string(p["source"].str()) + (when.empty() ? "" : ", " + when));
            }
        if (ids.empty()) return status_.notify("No pipelines");
        status_.choose("Pipelines", std::move(rows), [this, ids](int k) {
            if (k >= 0 && static_cast<size_t>(k) < ids.size()) pipeline(ids[static_cast<size_t>(k)].first, ids[static_cast<size_t>(k)].second);
        });
    });
}

// A pipeline's tab: its jobs by stage, each marked, the cursor on the first that failed.
void GitLabFeature::pipeline(i64 id, const std::string& title) {
    glab_run({"api", "projects/:id/pipelines/" + std::to_string(id) + "/jobs?per_page=100"}, [this, id, title](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(glab_failed(code, out, err), 1);
        json::Doc doc;
        if (!doc.parse(out)) return status_.notify("glab's answer could not be read", 1);
        auto p = std::make_shared<GitlabPipeline>();
        p->id = id, p->title = title;
        // (the stages in the order their first job came, the jobs in each as GitLab lists them, oldest first)
        std::vector<std::string> stages;
        std::vector<json::Value> jobs;
        for (const json::Value j : doc.root()) jobs.insert(jobs.begin(), j);
        for (const json::Value& j : jobs)
            if (std::ranges::find(stages, std::string(j["stage"].str())) == stages.end()) stages.emplace_back(j["stage"].str());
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
        for (const std::string& s : stages) {
            put("", 0, 0, {});
            put(s, 3, 0, {});
            for (const json::Value& j : jobs) {
                if (j["stage"].str() != s) continue;
                const std::string name(j["name"].str()), status(j["status"].str());
                const double secs = j["duration"].number();
                const bool failed = status == "failed" && !j["allow_failure"].boolean();
                if (failed && failed_at < 0) failed_at = static_cast<i64>(p->job_of_line.size());
                if (first_job < 0) first_job = static_cast<i64>(p->job_of_line.size());
                put("  " + mark(status) + " " + name + (secs > 0 ? "  " + std::to_string(static_cast<i64>(secs)) + " s" : std::string()) +
                        (status == "failed" && j["allow_failure"].boolean() ? "  (allowed to fail)" : ""),
                    failed ? 3 : 0, j["id"].integer(), name);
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
            if (line < p->job_of_line.size() && p->job_of_line[line]) log(p->job_of_line[line], p->title + " " + p->name_of_line[line]);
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
        const std::string root = workspace_.git_root(), project = project_path(repo_.git_origin());
        std::string text = mapped(tidy_log(out), project, root);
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
