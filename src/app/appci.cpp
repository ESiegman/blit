// CI runs, through GitHub's own command, gh (as pull requests are,
// apppr.cpp): "CI: Show the runs" lists the repository's latest; one chosen
// opens a tab of its jobs and their steps; Enter on a job (or a step of
// it) opens its log in a tab of its own, read as a build's output is
// (BuildScan), its paths on the runner (/home/runner/work/REPO/REPO/...)
// taken as the repository's here, so that a compiler's error on CI is a
// row of the Problems tab that F8 goes to in the file here. A run can be
// run again (its failed jobs) or cancelled, each asked first. Its
// artefacts are listed under its jobs: Enter on one downloads it (asked
// first) into the cache, a folder, and what blit reads in it is read: SARIF
// into the Problems tab, JUnit reports into the Tests tab, lcov as
// coverage; its tab lists its files, which Enter opens.
#include <SDL3/SDL.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <memory>

#include "appci.hpp"
#include "buildread.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "json.hpp"
#include "tests.hpp"

namespace blit {

struct CiTab {
    i64 run = 0;
    std::string title;  // "tests #128"
    struct Row {
        i64 job = 0;      // the job a line is of (0: none)
        bool failed = false;
        std::string name;
        std::string artefact;  // (an artefact's line: its name)
        u64 size = 0;
        bool expired = false;
        std::string file;      // (an artefact's tab: a file's line, its path here)
    };
    std::vector<Row> rows;  // by line
};

namespace {

std::string first_line(std::string_view s) {
    std::string out(s.substr(0, s.find('\n')));
    std::erase(out, '\r');
    return out;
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

CiTab::Row job_row(i64 job, bool failed, const std::string& name) {
    CiTab::Row r;
    r.job = job, r.failed = failed, r.name = name;
    return r;
}

std::string bytes_said(u64 n) {
    char b[32];
    if (n < 1024) std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(n));
    else if (n < (1u << 20)) std::snprintf(b, sizeof b, "%.0f KB", static_cast<double>(n) / 1024);
    else if (n < (1u << 30)) std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(n) / (1 << 20));
    else std::snprintf(b, sizeof b, "%.1f GB", static_cast<double>(n) / (1 << 30));
    return b;
}

// Where a run's artefact is downloaded to.
std::string artefact_dir(i64 run, const std::string& name) {
    std::string safe = name;
    for (char& c : safe)
        if (c == '/' || c == '\\' || c == ':') c = '_';
    return cache_dir() + "/ci/" + std::to_string(run) + "/" + safe;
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

// "CI: Show the runs": the latest, the newest first.
void CiFeature::runs() {
    if (forge_.gitlab_origin()) return forge_.gitlab_pipelines();  // (GitLab's: through glab, appgitlab.cpp)
    if (const std::string f = forge_.git_forge(); !f.empty() && f != "github")  // (Gitea's, Bitbucket's, sourcehut's: neither gh nor glab)
        return status_.notify("CI runs in blit are GitHub's (through gh) and GitLab's (through glab): origin is on a " + f + " server", 1);
    forge_.pr_run({"run", "list", "--limit", "30", "--json", "databaseId,number,status,conclusion,workflowName,displayTitle,headBranch,event,createdAt"},
           [this](int code, const std::string& out, const std::string& err) {
               if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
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
               if (runs.empty()) return status_.notify("No CI runs");
               status_.choose("CI runs", std::move(rows), [this, runs](int k) {
                   if (k >= 0 && static_cast<size_t>(k) < runs.size()) show_run(runs[static_cast<size_t>(k)].first, runs[static_cast<size_t>(k)].second);
               });
           });
}

// A run's tab: its jobs and their steps, each marked; asked again each
// time it is opened.
void CiFeature::show_run(i64 run, const std::string& title) {
    forge_.pr_run({"run", "view", std::to_string(run), "--json", "jobs,displayTitle,status,conclusion,headBranch,headSha,event"},
           [this, run, title](int code, const std::string& out, const std::string& err) {
               if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
               json::Doc doc;
               if (!doc.parse(out)) return status_.notify("gh's answer could not be read", 1);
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
                   put(mark(j["status"].str(), j["conclusion"].str()) + " " + name, failed ? 3 : 0, job_row(job, failed, name));
                   for (const json::Value s : j["steps"]) {
                       const bool sf = s["conclusion"].str() == "failure";
                       put("    " + mark(s["status"].str(), s["conclusion"].str()) + " " + std::string(s["name"].str()), sf ? 3 : 4, job_row(job, sf, name));
                   }
               }
               // Then its artefacts, under its jobs (none, if gh cannot say).
               forge_.pr_run({"api", "repos/{owner}/{repo}/actions/runs/" + std::to_string(run) + "/artifacts"},
                      [this, run, title, tab, text = std::move(text), off = std::move(off), style = std::move(style)](int code2, const std::string& out2, const std::string&) mutable {
                          json::Doc arts;
                          if (code2 == 0 && arts.parse(out2) && arts.root()["artifacts"].size() > 0) {
                              auto put2 = [&](const std::string& line, u8 st, CiTab::Row row) {
                                  off.push_back(static_cast<u32>(text.size()));
                                  style.push_back(st);
                                  text += line + "\n";
                                  tab->rows.push_back(std::move(row));
                              };
                              put2("", 0, {});
                              put2("Artefacts", 3, {});
                              for (const json::Value a : arts.root()["artifacts"]) {
                                  CiTab::Row row;
                                  row.artefact = std::string(a["name"].str());
                                  row.size = static_cast<u64>(a["size_in_bytes"].integer());
                                  row.expired = a["expired"].boolean();
                                  put2("    \xF0\x9F\x93\xA6 " + row.artefact + "  " + bytes_said(row.size) + (row.expired ? "  (expired)" : ""), row.expired ? 4 : 0, row);
                              }
                          }
                          u64& id = tabs_[run];
                          Doc* d = panels_.view_open(&id, ("CI: " + title).c_str());
                          d->ci = tab;
                          // (the cursor on the first failed job, else the first job)
                          i64 at = -1;
                          for (size_t r = 0; r < tab->rows.size() && at < 0; ++r)
                              if (tab->rows[r].failed) at = static_cast<i64>(r);
                          for (size_t r = 0; r < tab->rows.size() && at < 0; ++r)
                              if (tab->rows[r].job) at = static_cast<i64>(r);
                          panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), at < 0 ? 0 : at, 0);
                      });
           });
}

