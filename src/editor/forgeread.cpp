#include "forgeread.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "escapes.hpp"
#include "json.hpp"
#include "logread.hpp"
#include "logtable.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string lower_words(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = c == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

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
        i.url = std::string(p["url"].str());
        i.state = lower_words(p["state"].str());
        out.push_back(std::move(i));
    }
    return out;
}

bool pr_base_read(std::string_view text, std::string* branch, std::string* repo) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return false;
    *branch = std::string(doc.root()["default_branch"].str());
    *repo = std::string(doc.root()["full_name"].str());
    return !branch->empty();
}

std::string push_refusal(std::string_view said) {
    std::string first, server, rejected;  // (git's first word, the server's, and why a ref was turned down)
    while (!said.empty()) {
        const size_t end = said.find('\n');
        std::string_view line = str_trim(said.substr(0, end));
        said = end == std::string_view::npos ? std::string_view{} : said.substr(end + 1);
        // (Progress is written over itself: the last of it.)
        if (const size_t cr = line.rfind('\r'); cr != std::string_view::npos) line = str_trim(line.substr(cr + 1));
        const bool theirs = line.starts_with("remote:");
        if (theirs) line = str_trim(line.substr(7));
        for (const std::string_view lead : {"error:", "fatal:", "ERROR:"})
            if (line.starts_with(lead)) line = str_trim(line.substr(lead.size()));
        if (line.find_first_not_of("-=*# ") == std::string_view::npos || line.starts_with("hint:") || line.starts_with("warning:") || line.starts_with("To ")) continue;
        if (line.starts_with("! [")) {
            const size_t open = line.rfind(" (");
            if (rejected.empty() && open != std::string_view::npos && line.ends_with(')')) rejected = std::string(line.substr(open + 2, line.size() - open - 3));
            continue;
        }
        if (theirs && (line.starts_with("Resolving deltas") || line.starts_with("Counting objects") || line.starts_with("Compressing objects") || line.starts_with("Processed ") || line.starts_with("Processing changes"))) continue;
        std::string& into = theirs ? server : first;
        if (into.empty()) into = std::string(line);
    }
    if (rejected == "non-fast-forward" || rejected == "fetch first") return "the branch there has commits this one does not";
    if (!server.empty()) return rejected.empty() ? server : server + " (" + rejected + ")";
    if (!rejected.empty()) return rejected;
    return first.empty() ? "git did not say why" : first;
}

namespace {

// A check run's state (its status, then its conclusion), or a status's.
CheckState check_state(std::string_view status, std::string_view conclusion, std::string_view state) {
    if (!state.empty()) {  // (a status, not a check run: SUCCESS, FAILURE, PENDING, ERROR)
        if (state == "SUCCESS") return CheckState::kPassed;
        return state == "FAILURE" || state == "ERROR" ? CheckState::kFailed : CheckState::kWaiting;
    }
    if (status != "COMPLETED") return status == "IN_PROGRESS" ? CheckState::kRunning : CheckState::kWaiting;
    if (conclusion == "SUCCESS") return CheckState::kPassed;
    if (conclusion == "FAILURE" || conclusion == "TIMED_OUT" || conclusion == "STARTUP_FAILURE" || conclusion == "ACTION_REQUIRED") return CheckState::kFailed;
    return CheckState::kSkipped;
}

}  // namespace

