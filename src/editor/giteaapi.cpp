#include "giteaapi.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <map>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string text(json::Value v) { return std::string(v.str()); }

// A time as the servers write it, in their own zone ("2026-11-30T10:00:00+01:00"),
// in UTC; "" for one that is not set (year 1, or 1970).
std::string utc(std::string_view iso) {
    std::tm t{};
    const std::string s(iso);
    if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6 || t.tm_year < 1971) return {};
    t.tm_year -= 1900, t.tm_mon -= 1;
    time_t at = ::timegm(&t);
    if (const size_t zone = s.find_first_of("+-", 19); zone != std::string::npos) {
        int h = 0, m = 0;
        if (std::sscanf(s.c_str() + zone + 1, "%d:%d", &h, &m) == 2) at -= (s[zone] == '-' ? -1 : 1) * (h * 3600 + m * 60);
    }
    std::tm u{};
    ::gmtime_r(&at, &u);
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &u);
    return b;
}

// A run's or a job's state in GitHub's two words. Gitea says it so already;
// Forgejo in one ("success", "running", "blocked").
void state_words(std::string_view status, std::string_view conclusion, std::string* st, std::string* con) {
    *con = std::string(conclusion);
    if (status == "completed") *st = "completed";
    else if (status == "running" || status == "in_progress") *st = "in_progress";
    else if (status == "success" || status == "failure" || status == "cancelled" || status == "skipped") *st = "completed", *con = std::string(status);
    else *st = "queued";
}

// The branch a run is of: a pull request's by its number ("#12").
std::string ref_name(std::string_view ref) {
    for (const std::string_view head : {std::string_view("refs/heads/"), std::string_view("refs/tags/")})
        if (ref.starts_with(head)) return std::string(ref.substr(head.size()));
    if (ref.starts_with("refs/pull/")) {
        ref.remove_prefix(10);
        return "#" + std::string(ref.substr(0, ref.find('/')));
    }
    return std::string(ref);
}

struct RunFacts {
    std::string workflow, title, branch, sha;
};

RunFacts run_facts(json::Value r) {
    RunFacts f;
    // (Gitea: "path": "test.yml@refs/heads/main"; Forgejo: "workflow_id", "prettyref")
    const std::string_view path = r["path"].str();
    const size_t at = path.find('@');
    f.workflow = r["workflow_id"].exists() ? text(r["workflow_id"]) : std::string(path.substr(0, at));
    f.title = text(r["display_title"].exists() ? r["display_title"] : r["title"]);
    f.branch = text(r["head_branch"].exists() ? r["head_branch"] : r["prettyref"]);
    if ((f.branch.empty() || f.branch.starts_with("refs/")) && at != std::string_view::npos) f.branch = ref_name(path.substr(at + 1));
    f.sha = text(r["head_sha"].exists() ? r["head_sha"] : r["commit_sha"]);
    return f;
}

// ".../actions/runs/17/jobs/0" -> "17" ("": no run's address).
std::string_view run_in_url(std::string_view url) {
    const size_t at = url.find("/actions/runs/");
    if (at == std::string_view::npos) return {};
    url.remove_prefix(at + 14);
    return url.substr(0, url.find_first_not_of("0123456789"));
}

}  // namespace

std::string gitea_url_part(std::string_view s) {
    std::string out;
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += ch;
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", static_cast<unsigned>(c));
            out += b;
        }
    }
    return out;
}

std::string gitea_address(std::string_view typed) {
    typed = str_trim(typed);
    std::string scheme = "https://";
    if (const size_t at = typed.find("://"); at != std::string_view::npos) {
        scheme = str_lower(typed.substr(0, at + 3));
        typed.remove_prefix(at + 3);
    }
    if (scheme != "https://" && scheme != "http://") return {};
    const size_t slash = std::min(typed.find('/'), typed.size());
    std::string_view host = typed.substr(0, slash), path = typed.substr(slash);
    if (const size_t at = host.rfind('@'); at != std::string_view::npos) host.remove_prefix(at + 1);
    if (host.empty() || typed.find_first_of(" \t\r\n\"\\?#") != std::string_view::npos) return {};
    while (path.ends_with('/')) path.remove_suffix(1);
    if (path.ends_with("/api/v1")) path.remove_suffix(7);
    while (path.ends_with('/')) path.remove_suffix(1);
    return scheme + str_lower(host) + std::string(path);
}