// Enter in a run's tab: the log of the job on that line.
bool CiFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->ci || (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const CiTab& t = *d->ci;
    if (line < t.rows.size()) {
        const CiTab::Row& r = t.rows[line];
        if (r.job) log(t.run, r.job, t.title + " " + r.name);
        else if (!r.artefact.empty()) artefact(t.run, t.title, r.artefact, r.size, r.expired);
        else if (!r.file.empty()) docs_.open_file(r.file.c_str());
    }
    panels_.key_taken();
    return true;
}

// Enter on an artefact: downloaded into the cache (asked first; once there,
// not again), then read.
void CiFeature::artefact(i64 run, const std::string& title, const std::string& name, u64 size, bool expired) {
    if (expired) return status_.notify("The artefact " + name + " has expired on GitHub", 1);
    const std::string dir = artefact_dir(run, name);
    std::error_code ec;
    if (std::filesystem::is_directory(dir, ec) && !std::filesystem::is_empty(dir, ec)) return artefact_read(run, title, name, dir);
    if (!status_.confirm("Download the artefact " + name + " (" + bytes_said(size) + ") of " + title + " from GitHub?", "Download")) return;
    std::filesystem::remove_all(dir, ec);
    status_.notify("Downloading " + name + "\xE2\x80\xA6");
    // (gh takes the zip apart: what comes is the folder)
    forge_.pr_run({"run", "download", std::to_string(run), "-n", name, "-D", dir}, [this, run, title, name, dir](int code, const std::string& out, const std::string& err) {
        status_.unnotify("Downloading " + name + "\xE2\x80\xA6");
        if (code != 0) {
            std::error_code e;
            std::filesystem::remove_all(dir, e);  // (not half of it, taken for all of it next time)
            return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        }
        artefact_read(run, title, name, dir);
    });
}