bool pr_view_read(std::string_view text, PrView* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return false;
    const json::Value v = doc.root();
    *out = {};
    out->number = v["number"].integer();
    out->title = std::string(v["title"].str());
    out->body = std::string(v["body"].str());
    out->author = std::string(v["author"]["login"].str());
    out->head = std::string(v["headRefName"].str());
    out->base = std::string(v["baseRefName"].str());
    out->state = v["isDraft"].boolean() ? "draft" : lower_words(v["state"].str());
    out->decision = lower_words(v["reviewDecision"].str());
    if (const std::string_view m = v["mergeable"].str(); m != "UNKNOWN") out->merges = lower_words(m);
    out->url = std::string(v["url"].str());
    out->additions = v["additions"].integer();
    out->deletions = v["deletions"].integer();
    for (const json::Value c : v["statusCheckRollup"]) {
        const std::string name(c["name"].exists() ? c["name"].str() : c["context"].str()), wf(c["workflowName"].str());
        PrCheck k{wf.empty() ? name : wf + " / " + name, check_state(c["status"].str(), c["conclusion"].str(), c["state"].str())};
        // (a check run's page: .../actions/runs/RUN/job/JOB)
        const std::string url(c["detailsUrl"].exists() ? c["detailsUrl"].str() : c["targetUrl"].str());
        if (const size_t at = url.find("/actions/runs/"); at != std::string::npos) k.run = std::atoll(url.c_str() + at + 14);
        out->checks.push_back(std::move(k));
    }
    for (const json::Value f : v["files"]) out->files.push_back({std::string(f["path"].str()), f["additions"].integer(), f["deletions"].integer()});
    for (const json::Value c : v["comments"]) out->conversation.push_back({std::string(c["author"]["login"].str()), std::string(c["createdAt"].str()), std::string(c["body"].str())});
    return true;
}

std::string checks_said(const std::vector<PrCheck>& checks) {
    size_t pass = 0, fail = 0, wait = 0;
    for (const PrCheck& c : checks) {
        switch (c.state) {
            case CheckState::kPassed: ++pass; break;
            case CheckState::kFailed: ++fail; break;
            case CheckState::kRunning:
            case CheckState::kWaiting: ++wait; break;
            case CheckState::kSkipped: break;  // (over, and nothing to say of it)
        }
    }
    std::string out;
    if (pass) out += " \xE2\x9C\x93" + std::to_string(pass);
    if (fail) out += " \xE2\x9C\x97" + std::to_string(fail);
    if (wait) out += " \xE2\x97\x8F" + std::to_string(wait);
    return out;
}

std::string json_pages(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    int depth = 0;
    bool quoted = false, any = false;  // (any: a value is in the array being made)
    bool fresh = false;                // (a page has begun, and nothing of it is written yet)
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            out += c;
            if (c == '\\' && i + 1 < text.size()) out += text[++i];
            else if (c == '"') quoted = false;
            continue;
        }
        const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (depth == 0) {
            if (space) continue;
            if (c != '[') return std::string(text);  // (not pages of arrays: as it is)
            if (out.empty()) out += '[';
            depth = 1, fresh = true;
            continue;
        }
        if (depth == 1 && c == ']') {
            depth = 0;
            continue;
        }
        if (fresh && space) continue;
        if (fresh) {
            if (any) out += ',';
            fresh = false, any = true;
        }
        if (c == '[' || c == '{') ++depth;
        else if (c == ']' || c == '}') --depth;
        else if (c == '"') quoted = true;
        out += c;
    }
    if (depth != 0 || quoted || out.empty()) return std::string(text);  // (cut short: not JSON, and read as such)
    return out + "]";
}

std::vector<PrComment> pr_comments_read(std::string_view text) {
    std::vector<PrComment> out;
    json::Doc doc;
    if (!doc.parse(json_pages(text))) return out;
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
            std::string(v["headSha"].str()), std::string(v["event"].str()), {}, std::string(v["url"].str())};
    for (const json::Value j : v["jobs"]) {
        CiJob job{j["databaseId"].integer(), std::string(j["name"].str()), std::string(j["status"].str()), std::string(j["conclusion"].str()), {}, ci_span_read(j["startedAt"].str(), j["completedAt"].str())};
        for (const json::Value s : j["steps"])
            job.steps.push_back({std::string(s["name"].str()), std::string(s["status"].str()), std::string(s["conclusion"].str()), ci_span_read(s["startedAt"].str(), s["completedAt"].str())});
        out->jobs.push_back(std::move(job));
    }
    return true;
}

