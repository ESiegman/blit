#include "forgeread.hpp"

#include <utility>

#include "json.hpp"

namespace blit {

std::vector<PrInfo> pr_list_read(std::string_view text) {
    std::vector<PrInfo> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value p : doc.root()) {
        PrInfo i;
        i.number = p["number"].integer();
        i.title = std::string(p["title"].str());
        i.author = std::string(p["author"]["login"].str());
        i.branch = std::string(p["headRefName"].str());
        i.base = std::string(p["baseRefName"].str());
        i.draft = p["isDraft"].boolean();
        i.decision = std::string(p["reviewDecision"].str());
        out.push_back(std::move(i));
    }
    return out;
}

std::vector<PrComment> pr_comments_read(std::string_view text) {
    std::vector<PrComment> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value c : doc.root()) {
        PrComment m;
        m.id = c["id"].integer();
        m.reply_to = c["in_reply_to_id"].integer();
        m.path = std::string(c["path"].str());
        m.author = std::string(c["user"]["login"].str());
        m.body = std::string(c["body"].str());
        m.line = c["line"].integer();
        m.taken_out = c["side"].str() == "LEFT";
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<CiRun> ci_runs_read(std::string_view text) {
    std::vector<CiRun> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value r : doc.root())
        out.push_back({r["databaseId"].integer(), r["number"].integer(), std::string(r["status"].str()), std::string(r["conclusion"].str()),
                       std::string(r["workflowName"].str()), std::string(r["displayTitle"].str()), std::string(r["headBranch"].str()),
                       std::string(r["event"].str()), std::string(r["createdAt"].str())});
    return out;
}

bool ci_run_read(std::string_view text, CiRunView* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return false;
    const json::Value v = doc.root();
    *out = {std::string(v["displayTitle"].str()), std::string(v["status"].str()), std::string(v["conclusion"].str()), std::string(v["headBranch"].str()),
            std::string(v["headSha"].str()), std::string(v["event"].str()), {}};
    for (const json::Value j : v["jobs"]) {
        CiJob job{j["databaseId"].integer(), std::string(j["name"].str()), std::string(j["status"].str()), std::string(j["conclusion"].str()), {}};
        for (const json::Value s : j["steps"]) job.steps.push_back({std::string(s["name"].str()), std::string(s["status"].str()), std::string(s["conclusion"].str())});
        out->jobs.push_back(std::move(job));
    }
    return true;
}

std::vector<CiArtefact> ci_artefacts_read(std::string_view text) {
    std::vector<CiArtefact> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value a : doc.root()["artifacts"])
        out.push_back({std::string(a["name"].str()), static_cast<u64>(a["size_in_bytes"].integer()), a["expired"].boolean()});
    return out;
}

std::string ci_path_map(std::string_view line, const std::string& root) {
    std::string out;
    size_t at = 0;
    while (at < line.size()) {
        size_t best = std::string::npos, len = 0;
        for (const std::string_view head : {std::string_view("/home/runner/work/"), std::string_view("/Users/runner/work/"), std::string_view("D:\\a\\"), std::string_view("D:/a/")}) {
            const size_t p = line.find(head, at);
            if (p == std::string::npos || p >= best) continue;
            // (its repository's name, twice: R/R/)
            const char sep = head.back();
            const size_t a = p + head.size(), b = line.find(sep, a);
            if (b == std::string::npos || b == a) continue;
            const std::string_view repo = line.substr(a, b - a);
            const std::string twice = std::string(repo) + sep;
            if (line.substr(b + 1, twice.size()) != twice) continue;
            best = p, len = head.size() + 2 * twice.size();
        }
        if (best == std::string::npos) {
            out += line.substr(at);
            break;
        }
        out += line.substr(at, best - at);
        out += root + "/";
        at = best + len;
    }
    // (Windows's separators on what was mapped stay as the tools wrote them)
    return out;
}

std::vector<IssueRow> issues_read(std::string_view text) {
    std::vector<IssueRow> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value i : doc.root()) {
        IssueRow r{i["number"].integer(), std::string(i["title"].str()), std::string(i["author"]["login"].str()), {}, i["comments"].size()};
        for (const json::Value l : i["labels"]) r.labels += (r.labels.empty() ? "" : ", ") + std::string(l["name"].str());
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<GitLabMr> gitlab_mrs_read(std::string_view text) {
    std::vector<GitLabMr> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value m : doc.root())
        out.push_back({m["iid"].integer(), std::string(m["title"].str()), std::string(m["author"]["username"].str()), std::string(m["source_branch"].str()),
                       std::string(m["target_branch"].str()), std::string(m["web_url"].str()), m["draft"].boolean() || m["work_in_progress"].boolean()});
    return out;
}

std::vector<GitLabPipelineRow> gitlab_pipelines_read(std::string_view text) {
    std::vector<GitLabPipelineRow> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value p : doc.root())
        out.push_back({p["id"].integer(), std::string(p["status"].str()), std::string(p["ref"].str()), std::string(p["source"].str()), std::string(p["created_at"].str())});
    return out;
}

bool gitlab_jobs_read(std::string_view text, std::vector<GitLabJob>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(std::string(text))) return false;
    for (const json::Value j : doc.root())
        out->insert(out->begin(), {j["id"].integer(), std::string(j["name"].str()), std::string(j["stage"].str()), std::string(j["status"].str()),
                                   j["duration"].number(), j["allow_failure"].boolean()});
    return true;
}

std::string gitlab_project_path(std::string_view url) {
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

std::string gitlab_log_tidy(std::string_view raw) {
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

}  // namespace blit