// An artefact's folder: what blit reads in it, read (SARIF and other
// problem reports into the Problems tab, JUnit into the Tests tab, lcov as
// coverage), the runner's paths in them taken as the repository's here; and
// a tab of what it holds, each file a line Enter opens.
void CiFeature::artefact_read(i64 run, const std::string& title, const std::string& name, const std::string& dir) {
    const std::string root = workspace_.git_root();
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
    std::vector<std::string> files;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::recursive_directory_iterator() && files.size() < 5000; it.increment(ec))
        if (it->is_regular_file(ec)) files.push_back(it->path().string());
    std::ranges::sort(files);
    std::vector<BuildProblem> problems;
    std::vector<TestOutcome> outcomes;
    std::vector<std::pair<std::string, FileCoverage>> coverage;
    std::vector<std::string> said;  // (what each file was read as, by line)
    auto lower_end = [](const std::string& p, std::string_view end) {
        if (p.size() < end.size()) return false;
        for (size_t i = 0; i < end.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(p[p.size() - end.size() + i])) != end[i]) return false;
        return true;
    };
    for (const std::string& f : files) {
        std::string as;
        const std::string base = f.substr(f.find_last_of('/') + 1);
        const bool sarif = lower_end(f, ".sarif") || lower_end(f, ".sarif.json");
        const bool xml = lower_end(f, ".xml");
        const bool lcov = lower_end(f, ".info") || lower_end(f, ".lcov") || base.starts_with("lcov");
        std::string body;
        if ((sarif || xml || lcov) && fs_read(f, &body, 256u << 20)) {
            if (sarif) {
                std::string kind;
                std::vector<BuildProblem> found;
                if (read_problems(ci_path_map(body, root), root + "/" + base, [](const std::string& p) { return fs_kind(p) == 1; }, &found, &kind)) {
                    as = std::to_string(found.size()) + (found.size() == 1 ? " problem" : " problems");
                    for (BuildProblem& p : found) problems.push_back(std::move(p));
                }
            } else if (xml && (body.find("<testsuite") != std::string::npos || body.find("<testcase") != std::string::npos)) {
                std::vector<TestOutcome> got = parse_junit(body);
                const size_t bad = static_cast<size_t>(std::ranges::count(got, TestCase::kFailed, &TestOutcome::result));
                as = std::to_string(got.size()) + (got.size() == 1 ? " test" : " tests") + (bad ? ", " + std::to_string(bad) + " failed" : std::string());
                for (TestOutcome& o : got) outcomes.push_back(std::move(o));
            } else if (lcov && body.find("SF:") != std::string::npos) {
                std::vector<std::pair<std::string, FileCoverage>> got = parse_lcov(ci_path_map(body, root), root);
                as = "coverage of " + std::to_string(got.size()) + (got.size() == 1 ? " file" : " files");
                for (auto& c : got) coverage.push_back(std::move(c));
            }
        }
        said.push_back(std::move(as));
    }
    put("\xF0\x9F\x93\xA6 " + name + "  from " + title, 3, {});
    put(dir, 4, {});
    std::vector<std::string> told;
    if (!problems.empty()) told.push_back(std::to_string(problems.size()) + (problems.size() == 1 ? " problem in the Problems tab" : " problems in the Problems tab"));
    const size_t failed = static_cast<size_t>(std::ranges::count(outcomes, TestCase::kFailed, &TestOutcome::result));
    if (!outcomes.empty()) {
        const u32 known = tests_.test_take_outcomes(outcomes);
        told.push_back(std::to_string(outcomes.size()) + " tests (" + (failed ? std::to_string(failed) + " failed" : std::string("all passed")) + ")" +
                       (known ? ", " + std::to_string(known) + " of them marked in the Tests tab" : std::string()));
    }
    if (!coverage.empty()) {
        const size_t n = tests_.test_take_coverage(std::move(coverage), root);
        told.push_back("coverage of " + std::to_string(n) + (n == 1 ? " file of the project" : " files of the project"));
    }
    std::string summary;
    for (const std::string& s : told) summary += (summary.empty() ? "" : "; ") + s;
    put(summary.empty() ? "Nothing in it that blit reads (SARIF, JUnit, lcov)" : summary, 0, {});
    if (failed) {
        put("", 0, {});
        for (const TestOutcome& o : outcomes)
            if (o.result == TestCase::kFailed) put("\xE2\x9C\x97 " + (o.classname.empty() ? o.name : o.classname + "." + o.name) + (o.message.empty() ? "" : ": " + first_line(o.message)), 3, {});
    }
    put("", 0, {});
    i64 first = -1;
    for (size_t i = 0; i < files.size(); ++i) {
        CiTab::Row row;
        row.file = files[i];
        if (first < 0) first = static_cast<i64>(tab->rows.size());
        put("    " + files[i].substr(dir.size() + 1) + (said[i].empty() ? "" : "  \xC2\xB7 " + said[i]), said[i].empty() ? 0 : 4, row);
    }
    if (files.empty()) put("    (empty)", 4, {});
    u64& id = logs_["artefact " + std::to_string(run) + " " + name];
    Doc* d = panels_.view_open(&id, ("CI artefact: " + name).c_str());
    d->ci = tab;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), first < 0 ? 0 : first, 0);
    build_.forget_problems(d->id);
    if (!problems.empty()) build_.build_crashes(d->id, "CI: " + name, std::move(problems));
    status_.notify(name + ": " + (summary.empty() ? std::to_string(files.size()) + " files, none that blit reads" : summary));
}