std::vector<CiArtefact> ci_artefacts_read(std::string_view text) {
    std::vector<CiArtefact> out;
    json::Doc doc;
    if (!doc.parse(json_pages(text))) return out;
    for (const json::Value a : doc.root().is_array() ? doc.root() : doc.root()["artifacts"])
        out.push_back({a["id"].integer(), std::string(a["name"].str()), static_cast<u64>(a["size_in_bytes"].integer()), a["expired"].boolean()});
    return out;
}

CiSpan ci_span_read(std::string_view from, std::string_view to) {
    const auto read = [](std::string_view iso) -> i64 {
        i64 ns = 0;
        // (not yet: gh writes year 1, which is no time in nanoseconds; Gitea 1970)
        if (iso.size() < 4 || iso.substr(0, 4) < "1971" || log_time_read(iso, &ns) != kLogEpoch) return 0;
        return ns / 1'000'000'000;
    };
    return {read(from), read(to)};
}

bool ci_failed(std::string_view conclusion) { return conclusion == "failure" || conclusion == "timed_out" || conclusion == "startup_failure"; }

const char* ci_mark(std::string_view status, std::string_view conclusion) {
    if (status != "completed") return status == "in_progress" ? "\xE2\x97\x8F" : "\xE2\x97\x8B";
    if (conclusion == "success") return "\xE2\x9C\x93";
    return ci_failed(conclusion) ? "\xE2\x9C\x97" : "\xE2\x8A\x98";
}

std::string ci_time_text(i64 seconds) {
    const i64 h = seconds / 3600, m = seconds / 60 % 60;
    std::string out;
    if (h) out += std::to_string(h) + " h ";
    if (h || m) out += std::to_string(m) + " min ";
    return out + std::to_string(seconds % 60) + " s";
}

std::vector<CiJobLine> ci_job_lines(const std::vector<CiJob>& jobs, i64 now) {
    const auto took = [now](const std::string& status, const std::string& conclusion, const CiSpan& s) -> std::string {
        if (status == "in_progress" && s.from > 0) return "  " + ci_time_text(std::max<i64>(0, now - s.from)) + " so far";
        return status == "completed" && conclusion != "skipped" && s.known() ? "  " + ci_time_text(s.seconds()) : std::string();
    };
    std::vector<CiJobLine> out;
    for (const CiJob& j : jobs) {
        out.push_back({std::string(ci_mark(j.status, j.conclusion)) + " " + j.name + took(j.status, j.conclusion, j.span), j.id, j.name, ci_failed(j.conclusion), false});
        i64 rest = j.span.seconds();
        bool all = j.status == "completed" && !j.steps.empty();  // (every step's time is known)
        for (const CiStep& s : j.steps) {
            out.push_back({"    " + std::string(ci_mark(s.status, s.conclusion)) + " " + s.name + took(s.status, s.conclusion, s.span), j.id, j.name, ci_failed(s.conclusion), true});
            if (s.conclusion == "skipped") continue;
            all = all && s.span.known();
            rest -= s.span.seconds();
        }
        if (all && rest > 0) out.push_back({"      outside its steps  " + ci_time_text(rest), j.id, j.name, false, true});
    }
    return out;
}

std::string_view ci_line_time(std::string_view* line) {
    const std::string_view l = *line;
    if (l.size() < 20 || l[4] != '-' || l[7] != '-' || l[10] != 'T' || l[13] != ':') return {};
    const size_t sp = std::min(l.find(' '), l.size());
    if (sp > 40 || l[sp - 1] != 'Z') return {};
    *line = l.substr(std::min(sp + 1, l.size()));
    return l.substr(0, sp);
}

std::vector<CiLogLine> ci_plain_log_read(std::string_view log) {
    std::vector<CiLogLine> out;
    for (size_t at = 0; at < log.size();) {
        const size_t nl = std::min(log.find('\n', at), log.size());
        std::string_view l = log.substr(at, nl - at);
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        const std::string_view time = ci_line_time(&l);
        out.push_back({{}, std::string(l), std::string(time)});
    }
    return out;
}

