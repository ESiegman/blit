// Gitea's and Forgejo's pull requests and Actions runs, over their API
// (giteaapi.hpp: the requests and the answers read), by curl on a worker:
// what ForgeServer asks may take several requests, one after another. The
// server is the one origin is on (git.forge_urls says its address where an
// ssh origin cannot). Its token is the one the keychain keeps for that
// address (tokens.hpp), sent to it alone, through curl's standard input.
#include "appgitea.hpp"

#include <algorithm>
#include <filesystem>

#include "archive.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "giteaapi.hpp"
#include "httpask.hpp"
#include "json.hpp"
#include "netlog.hpp"
#include "process.hpp"
#include "tokens.hpp"
#include "uri.hpp"

namespace blit {

namespace {

constexpr size_t kPage = 50;      // (the most a server gives at once, unless it is set up otherwise)
constexpr int kMostPages = 40;    // (2,000 files or comments)

// What a server older than its Actions' API lacks.
constexpr const char* kNoRuns = "CI runs to show: this repository has no Actions, or the server is older than Gitea 1.25 or Forgejo 16";
constexpr const char* kNoLog = "log for this job: it has not started, its log is no longer kept, or the server is older than Gitea 1.25 or Forgejo 16";
constexpr const char* kNoRerun = "way to run a job again from outside its pages: Gitea 1.26 and Forgejo 17 have one";
constexpr const char* kNoCancel = "way to cancel a run from outside its pages: Forgejo 16 and the Gitea after 1.26 have one";

}  // namespace

class GiteaServer::Talk {
public:
    Talk(GiteaSite site, std::string agent, std::stop_token stop) : site_(std::move(site)), agent_(std::move(agent)), stop_(std::move(stop)), token_(server_token(site_.web)) {}

    // One request; its answer's body in *body, or why not. (needs: gitea_failed's.)
    ForgeFault go(std::string_view method, const std::string& what, const std::string& json, std::string* body, std::string_view needs = {}, const std::string& file = {}) {
        HttpAsk ask = gitea_ask(site_, method, what, json, token_);
        ask.out_file = file;
        if (!file.empty()) ask.most = 2ull << 30, ask.timeout_ms = 1'800'000;
        if (const std::string wrong = http_ask_wrong(ask); !wrong.empty()) return {site_.host + ": " + wrong};
        net_log("Gitea or Forgejo", http_shown(ask.url));
        HttpCurl curl = http_curl(ask, {}, agent_);
        ProcessSpec spec;
        spec.argv = std::move(curl.argv);
        spec.in = Stdio::kPipe;
        spec.err = Stdio::kPipe;
        std::string out, err;
        const int code = process_run(std::move(spec), &out, static_cast<int>(ask.timeout_ms) + 5000, stop_, curl.input, &err);
        std::ranges::fill(curl.input, '\0');
        if (code == kProcessFailed) return {"curl, which blit asks " + site_.host + " with, is not installed here"};
        HttpAnswer a = http_answer(ask, code, out, err);
        status_ = a.status;
        const auto total = std::ranges::find_if(a.headers, [](const auto& h) { return h.first == "x-total-count"; });
        total_ = total == a.headers.end() ? -1 : std::atoll(total->second.c_str());
        if (a.status < 200 || a.status > 299) return {gitea_failed(site_, a, !token_.empty(), needs)};
        if (body) *body = std::move(a.body);
        return {};
    }
    ForgeFault get(const std::string& what, std::string* body, std::string_view needs = {}) { return go("GET", what, {}, body, needs); }
    ForgeFault post(const std::string& what, const std::string& json, std::string* body = nullptr, std::string_view needs = {}) { return go("POST", what, json.empty() ? "{}" : json, body, needs); }
    int status() const { return status_; }  // (the last answer's)
    const GiteaSite& site() const { return site_; }