bool gitea_site(std::string_view origin, std::string_view address, GiteaSite* out) {
    std::string_view rest, host;
    std::string scheme;
    if (const size_t at = origin.find("://"); at != std::string_view::npos) {  // https://HOST:PORT/SUB/OWNER/REPO.git, ssh://git@HOST:22/OWNER/REPO.git
        scheme = str_lower(origin.substr(0, at));
        rest = origin.substr(at + 3);
        const size_t slash = rest.find('/');
        if (slash == std::string_view::npos) return false;
        host = rest.substr(0, slash);
        rest.remove_prefix(slash + 1);
    } else {  // git@HOST:OWNER/REPO.git
        const size_t colon = origin.find(':');
        if (colon == std::string_view::npos || origin.substr(0, colon).find('/') != std::string_view::npos) return false;
        host = origin.substr(0, colon);
        rest = origin.substr(colon + 1);
    }
    if (const size_t at = host.rfind('@'); at != std::string_view::npos) host.remove_prefix(at + 1);
    const bool http = scheme == "http" || scheme == "https";
    if (!http) host = host.substr(0, host.starts_with('[') ? host.find(']') + 1 : host.find(':'));  // (ssh's port is not the pages')
    while (rest.starts_with('/')) rest.remove_prefix(1);
    while (rest.ends_with('/')) rest.remove_suffix(1);
    if (rest.ends_with(".git")) rest.remove_suffix(4);
    const size_t name = rest.rfind('/');
    if (host.empty() || name == std::string_view::npos || name == 0) return false;
    const size_t who = rest.substr(0, name).rfind('/');
    const size_t start = who == std::string_view::npos ? 0 : who + 1;
    out->owner = std::string(rest.substr(start, name - start));
    out->repo = std::string(rest.substr(name + 1));
    if (out->owner.empty() || out->repo.empty()) return false;
    // (a server under a folder of its host's: https://example.edu/git/OWNER/REPO)
    const std::string folder = http && who != std::string_view::npos ? "/" + std::string(rest.substr(0, who)) : std::string();
    out->web = address.empty() ? gitea_address((scheme == "http" ? "http://" : "https://") + std::string(host) + folder) : gitea_address(address);
    if (out->web.empty()) return false;
    out->host = out->web.substr(out->web.find("://") + 3);
    return true;
}

HttpAsk gitea_ask(const GiteaSite& site, std::string_view method, std::string_view what, std::string json, std::string_view token) {
    HttpAsk ask;
    ask.method = std::string(method);
    ask.url = site.web + "/api/v1/repos/" + gitea_url_part(site.owner) + "/" + gitea_url_part(site.repo) + std::string(what);
    // (A POST sent on by an http address to its https one arrives as a GET, answers 200 and has posted nothing.)
    ask.follow = method == "GET";
    if (!token.empty()) ask.headers.emplace_back("Authorization", "token " + std::string(token));
    if (!json.empty()) {
        ask.headers.emplace_back("Content-Type", "application/json");
        ask.has_body = true;
        ask.body = std::move(json);
    }
    ask.most = 48u << 20;
    return ask;
}