void ci_log_steps(std::vector<CiLogLine>* log, const std::vector<CiStep>& steps) {
    std::string now;  // (the step of the line before)
    for (CiLogLine& l : *log) {
        if (!l.step.empty()) {
            now = l.step;
            continue;
        }
        if (const i64 at = ci_span_read(l.time, {}).from) {
            now.clear();
            for (const CiStep& s : steps)  // (the last of them that had started; a skipped one wrote nothing)
                if (s.conclusion != "skipped" && s.span.from > 0 && s.span.from <= at) now = !s.span.known() || at <= s.span.to ? s.name : std::string();
        }
        l.step = now;
    }
}

std::vector<LogEntry> ci_log_entries(const std::vector<CiLogLine>& log) {
    static constexpr std::pair<std::string_view, LogLevel> kMarks[] = {
        {"##[error]", kLogError}, {"##[warning]", kLogWarning}, {"##[notice]", kLogNotice}, {"##[debug]", kLogDebug}};
    std::vector<LogEntry> out;
    out.reserve(log.size());
    u8 level = kLogInfo;
    for (const CiLogLine& l : log) {
        LogEntry e;
        e.line = out.size() + 1;
        e.time = l.time;
        // ("05.1234567Z" to "05.123Z")
        if (const size_t dot = e.time.find('.'); dot != std::string::npos)
            if (const size_t end = e.time.find_first_not_of("0123456789", dot + 1); end != std::string::npos && end > dot + 4) e.time.erase(dot + 4, end - dot - 4);
        e.clock = log_time_read(l.time, &e.at);
        e.message = without_escapes(l.text);
        const auto mark = std::ranges::find_if(kMarks, [&](const auto& m) { return e.message.starts_with(m.first); });
        int said = -1;
        if (mark != std::end(kMarks)) said = mark->second, e.message.erase(0, mark->first.size());
        else said = log_line_level(e.message);
        const bool indented = !e.message.empty() && (e.message[0] == ' ' || e.message[0] == '\t');
        if (said >= 0) level = static_cast<u8>(said);
        else if (!indented) level = kLogInfo;
        e.level = level;
        if (!l.step.empty()) {
            LogField f;
            f.key = "step", f.value = l.step;
            e.fields.push_back(std::move(f));
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<CiLogLine> ci_log_read(std::string_view log) {
    std::vector<CiLogLine> out;
    for (size_t at = 0; at < log.size();) {
        const size_t nl = std::min(log.find('\n', at), log.size());
        std::string_view l = log.substr(at, nl - at);
        at = nl + 1;
        const size_t t1 = l.find('\t'), t2 = t1 == std::string_view::npos ? t1 : l.find('\t', t1 + 1);
        std::string_view step, time;
        if (t2 != std::string_view::npos) {
            step = l.substr(t1 + 1, t2 - t1 - 1);
            if (step == "UNKNOWN STEP") step = {};  // (gh names no step for some logs' lines)
            l = l.substr(t2 + 1);
            if (l.starts_with("\xEF\xBB\xBF")) l.remove_prefix(3);  // (GitHub puts one before a file's first line)
            time = ci_line_time(&l);
        }
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        out.push_back({std::string(step), std::string(l), std::string(time)});
    }
    return out;
}

bool path_name_ends(std::string_view text, size_t at) {
    return at >= text.size() || !(std::isalnum(static_cast<unsigned char>(text[at])) || std::string_view("._-").contains(text[at]));
}

std::string ci_path_map(std::string_view text, const std::string& root) {
    // (Each way a runner names its checkout's folder, and the next place in the
    // text that has it: looked for again only once it is passed, for a text may
    // be a whole report, with a path on every line.)
    struct Head {
        std::string_view text;
        size_t at = 0, len = 0;
    } heads[] = {{"/home/runner/work/"}, {"/Users/runner/work/"}, {"D:\\a\\"}, {"D:/a/"}};
    auto look = [&](Head& h, size_t from) {
        const char sep = h.text.back();
        for (h.at = text.find(h.text, from); h.at != std::string_view::npos; h.at = text.find(h.text, h.at + h.text.size())) {
            // (its repository's name, twice: R/R/)
            const size_t a = h.at + h.text.size(), n = text.substr(a, 256).find(sep);
            if (n == std::string_view::npos || n == 0) continue;
            // (The folder itself too, with nothing after it: a coverage report's <source>.)
            const std::string_view name = text.substr(a, n);
            const size_t end = a + 2 * n + 1;
            if (text.substr(a + n + 1, n) != name || !path_name_ends(text, end)) continue;
            h.len = end - h.at;
            return;
        }
    };
    for (Head& h : heads) look(h, 0);
    std::string out;
    out.reserve(text.size());
    for (size_t at = 0;;) {
        Head& h = *std::ranges::min_element(heads, {}, &Head::at);
        if (h.at == std::string_view::npos) {
            out += text.substr(at);
            break;
        }
        out += text.substr(at, h.at - at);
        out += root;
        at = h.at + h.len;
        if (at < text.size() && text[at] == h.text.back()) out += '/', ++at;
        for (Head& o : heads)
            if (o.at < at) look(o, at);
    }
    // (Windows's separators on what was mapped stay as the tools wrote them)
    return out;
}

std::string gitlab_path_map(std::string_view text, const std::string& project, const std::string& root) {
    if (project.empty() || root.empty()) return std::string(text);
    const std::string from = "/builds/" + project + "/";
    std::string out;
    out.reserve(text.size());
    size_t at = 0;
    for (size_t p; (p = text.find(from, at)) != std::string_view::npos; at = p + from.size()) {
        out += text.substr(at, p - at);
        out += root + "/";
    }
    return out += text.substr(at);
}

std::vector<IssueRow> issues_read(std::string_view text) {
    std::vector<IssueRow> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value i : doc.root()) {
        IssueRow r{i["number"].integer(), std::string(i["title"].str()), std::string(i["author"]["login"].str()), {}, i["comments"].size(), i["stateReason"].str() == "NOT_PLANNED"};
        for (const json::Value l : i["labels"]) r.labels += (r.labels.empty() ? "" : ", ") + std::string(l["name"].str());
        out.push_back(std::move(r));
    }
    return out;
}

i64 issue_number(std::string_view typed) {
    typed = str_trim(typed);
    if (typed.starts_with('#')) typed.remove_prefix(1);
    if (typed.empty() || typed.size() > 12 || typed.find_first_not_of("0123456789") != std::string_view::npos) return 0;
    return std::atoll(std::string(typed).c_str());
}

std::vector<GitLabMr> gitlab_mrs_read(std::string_view text) {
    std::vector<GitLabMr> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value m : doc.root())
        out.push_back({m["iid"].integer(), std::string(m["title"].str()), std::string(m["author"]["username"].str()), std::string(m["source_branch"].str()),
                       std::string(m["target_branch"].str()), std::string(m["web_url"].str()), m["draft"].boolean() || m["work_in_progress"].boolean(),
                       m["source_project_id"].integer() != m["target_project_id"].integer()});
    return out;
}

bool gitlab_not_signed_in(std::string_view said) {
    if (said.find("glab auth login") != std::string_view::npos) return true;
    for (size_t at = said.find("401"); at != std::string_view::npos; at = said.find("401", at + 3)) {
        const std::string_view before = said.substr(0, at), after = said.substr(at + 3);
        if (after.starts_with(" Unauthorized") || after.starts_with(" unauthorized")) return true;
        // ("(HTTP 401)", "status code 401", "GET https://…/user: 401 {message: …}")
        const bool ends = after.empty() || !(std::isalnum(static_cast<unsigned char>(after[0])) || after[0] == '/' || after[0] == '-');
        if (ends && (before.ends_with("HTTP ") || before.ends_with("status ") || before.ends_with("status code ") || before.ends_with("status: "))) return true;
        if (before.ends_with(": ") && after.starts_with(" {")) return true;
    }
    return false;
}

std::vector<GitLabPipelineRow> gitlab_pipelines_read(std::string_view text) {
    std::vector<GitLabPipelineRow> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value p : doc.root())
        out.push_back({p["id"].integer(), std::string(p["status"].str()), std::string(p["ref"].str()), std::string(p["source"].str()), std::string(p["created_at"].str()), std::string(p["web_url"].str())});
    return out;
}