    // The comments on a pull request's lines, given its reviews.
    ForgeFault comments(const std::string& pr, const std::vector<i64>& reviews, std::vector<PrComment>* out) {
        for (const i64 id : reviews) {
            std::string said;
            if (ForgeFault f = get(pr + "/reviews/" + std::to_string(id) + "/comments", &said); !f.ok()) return f;
            gitea_comments_read(said, out);
        }
        gitea_threads(out);
        return {};
    }
    // Every page of a list, each given to `take`, which says how many it held.
    ForgeFault pages(const std::string& what, const std::function<size_t(const std::string&)>& take, std::string_view needs = {}) {
        size_t got = 0;
        for (int page = 1; page <= kMostPages; ++page) {
            std::string said;
            if (ForgeFault f = get(what + (what.contains('?') ? "&" : "?") + "limit=" + std::to_string(kPage) + "&page=" + std::to_string(page), &said, needs); !f.ok()) return f;
            const size_t n = take(said);
            got += n;
            if (!n || (total_ >= 0 ? got >= static_cast<size_t>(total_) : n < kPage)) break;
        }
        return {};
    }
    // A run's jobs. (Gitea gives them a page at a time, Forgejo all at once,
    // whatever page is asked for: a job already there is not another.)
    ForgeFault jobs(i64 run, std::vector<CiJob>* out) {
        return pages("/actions/runs/" + std::to_string(run) + "/jobs", [out](const std::string& s) {
            std::vector<CiJob> some;
            gitea_jobs_read(s, &some);
            const size_t had = out->size();
            for (CiJob& j : some)
                if (!std::ranges::contains(*out, j.id, &CiJob::id)) out->push_back(std::move(j));
            return out->size() - had;
        }, kNoRuns);
    }
    // The checks of a commit, and the run each is of (where the server says).
    void checks(const std::string& sha, std::vector<PrCheck>* out) {
        std::string status, runs;
        if (sha.empty() || !get("/commits/" + sha + "/status?limit=50", &status).ok()) return;
        if (status.contains("/actions/runs/")) (void)get("/actions/runs?limit=50&head_sha=" + sha, &runs);
        gitea_checks_read(status, runs, out);
    }

private:
    GiteaSite site_;
    std::string agent_;
    std::stop_token stop_;
    std::string token_;
    int status_ = 0;
    i64 total_ = -1;  // (how many a list has in all, as the last answer said)
};

namespace {

GiteaSite site_of(const std::string& origin, const Config& cfg) {
    GiteaSite site;
    const auto at = cfg.git_forge_urls.find(forge_host(origin));
    gitea_site(origin, at == cfg.git_forge_urls.end() ? std::string() : at->second, &site);
    return site;
}

std::string pr_path(i64 n) { return "/pulls/" + std::to_string(n); }
std::string run_path(i64 n) { return "/actions/runs/" + std::to_string(n); }

}  // namespace

std::string GiteaServer::address() { return site_of(repo_.git_origin(), workspace_.config()).web; }

std::string GiteaServer::name() {
    const GiteaSite site = site_of(repo_.git_origin(), workspace_.config());
    return site.host.empty() ? "the server" : site.host;
}

template <class T>
void GiteaServer::ask(std::function<ForgeFault(Talk&, T*)> work, Got<T> got) {
    GiteaSite site = site_of(repo_.git_origin(), workspace_.config());
    if (site.web.empty()) return got({"Origin's address names no repository on a Gitea or Forgejo server"}, T{});
    tasks_.job([site = std::move(site), agent = "blit/" + workspace_.version(), work = std::move(work), got = std::move(got)](std::stop_token stop) -> std::function<void()> {
        Talk talk(site, agent, stop);
        auto made = std::make_shared<T>();
        ForgeFault f = work(talk, made.get());
        return [f = std::move(f), made, got] { got(f, *made); };
    });
}

void GiteaServer::tell(std::function<ForgeFault(Talk&)> work, Done done) {
    ask<bool>([work = std::move(work)](Talk& t, bool*) { return work(t); }, [done = std::move(done)](const ForgeFault& f, const bool&) { done(f); });
}

void GiteaServer::pr_list(Got<std::vector<PrInfo>> got) {
    ask<std::vector<PrInfo>>(
        [](Talk& t, std::vector<PrInfo>* out) {
            std::string said;
            ForgeFault f = t.get("/pulls?state=open&limit=50", &said);
            *out = gitea_prs_read(said);
            return f;
        },
        std::move(got));
}

void GiteaServer::pr_view(i64 n, Got<PrView> got) {
    ask<PrView>(
        [n](Talk& t, PrView* v) -> ForgeFault {
            const std::string pr = pr_path(n);
            std::string said, sha;
            if (ForgeFault f = t.get(pr, &said); !f.ok()) return f;
            if (!gitea_pr_read(said, v, &sha)) return {t.site().host + "'s answer could not be read"};
            // (What more its tab shows: a part the server does not give fails the whole,
            // so that no tab says there are no reviews when they were not to be had.)
            const auto list = [](auto read, PrView* into) {
                return [read, into](const std::string& s) {
                    json::Doc doc;
                    read(s, into);
                    return doc.parse(s) ? doc.root().size() : 0;
                };
            };
            if (ForgeFault f = t.pages(pr + "/reviews", list(gitea_reviews_read, v)); !f.ok()) return f;
            if (ForgeFault f = t.get("/issues/" + std::to_string(n) + "/comments", &said); !f.ok()) return f;
            gitea_conversation_read(said, v);
            if (ForgeFault f = t.pages(pr + "/files", [v](const std::string& s) { return gitea_files_read(s, v); }); !f.ok()) return f;
            t.checks(sha, &v->checks);
            return {};
        },
        std::move(got));
}

void GiteaServer::pr_comments(i64 n, Got<std::vector<PrComment>> got) {
    ask<std::vector<PrComment>>(
        [n](Talk& t, std::vector<PrComment>* out) -> ForgeFault {
            std::vector<i64> reviews;
            const auto take = [&](const std::string& s) {
                const std::vector<i64> some = gitea_reviews_with_comments(s);
                reviews.insert(reviews.end(), some.begin(), some.end());
                json::Doc doc;
                return doc.parse(s) ? doc.root().size() : 0;
            };
            if (ForgeFault f = t.pages(pr_path(n) + "/reviews", take); !f.ok()) return f;
            return t.comments(pr_path(n), reviews, out);
        },
        std::move(got));
}

void GiteaServer::pr_diff(i64 n, Got<std::string> got) {
    ask<std::string>([n](Talk& t, std::string* out) { return t.get(pr_path(n) + ".diff", out); }, std::move(got));
}

// By git, here and on another machine: its head fetched (refs/blit/pr/N),
// and the branch pr-N made of it, or brought up to it where it has nothing
// of its own.
void GiteaServer::pr_checkout(i64 n, Done done) {
    const std::string branch = "pr-" + std::to_string(n), tag = "#" + std::to_string(n), head = "refs/blit/pr/" + std::to_string(n);
    const auto said = [](std::string text) { return ForgeFault{text.substr(0, text.find('\n'))}; };
    repo_.git_ask({"fetch", "--quiet", "origin", "+refs/pull/" + std::to_string(n) + "/head:" + head}, "Fetch " + tag, [this, branch, tag, head, said, done](bool ok, std::string text) {
        if (!ok) return done(said(std::move(text)));
        repo_.git_ask({"rev-parse", "--verify", "--quiet", "refs/heads/" + branch}, "Look for " + branch, [this, branch, tag, head, said, done](bool there, const std::string&) {
            std::vector<std::string> args = {"switch", "--quiet"};
            if (there) args.push_back(branch);
            else args.insert(args.end(), {"--no-track", "-c", branch, head});
            repo_.git_ask(std::move(args), "Switch to " + branch, [this, branch, tag, head, there, said, done](bool switched, std::string why) {
                if (!switched) return done(said(std::move(why)));
                if (!there) return done({});
                repo_.git_ask({"merge", "--quiet", "--ff-only", head}, "Bring " + branch + " up to date", [branch, tag, done](bool moved, const std::string&) {
                    done(moved ? ForgeFault{} : ForgeFault{branch + " has commits of its own, or was rebased on the server: checked out as it was, not brought up to " + tag});
                });
            });
        });
    });
}

void GiteaServer::pr_comment(i64 n, const std::string& text, Done done) {
    tell([n, json = "{\"body\":" + json::quoted(text) + "}"](Talk& t) { return t.post("/issues/" + std::to_string(n) + "/comments", json); }, std::move(done));
}

void GiteaServer::pr_review(i64 n, PrVerdict verdict, const std::string& body, std::vector<PrComment> lines, Done done) {
    const char* event = verdict == PrVerdict::kApprove ? "APPROVED" : verdict == PrVerdict::kRequestChanges ? "REQUEST_CHANGES" : "COMMENT";
    tell([n, json = gitea_review_json(event, body, lines)](Talk& t) { return t.post(pr_path(n) + "/reviews", json); }, std::move(done));
}

// (A comment on the same line joins its thread: the API has no answer of its own.)
void GiteaServer::pr_answer(i64 n, const PrComment& to, const std::string& text, Done done) {
    PrComment c = to;
    c.body = text;
    pr_review(n, PrVerdict::kComment, {}, {std::move(c)}, std::move(done));
}

void GiteaServer::pr_merge(i64 n, PrMerge how, Done done) {
    const std::string json = std::string("{\"Do\":\"") + (how == PrMerge::kMerge ? "merge" : how == PrMerge::kSquash ? "squash" : "rebase") + "\"}";
    tell([n, json](Talk& t) { return t.post(pr_path(n) + "/merge", json); }, std::move(done));
}

// Into the default branch, from the branch of the same name on the server.
void GiteaServer::pr_create(const std::string& title, const std::string& body, Got<i64> got) {
    const GitStatus* st = repo_.git_status_known();
    const std::string branch = st ? st->branch : std::string();
    if (branch.empty()) return got({"No branch checked out"}, 0);
    ask<i64>(
        [title, body, branch](Talk& t, i64* made) -> ForgeFault {
            std::string said;
            if (ForgeFault f = t.get("", &said); !f.ok()) return f;
            json::Doc doc;
            const std::string base = doc.parse(said) ? std::string(doc.root()["default_branch"].str()) : std::string();
            if (base.empty()) return {t.site().host + "'s answer could not be read"};
            if (base == branch) return {branch + " is the branch it would go into: make one for the change"};
            const std::string json = "{\"title\":" + json::quoted(title) + ",\"body\":" + json::quoted(body) + ",\"head\":" + json::quoted(branch) + ",\"base\":" + json::quoted(base) + "}";
            ForgeFault f = t.post("/pulls", json, &said);
            if (t.status() == 404) return {t.site().host + " has no branch " + branch + ": push it first"};
            if (f.ok() && doc.parse(said)) *made = doc.root()["number"].integer();
            return f;
        },
        std::move(got));
}

void GiteaServer::pr_of_branch(const std::string&, const std::string& branch, std::function<void(i64, const std::vector<PrCheck>&)> got) {
    ask<PrView>(
        [branch](Talk& t, PrView* v) -> ForgeFault {
            std::string said;
            if (ForgeFault f = t.get("/pulls?state=open&limit=50", &said); !f.ok()) return f;
            i64 n = 0;
            for (const PrInfo& p : gitea_prs_read(said))  // (its branch, or the one pr_checkout made of it)
                if (!n && (p.branch == branch || "pr-" + std::to_string(p.number) == branch)) n = p.number;
            if (!n) return {};
            std::string sha;
            if (ForgeFault f = t.get(pr_path(n), &said); !f.ok()) return f;
            if (gitea_pr_read(said, v, &sha)) t.checks(sha, &v->checks);
            return {};
        },
        [got = std::move(got)](const ForgeFault& f, const PrView& v) { got(f.ok() ? v.number : 0, v.checks); });
}

void GiteaServer::ci_runs(const std::string& branch, int most, Got<std::vector<CiRun>> got) {
    ask<std::vector<CiRun>>(
        [branch, most](Talk& t, std::vector<CiRun>* out) {
            // (Gitea narrows by branch=, Forgejo by ref=; each passes over the other's)
            std::string what = "/actions/runs?limit=" + std::to_string(branch.empty() ? most : 50);
            if (!branch.empty()) what += "&branch=" + percent_encoded(branch) + "&ref=" + percent_encoded("refs/heads/" + branch);
            std::string said;
            ForgeFault f = t.get(what, &said, kNoRuns);
            *out = gitea_runs_read(said);
            if (!branch.empty()) std::erase_if(*out, [&](const CiRun& r) { return r.branch != branch; });
            if (out->size() > static_cast<size_t>(most)) out->resize(static_cast<size_t>(most));
            return f;
        },
        std::move(got));
}

void GiteaServer::ci_run(i64 run, Got<CiRunView> got) {
    ask<CiRunView>(
        [run](Talk& t, CiRunView* v) -> ForgeFault {
            std::string said;
            if (ForgeFault f = t.get(run_path(run), &said, kNoRuns); !f.ok()) return f;
            if (!gitea_run_read(said, v)) return {t.site().host + "'s answer could not be read"};
            return t.jobs(run, &v->jobs);
        },
        std::move(got));
}

void GiteaServer::ci_artefacts(i64 run, Got<std::vector<CiArtefact>> got) {
    ask<std::vector<CiArtefact>>(
        [run](Talk& t, std::vector<CiArtefact>* out) {
            std::string said;
            ForgeFault f = t.get(run_path(run) + "/artifacts?limit=50", &said);
            *out = gitea_artefacts_read(said);
            return f;
        },
        std::move(got));
}

// Its zip downloaded beside the folder, and taken apart into it.
void GiteaServer::ci_artefact(i64, const CiArtefact& a, const std::string& dir, Done done) {
    tell(
        [a, dir](Talk& t) -> ForgeFault {
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(dir).parent_path(), ec);
            const std::string zip = dir + ".zip.part";
            ForgeFault f = t.go("GET", "/actions/artifacts/" + std::to_string(a.id) + "/zip", {}, nullptr, "artefact of that name to download", zip);
            std::string bytes, why;
            Archive all;
            u32 files = 0;
            if (f.ok() && (!fs_read(zip, &bytes, 2ull << 30) || !archive_read(std::move(bytes), a.name + ".zip", &all, &why) || !archive_extract(all, "", dir, &files, &why)))
                f = {"The artefact " + a.name + " could not be taken apart" + (why.empty() ? "" : ": " + why)};
            std::filesystem::remove(zip, ec);
            return f;
        },
        std::move(done));
}

