// CI runs, through GitHub's own command, gh (as pull requests are,
// apppr.cpp): "Show the CI runs" lists the repository's latest; one chosen
// opens a tab of its jobs and their steps; Enter on a job (or a step of
// it) opens its log in a tab of its own, read as a build's output is
// (BuildScan), its paths on the runner (/home/runner/work/REPO/REPO/...)
// taken as the repository's here, so that a compiler's error on CI is a
// row of the Problems tab that F8 goes to in the file here. A run can be
// run again (its failed jobs) or cancelled, each asked first.
#include <SDL3/SDL.h>

#include <algorithm>
#include <ctime>
#include <memory>

#include "app.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "json.hpp"

namespace blit {

struct CiTab {
    i64 run = 0;
    std::string title;  // "tests #128"
    struct Row {
        i64 job = 0;      // the job a line is of (0: none)
        bool failed = false;
        std::string name;
    };
    std::vector<Row> rows;  // by line
};

namespace {

std::string first_line(std::string_view s) {
    std::string out(s.substr(0, s.find('\n')));
    std::erase(out, '\r');
    return out;
}

std::string gh_failed(int code, const std::string& out, const std::string& err) {
    return code < 0 ? first_line(err) : "gh: " + first_line(err.empty() ? out : err);
}

// A run's or a step's state, as a mark: ✓ passed, ✗ failed, ⊘ cancelled or
// skipped, ● running, ○ waiting.
std::string mark(std::string_view status, std::string_view conclusion) {
    if (status != "completed") return status == "in_progress" ? "\xE2\x97\x8F" : "\xE2\x97\x8B";
    if (conclusion == "success") return "\xE2\x9C\x93";
    if (conclusion == "failure" || conclusion == "timed_out" || conclusion == "startup_failure") return "\xE2\x9C\x97";
    return "\xE2\x8A\x98";
}

// How long ago an ISO time was ("3 min", "2 h", "5 d").
std::string ago(std::string_view iso) {
    std::tm t{};
    if (std::sscanf(std::string(iso).c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return {};
    t.tm_year -= 1900, t.tm_mon -= 1;
    const i64 s = static_cast<i64>(std::time(nullptr) - ::timegm(&t));
    if (s < 60) return "now";
    if (s < 3600) return std::to_string(s / 60) + " min ago";
    if (s < 86400) return std::to_string(s / 3600) + " h ago";
    return std::to_string(s / 86400) + " d ago";
}

}  // namespace

// A log's line as the runner wrote it, with its paths as the repository's
// here: the checkout's folder on a runner (/home/runner/work/R/R/,
// /Users/runner/work/R/R/, D:\a\R\R\, D:/a/R/R/) is `root`.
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

// "Show the CI runs": the latest, the newest first.
void App::ci_runs() {
    pr_run({"run", "list", "--limit", "30", "--json", "databaseId,number,status,conclusion,workflowName,displayTitle,headBranch,event,createdAt"},
           [this](int code, const std::string& out, const std::string& err) {
               if (code != 0) return notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
               json::Doc doc;
               std::vector<std::string> rows;
               std::vector<std::pair<i64, std::string>> runs;
               if (doc.parse(out))
                   for (const json::Value r : doc.root()) {
                       const std::string title = std::string(r["workflowName"].str()) + " #" + std::to_string(r["number"].integer());
                       runs.push_back({r["databaseId"].integer(), title});
                       std::string when = ago(r["createdAt"].str());
                       rows.push_back(mark(r["status"].str(), r["conclusion"].str()) + " " + title + "  " + std::string(r["displayTitle"].str()) + "  \xC2\xB7 " +
                                      std::string(r["headBranch"].str()) + ", " + std::string(r["event"].str()) + (when.empty() ? "" : ", " + when));
                   }
               if (runs.empty()) return notify("No CI runs");
               find_choose_item("CI runs", std::move(rows), [this, runs](int k) {
                   if (k >= 0 && static_cast<size_t>(k) < runs.size()) ci_run(runs[static_cast<size_t>(k)].first, runs[static_cast<size_t>(k)].second);
               });
           });
}

// A run's tab: its jobs and their steps, each marked; asked again each
// time it is opened.
void App::ci_run(i64 run, const std::string& title) {
    pr_run({"run", "view", std::to_string(run), "--json", "jobs,displayTitle,status,conclusion,headBranch,headSha,event"},
           [this, run, title](int code, const std::string& out, const std::string& err) {
               if (code != 0) return notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
               json::Doc doc;
               if (!doc.parse(out)) return notify("gh's answer could not be read", 1);
               const json::Value v = doc.root();
               auto tab = std::make_shared<CiTab>();
               tab->run = run, tab->title = title;
               std::string text;
               std::vector<u32> off;
               std::vector<u8> style;
               auto put = [&](const std::string& line, u8 st, CiTab::Row row) {
                   off.push_back(static_cast<u32>(text.size()));
                   style.push_back(st);
                   text += line + "\n";
                   tab->rows.push_back(std::move(row));
               };
               put(mark(v["status"].str(), v["conclusion"].str()) + " " + title + "  " + std::string(v["displayTitle"].str()), 3, {});
               put(std::string(v["headBranch"].str()) + ", " + std::string(v["event"].str()) + ", " + std::string(v["headSha"].str()).substr(0, 10), 4, {});
               put("", 0, {});
               for (const json::Value j : v["jobs"]) {
                   const i64 job = j["databaseId"].integer();
                   const bool failed = j["conclusion"].str() == "failure";
                   const std::string name(j["name"].str());
                   put(mark(j["status"].str(), j["conclusion"].str()) + " " + name, failed ? 3 : 0, {job, failed, name});
                   for (const json::Value s : j["steps"]) {
                       const bool sf = s["conclusion"].str() == "failure";
                       put("    " + mark(s["status"].str(), s["conclusion"].str()) + " " + std::string(s["name"].str()), sf ? 3 : 4, {job, sf, name});
                   }
               }
               u64& id = ci_tabs_[run];
               Doc* d = debug_tab(id, ("CI: " + title).c_str());
               d->ci = tab;
               // (the cursor on the first failed job, else the first job)
               i64 at = -1;
               for (size_t r = 0; r < tab->rows.size() && at < 0; ++r)
                   if (tab->rows[r].failed) at = static_cast<i64>(r);
               for (size_t r = 0; r < tab->rows.size() && at < 0; ++r)
                   if (tab->rows[r].job) at = static_cast<i64>(r);
               debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), at < 0 ? 0 : at, 0);
           });
}

// Enter in a run's tab: the log of the job on that line.
bool App::ci_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->ci || (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const CiTab& t = *d->ci;
    if (line < t.rows.size() && t.rows[line].job) ci_log(t.run, t.rows[line].job, t.title + " " + t.rows[line].name);
    term_drop_text_ = true;
    return true;
}

// A job's log, in a tab of its own: gh's lines ("JOB\tSTEP\tTIME text") as
// the text, a step's name before its lines, the runner's paths as here;
// read as a build's output is, its problems in the Problems tab.
void App::ci_log(i64 run, i64 job, const std::string& title) {
    notify("Reading the log of " + title + "\xE2\x80\xA6");
    pr_run({"run", "view", std::to_string(run), "--job", std::to_string(job), "--log"}, [this, title](int code, const std::string& out, const std::string& err) {
        unnotify("Reading the log of " + title + "\xE2\x80\xA6");
        if (code != 0) return notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        const std::string root = git_root();
        std::string text, step;
        std::vector<u32> off;
        std::vector<u8> style;
        BuildScan scan(root, [](const std::string& p) { return fs_kind(p) == 1; });
        i64 first_problem = -1;
        u64 lines = 0;
        for (size_t at = 0; at < out.size();) {
            size_t nl = out.find('\n', at);
            if (nl == std::string::npos) nl = out.size();
            std::string_view l(out.data() + at, nl - at);
            at = nl + 1;
            // (JOB \t STEP \t TIME TEXT)
            const size_t t1 = l.find('\t'), t2 = t1 == std::string_view::npos ? t1 : l.find('\t', t1 + 1);
            std::string_view s = t1 == std::string_view::npos || t2 == std::string_view::npos ? std::string_view() : l.substr(t1 + 1, t2 - t1 - 1);
            if (t2 != std::string_view::npos) {
                l = l.substr(t2 + 1);
                if (l.size() > 28 && l[4] == '-' && l[10] == 'T') l = l.substr(std::min(l.find(' ') + 1, l.size()));  // (the time)
            }
            if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
            if (!s.empty() && s != step && s != "UNKNOWN STEP") {  // (gh names no step for some logs' lines)
                step = std::string(s);
                off.push_back(static_cast<u32>(text.size()));
                style.push_back(3);
                text += (text.empty() ? "" : "\n") + std::string("\xE2\x96\xB8 ") + step + "\n";
                lines += text.size() > step.size() + 4 ? 2 : 1;
                off.push_back(static_cast<u32>(text.size()));
                style.push_back(0);
            }
            const std::string mapped = ci_path_map(l, root);
            const size_t had = scan.found().size();
            scan.feed(mapped + "\n");
            if (first_problem < 0 && scan.found().size() > had) first_problem = static_cast<i64>(lines);
            // (escape sequences out of what is shown: colours GitHub's page would draw)
            std::string shown;
            for (size_t i = 0; i < mapped.size(); ++i) {
                if (mapped[i] == '\x1b') {
                    if (i + 1 < mapped.size() && mapped[i + 1] == '[') {
                        i += 2;
                        while (i < mapped.size() && !(mapped[i] >= '@' && mapped[i] <= '~')) ++i;
                    }
                    continue;
                }
                shown += mapped[i];
            }
            text += shown + "\n";
            ++lines;
        }
        scan.finish();
        u64& id = ci_logs_[title];
        Doc* d = debug_tab(id, ("CI log: " + title).c_str());
        debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), first_problem, 0);
        std::vector<BuildProblem> found = std::move(scan.found());
        const size_t n = found.size();
        build_forget(d->id);
        build_crashes(d->id, "CI: " + title, std::move(found));
        notify(n ? std::to_string(n) + (n == 1 ? " problem" : " problems") + " in the log of " + title : "The log of " + title + ": no problems found in it");
    });
}

// Run again (its failed jobs) or cancelled: the run whose tab is in front, asked first.
void App::ci_rerun(bool cancel) {
    Doc* d = pane_->doc;
    if (!d || !d->ci) return notify("No CI run's tab in front", 1);
    const i64 run = d->ci->run;
    const std::string title = d->ci->title;
    const std::string q = cancel ? "Cancel " + title + "?" : "Run the failed jobs of " + title + " again?";
    if (!confirm(q, cancel ? "Cancel It" : "Run Again")) return;
    std::vector<std::string> args = cancel ? std::vector<std::string>{"run", "cancel", std::to_string(run)} : std::vector<std::string>{"run", "rerun", std::to_string(run), "--failed"};
    pr_run(std::move(args), [this, title, cancel](int code, const std::string& out, const std::string& err) {
        if (code != 0) return notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        notify(cancel ? title + " cancelled" : "The failed jobs of " + title + " run again");
    });
}

}  // namespace blit