std::string gitlab_branch_said(i64 mr, std::string_view status) {
    const char* mark = status == "success"                                                          ? "\xE2\x9C\x93"
                       : status == "failed"                                                         ? "\xE2\x9C\x97"
                       : status == "canceled" || status == "canceling" || status == "skipped"       ? "\xE2\x8A\x98"
                       : status == "manual" || status == "scheduled"                                ? "\xE2\x97\x8B"
                                                                                                    : "\xE2\x97\x8F";
    if (status.empty()) return mr ? "!" + std::to_string(mr) : std::string();
    return (mr ? "!" + std::to_string(mr) : std::string("CI")) + " " + mark;
}

bool gitlab_jobs_read(std::string_view text, std::vector<GitLabJob>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(json_pages(text)) || !doc.root().is_array()) return false;
    for (const json::Value j : doc.root())
        out->insert(out->begin(), {j["id"].integer(), std::string(j["name"].str()), std::string(j["stage"].str()), std::string(j["status"].str()),
                                   j["duration"].number(), j["allow_failure"].boolean()});
    return true;
}

bool gitlab_notes_read(std::string_view text, std::vector<GitLabNote>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(json_pages(text)) || !doc.root().is_array()) return false;
    for (const json::Value d : doc.root()) {
        bool first = true;
        for (const json::Value n : d["notes"]) {
            if (n["system"].boolean()) continue;
            const json::Value pos = n["position"];
            const i64 line = pos["new_line"].integer();
            out->push_back({std::string(n["author"]["username"].str()), std::string(n["body"].str()),
                            std::string(pos["new_path"].str().empty() ? pos["old_path"].str() : pos["new_path"].str()), line ? line : pos["old_line"].integer(), first});
            first = false;
        }
    }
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