std::string gitea_failed(const GiteaSite& site, const HttpAnswer& a, bool signed_in, std::string_view needs) {
    if (!a.status) return site.host + ": " + a.why;
    std::string said;
    if (json::Doc doc; doc.parse(a.body)) said = text(doc.root()["message"]);
    std::ranges::replace(said, '\n', ' ');
    static constexpr const char* kKeep = "\"Keep a token in the keychain\xE2\x80\xA6\"";
    if (a.status == 401)
        return signed_in ? site.host + " does not take the token kept for it: " + kKeep + " keeps another"
                         : site.host + " wants a token for this: make one in its settings, under Applications, and " + kKeep + " keeps it";
    if (a.status >= 300 && a.status < 400) return site.host + " sends this on to another address, so it was not posted: git.forge_urls[\"" + site.host + "\"] in init.lua says where its pages are";
    if (a.status == 403) return site.host + " refuses this" + (said.empty() ? std::string() : ": " + said) + (signed_in ? " (the token may not be allowed it)" : "");
    if (a.status == 404 && !needs.empty()) return site.host + " has no " + std::string(needs);
    if (a.status == 404)
        return site.host + " has no such thing in " + site.owner + "/" + site.repo + (signed_in ? std::string(", or the token cannot see it") : std::string(", or it is private: ") + kKeep + " signs in");
    return site.host + (said.empty() ? " answered " + std::to_string(a.status) : ": " + said);
}

std::vector<PrInfo> gitea_prs_read(std::string_view json) {
    std::vector<PrInfo> out;
    json::Doc doc;
    if (!doc.parse(std::string(json))) return out;
    for (const json::Value p : doc.root()) {
        PrInfo i;
        i.number = p["number"].integer();
        i.title = text(p["title"]);
        i.author = text(p["user"]["login"]);
        i.branch = text(p["head"]["ref"]);
        i.base = text(p["base"]["ref"]);
        i.draft = p["draft"].boolean();
        out.push_back(std::move(i));
    }
    return out;
}

bool gitea_pr_read(std::string_view json, PrView* out, std::string* head_sha) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return false;
    const json::Value p = doc.root();
    out->number = p["number"].integer();
    out->title = text(p["title"]);
    out->body = text(p["body"]);
    out->author = text(p["user"]["login"]);
    out->head = text(p["head"]["ref"]);
    out->base = text(p["base"]["ref"]);
    out->additions = p["additions"].integer();
    out->deletions = p["deletions"].integer();
    *head_sha = text(p["head"]["sha"]);
    const bool open = text(p["state"]) == "open";
    out->state = p["merged"].boolean() ? "merged" : open && p["draft"].boolean() ? "draft" : text(p["state"]);
    if (open) out->merges = p["mergeable"].boolean() ? "mergeable" : "not mergeable as it is";
    if (open && p["requested_reviewers"].size() + p["requested_reviewers_teams"].size() > 0) out->decision = "review required";
    return out->number > 0;
}

void gitea_reviews_read(std::string_view json, PrView* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return;
    std::map<std::string, std::string> last;  // (each reviewer's verdict: the last they gave)
    for (const json::Value r : doc.root()) {
        const std::string state = text(r["state"]), who = text(r["user"]["login"]);
        if (state == "PENDING" || state == "REQUEST_REVIEW") continue;
        if (state == "APPROVED" || state == "REQUEST_CHANGES") {
            if (r["dismissed"].boolean()) last.erase(who);
            else last[who] = state;
        }
        if (const std::string body = text(r["body"]); body.find_first_not_of(" \r\n") != std::string::npos) out->conversation.push_back({who, utc(r["submitted_at"].str()), body});
    }
    const auto any = [&](const char* s) { return std::ranges::any_of(last, [&](const auto& l) { return l.second == s; }); };
    if (any("REQUEST_CHANGES")) out->decision = "changes requested";
    else if (any("APPROVED")) out->decision = "approved";
}

void gitea_conversation_read(std::string_view json, PrView* out) {
    json::Doc doc;
    if (doc.parse(std::string(json)))
        for (const json::Value c : doc.root()) out->conversation.push_back({text(c["user"]["login"]), utc(c["created_at"].str()), text(c["body"])});
    std::ranges::stable_sort(out->conversation, {}, &PrView::Said::when);  // (the reviews' words among them)
}