// A job's log, in a tab of its own: gh's lines ("JOB\tSTEP\tTIME text") as
// the text, a step's name before its lines, the runner's paths as here;
// read as a build's output is, its problems in the Problems tab.
void CiFeature::log(i64 run, i64 job, const std::string& title) {
    status_.notify("Reading the log of " + title + "\xE2\x80\xA6");
    forge_.pr_run({"run", "view", std::to_string(run), "--job", std::to_string(job), "--log"}, [this, title](int code, const std::string& out, const std::string& err) {
        status_.unnotify("Reading the log of " + title + "\xE2\x80\xA6");
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        const std::string root = workspace_.git_root();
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
        u64& id = logs_[title];
        Doc* d = panels_.view_open(&id, ("CI log: " + title).c_str());
        panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), first_problem, 0);
        std::vector<BuildProblem> found = std::move(scan.found());
        const size_t n = found.size();
        build_.forget_problems(d->id);
        build_.build_crashes(d->id, "CI: " + title, std::move(found));
        status_.notify(n ? std::to_string(n) + (n == 1 ? " problem" : " problems") + " in the log of " + title : "The log of " + title + ": no problems found in it");
    });
}

// Run again (its failed jobs) or cancelled: the run whose tab is in front, asked first.
void CiFeature::rerun(bool cancel) {
    Doc* d = docs_.front_doc();
    if (!d || !d->ci) return status_.notify("No CI run's tab in front", 1);
    const i64 run = d->ci->run;
    const std::string title = d->ci->title;
    const std::string q = cancel ? "Cancel " + title + "?" : "Run the failed jobs of " + title + " again?";
    if (!status_.confirm(q, cancel ? "Cancel it" : "Run again")) return;
    std::vector<std::string> args = cancel ? std::vector<std::string>{"run", "cancel", std::to_string(run)} : std::vector<std::string>{"run", "rerun", std::to_string(run), "--failed"};
    forge_.pr_run(std::move(args), [this, title, cancel](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        status_.notify(cancel ? title + " cancelled" : "The failed jobs of " + title + " run again");
    });
}

}  // namespace blit