namespace {

// The end of the section marker at `at` of a job's log (its carriage
// return): npos where there is none, only words that look like one. The
// runner writes section_start:TIME:NAME[OPTIONS] and a carriage return, which
// a line's own end is not.
size_t marker_end(std::string_view raw, size_t at) {
    size_t i = at;
    if (raw.substr(i).starts_with("section_start:")) i += 14;
    else if (raw.substr(i).starts_with("section_end:")) i += 12;
    else return std::string_view::npos;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const size_t time = i;
    while (i < raw.size() && digit(raw[i])) ++i;
    if (i == time || i >= raw.size() || raw[i] != ':') return std::string_view::npos;
    const size_t name = ++i;
    while (i < raw.size() && (digit(raw[i]) || (raw[i] >= 'a' && raw[i] <= 'z') || (raw[i] >= 'A' && raw[i] <= 'Z') || raw[i] == '_' || raw[i] == '-' || raw[i] == '.')) ++i;
    if (i == name) return std::string_view::npos;
    if (i < raw.size() && raw[i] == '[') {
        i = raw.find_first_of("]\r\n", i);
        if (i == std::string_view::npos || raw[i] != ']') return std::string_view::npos;
        ++i;
    }
    if (i >= raw.size() || raw[i] != '\r' || (i + 1 < raw.size() && raw[i + 1] == '\n')) return std::string_view::npos;
    return i;
}

}  // namespace

std::string gitlab_log_tidy(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == 's') {
            if (const size_t end = marker_end(raw, i); end != std::string_view::npos) {
                i = end;
                continue;
            }
        }
        if (c == '\x1b') {
            i = escape_end(raw, i) - 1;
            continue;
        }
        if (c == '\r') continue;
        out += c;
    }
    return out;
}

}  // namespace blit