size_t gitea_files_read(std::string_view json, PrView* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return 0;
    for (const json::Value f : doc.root()) out->files.push_back({text(f["filename"]), f["additions"].integer(), f["deletions"].integer()});
    return doc.root().size();
}

void gitea_checks_read(std::string_view status_json, std::string_view runs_json, std::vector<PrCheck>* out) {
    // (A status links to its run's page, by the run's number in the
    // repository on some versions and its id on others: the run whose own
    // page that is says its id.)
    std::map<std::string, i64, std::less<>> runs;
    if (json::Doc doc; doc.parse(std::string(runs_json)))
        for (const json::Value r : doc.root()["workflow_runs"])
            if (const std::string_view n = run_in_url(r["html_url"].str()); !n.empty()) runs[std::string(n)] = r["id"].integer();
    json::Doc doc;
    if (!doc.parse(std::string(status_json))) return;
    for (const json::Value s : doc.root()["statuses"]) {
        const std::string_view is = s["status"].exists() ? s["status"].str() : s["state"].str();
        PrCheck c{text(s["context"]), is == "success" || is == "warning" ? CheckState::kPassed
                                      : is == "failure" || is == "error" ? CheckState::kFailed
                                      : is == "skipped"                  ? CheckState::kSkipped
                                                                         : CheckState::kWaiting};
        if (const auto it = runs.find(run_in_url(s["target_url"].str())); it != runs.end()) c.run = it->second;
        out->push_back(std::move(c));
    }
}

std::vector<i64> gitea_reviews_with_comments(std::string_view json) {
    std::vector<i64> out;
    json::Doc doc;
    if (!doc.parse(std::string(json))) return out;
    for (const json::Value r : doc.root())
        if (r["comments_count"].integer() > 0 && r["state"].str() != "PENDING") out.push_back(r["id"].integer());
    return out;
}

void gitea_comments_read(std::string_view json, std::vector<PrComment>* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return;
    for (const json::Value c : doc.root()) {
        PrComment m;
        m.id = c["id"].integer();
        m.path = text(c["path"]);
        m.author = text(c["user"]["login"]);
        m.body = text(c["body"]);
        m.line = c["position"].integer();
        if (!m.line && c["original_position"].integer()) m.line = c["original_position"].integer(), m.taken_out = true;
        out->push_back(std::move(m));
    }
}

void gitea_threads(std::vector<PrComment>* comments) {
    std::ranges::sort(*comments, {}, &PrComment::id);
    std::map<std::tuple<std::string, i64, bool>, i64> first;
    for (PrComment& c : *comments) {
        const auto [it, fresh] = first.try_emplace({c.path, c.line, c.taken_out}, c.id);
        if (!fresh) c.reply_to = it->second;
    }
}

std::string gitea_review_json(std::string_view event, std::string_view body, const std::vector<PrComment>& lines) {
    std::string out = "{\"event\":" + json::quoted(event) + ",\"body\":" + json::quoted(body) + ",\"comments\":[";
    for (const PrComment& c : lines) {
        if (!out.ends_with('[')) out += ',';
        out += "{\"path\":" + json::quoted(c.path) + ",\"body\":" + json::quoted(c.body) + ",\"new_position\":" + std::to_string(c.taken_out ? 0 : c.line) +
               ",\"old_position\":" + std::to_string(c.taken_out ? c.line : 0) + "}";
    }
    return out + "]}";
}

std::vector<CiRun> gitea_runs_read(std::string_view json) {
    std::vector<CiRun> out;
    json::Doc doc;
    if (!doc.parse(std::string(json))) return out;
    for (const json::Value r : doc.root()["workflow_runs"]) {
        const RunFacts f = run_facts(r);
        CiRun run;
        run.id = r["id"].integer();
        run.number = r["run_number"].exists() ? r["run_number"].integer() : r["index_in_repo"].integer();
        state_words(r["status"].str(), r["conclusion"].str(), &run.status, &run.conclusion);
        run.workflow = f.workflow;
        run.title = f.title;
        run.branch = f.branch;
        run.event = text(r["event"]);
        run.created = utc(r["created"].exists() ? r["created"].str() : r["created_at"].exists() ? r["created_at"].str() : r["started_at"].str());
        out.push_back(std::move(run));
    }
    return out;
}