void GiteaServer::ci_job_log(i64, i64 job, Got<std::vector<CiLogLine>> got) {
    ask<std::vector<CiLogLine>>(
        [job](Talk& t, std::vector<CiLogLine>* out) {
            std::string said;
            ForgeFault f = t.get("/actions/jobs/" + std::to_string(job) + "/logs", &said, kNoLog);
            if (f.ok()) *out = gitea_log_read(said);
            return f;
        },
        std::move(got));
}

// Gitea runs a run's failed jobs again when told to; Forgejo a job at a
// time, so each that failed is.
void GiteaServer::ci_rerun(i64 run, Done done) {
    tell(
        [run](Talk& t) -> ForgeFault {
            ForgeFault f = t.post(run_path(run) + "/rerun-failed-jobs", {});
            if (t.status() != 404 && t.status() != 405) return f;
            std::vector<CiJob> jobs;
            if (f = t.jobs(run, &jobs); !f.ok()) return f;
            std::erase_if(jobs, [](const CiJob& j) { return j.conclusion != "failure"; });
            if (jobs.empty()) return {"No failed jobs in this run"};
            for (size_t i = 0; i < jobs.size(); ++i) {
                f = t.post("/actions/jobs/" + std::to_string(jobs[i].id) + "/rerun", {}, nullptr, kNoRerun);
                if (!f.ok()) return i ? ForgeFault{std::to_string(i) + " of " + std::to_string(jobs.size()) + " failed jobs run again, then: " + f.why} : f;
            }
            return {};
        },
        std::move(done));
}

void GiteaServer::ci_cancel(i64 run, Done done) {
    tell([run](Talk& t) { return t.post(run_path(run) + "/cancel", {}, nullptr, kNoCancel); }, std::move(done));
}

std::string GiteaServer::ci_here(std::string_view text, const std::string& root) { return gitea_path_map(text, site_of(repo_.git_origin(), workspace_.config()), root); }

}  // namespace blit