bool gitea_run_read(std::string_view json, CiRunView* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json)) || !doc.root()["id"].exists()) return false;
    const json::Value r = doc.root();
    const RunFacts f = run_facts(r);
    out->title = f.title;
    out->branch = f.branch;
    out->sha = f.sha;
    out->event = text(r["event"]);
    state_words(r["status"].str(), r["conclusion"].str(), &out->status, &out->conclusion);
    return true;
}

bool gitea_jobs_read(std::string_view json, std::vector<CiJob>* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return false;
    const json::Value root = doc.root();
    for (const json::Value j : root["jobs"].exists() ? root["jobs"] : root) {  // (Forgejo: the list itself)
        CiJob job;
        job.id = j["id"].integer();
        job.name = text(j["name"]);
        state_words(j["status"].str(), j["conclusion"].str(), &job.status, &job.conclusion);
        for (const json::Value s : j["steps"]) {
            CiStep step;
            step.name = text(s["name"]);
            state_words(s["status"].str(), s["conclusion"].str(), &step.status, &step.conclusion);
            job.steps.push_back(std::move(step));
        }
        out->push_back(std::move(job));
    }
    return true;
}

std::vector<CiArtefact> gitea_artefacts_read(std::string_view json) {
    std::vector<CiArtefact> out;
    json::Doc doc;
    if (!doc.parse(std::string(json))) return out;
    const json::Value root = doc.root();
    for (const json::Value a : root["artifacts"].exists() ? root["artifacts"] : root)
        out.push_back({a["id"].integer(), text(a["name"]), static_cast<u64>(a["size_in_bytes"].integer()), a["expired"].boolean()});
    return out;
}

std::vector<CiLogLine> gitea_log_read(std::string_view log) {
    std::vector<CiLogLine> out;
    for (size_t at = 0; at < log.size();) {
        const size_t nl = std::min(log.find('\n', at), log.size());
        std::string_view l = ci_untimed(log.substr(at, nl - at));
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        out.push_back({{}, std::string(l)});
    }
    return out;
}

std::string gitea_path_map(std::string_view in, const GiteaSite& site, const std::string& root) {
    const std::string box = "/workspace/" + site.owner + "/" + site.repo + "/";
    static constexpr std::string_view kCache = "/.cache/act/", kHost = "/hostexecutor/";
    std::string out;
    out.reserve(in.size());
    // (The next of each, looked for again only once it is passed: the text may be a whole report.)
    size_t a = in.find(box), b = in.find(kCache);
    for (size_t at = 0; at < in.size();) {
        if (a < at) a = in.find(box, at);
        if (b < at) b = in.find(kCache, at);
        if (a == std::string_view::npos && b == std::string_view::npos) {
            out += in.substr(at);
            break;
        }
        size_t from = a, to = a + box.size();
        if (b < a) {
            // (the home folder before it is of the path; the hash after it)
            size_t hash = b + kCache.size();
            while (hash < in.size() && std::isxdigit(static_cast<unsigned char>(in[hash]))) ++hash;
            if (!in.substr(hash).starts_with(kHost)) {
                out += in.substr(at, b + kCache.size() - at);
                at = b + kCache.size();
                continue;
            }
            from = b, to = hash + kHost.size();
            const auto of_path = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '/' || c == '.' || c == '-' || c == '_'; };
            while (from > at && of_path(in[from - 1])) --from;
        }
        out += in.substr(at, from - at);
        out += root + "/";
        at = to;
    }
    return out;
}

}  // namespace blit
