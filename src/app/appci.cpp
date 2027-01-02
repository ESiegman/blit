// CI runs, asked of the server origin is on (as pull requests are,
// apppr.cpp; forgeserver.hpp): "CI: Show the runs" lists the latest of the
// branch checked out (with a key each, every branch's and the failed ones);
// one chosen opens a tab of its jobs and their steps, with how long each
// took; Enter on a job (or a step of it) opens its log in the log view
// (applog.cpp: step, time and level), read as a build's output is
// (BuildScan), its paths on the runner (/home/runner/work/REPO/REPO/...)
// taken as the repository's here, so that a compiler's error on CI is a
// row of the Problems tab that F8 goes to in the file here. A run can be
// run again (its failed jobs) or cancelled, each asked first. Its
// artefacts are listed under its jobs: Enter on one downloads it (asked
// first) into the cache, a folder, and what blit reads in it is read: SARIF
// into the Problems tab, JUnit reports into the Tests tab, coverage
// files as coverage; its tab lists its files, which Enter opens.
#include <SDL3/SDL.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "amount.hpp"
#include "appci.hpp"
#include "buildread.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "forgeread.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "keymods.hpp"
#include "logread.hpp"
#include "tests.hpp"

namespace blit {

struct CiTab {
    i64 run = 0;
    std::string title;  // "tests #128"
    std::string url;    // its page
    struct Row {
        i64 job = 0;      // the job a line is of (0: none)
        bool failed = false;
        std::string name;
        std::string artefact;  // (an artefact's line: its name)
        i64 artefact_id = 0;
        u64 size = 0;
        bool expired = false;
        bool page = false;     // (the line of the run's own page)
        std::string file;      // (an artefact's tab: a file's line, its path here)
    };
    std::vector<Row> rows;  // by line
};

ForgeServer& CiFeature::server() { return forge_.forge_server(); }

// What went wrong, said: whether anything did.
bool CiFeature::failed(const ForgeFault& f) {
    if (!f.ok()) status_.notify(f.why, f.level);
    return !f.ok();
}

namespace {

std::string first_line(std::string_view s) {
    std::string out(s.substr(0, s.find('\n')));
    std::erase(out, '\r');
    return out;
}


// How long ago an ISO time was.
std::string ago(std::string_view iso) {
    std::tm t{};
    if (std::sscanf(std::string(iso).c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return {};
    t.tm_year -= 1900, t.tm_mon -= 1;
    const i64 s = static_cast<i64>(std::time(nullptr) - ::timegm(&t));
    return ago_text(s);
}

CiTab::Row job_row(i64 job, bool failed, const std::string& name) {
    CiTab::Row r;
    r.job = job, r.failed = failed, r.name = name;
    return r;
}

// Where a run's artefact is downloaded to.
std::string artefact_dir(const std::string& server, i64 run, const std::string& name) {
    const auto safe = [](std::string s) {
        for (char& c : s)
            if (c == '/' || c == '\\' || c == ':') c = '_';
        return s == "." || s == ".." ? "_" : s;
    };
    return cache_dir() + "/ci/" + (server == "GitHub" ? std::string() : safe(server) + "/") + std::to_string(run) + "/" + safe(name);  // (each server counts its runs from 1)
}

}  // namespace

// "CI: Show the runs": the latest of the branch checked out, the newest
// first; Option+A, of every branch; Option+F, only those that failed (each
// again: back).
void CiFeature::runs() {
    if (forge_.gitlab_origin()) return forge_.gitlab_pipelines();  // (GitLab's: through glab, appgitlab.cpp)
    if (!forge_.forge_served("CI runs")) return;
    const GitStatus* st = repo_.git_status_known();
    const std::string branch = st ? st->branch : std::string();
    runs_ask({.branch = branch}, branch, false);
}

// Those wanted, asked of the server, then listed. `branch`: the one checked
// out ("": none); `again`: the list is open, and waits for them.
void CiFeature::runs_ask(const CiRunsWanted& want, const std::string& branch, bool again) {
    const u64 nth = ++asked_;
    server().ci_runs(want, [this, want, branch, again, nth](const ForgeFault& f, const std::vector<CiRun>& latest) {
        if (nth != asked_) return;  // (others were asked for since)
        std::string typed;
        if (again) {
            if (!input_.find_waiting(runs_title(want))) return;  // (the list was closed meanwhile)
            typed = input_.find_typed_text();
            input_.find_close(false);
        }
        if (failed(f)) return;
        runs_list(want, branch, latest, "No " + std::string(want.failed ? "failed " : "") + "CI runs" + (want.branch.empty() ? "" : " of " + want.branch), typed);
    });
}

std::string CiFeature::runs_title(const CiRunsWanted& want) { return std::string(want.failed ? "Failed CI runs" : "CI runs") + " of " + (want.branch.empty() ? "all branches" : want.branch); }

// The list itself; `none`: what it says with no runs.
void CiFeature::runs_list(const CiRunsWanted& want, const std::string& branch, const std::vector<CiRun>& latest, const std::string& none, const std::string& typed) {
    std::vector<std::string> rows;
    std::vector<std::pair<i64, std::string>> runs;
    for (const CiRun& r : latest) {
        const std::string title = r.workflow + " #" + std::to_string(r.number);
        runs.push_back({r.id, title});
        const std::string when = ago(r.created);
        rows.push_back(std::string(ci_mark(r.status, r.conclusion)) + " " + title + "  " + r.title + "  \xC2\xB7 " + r.branch + ", " + r.event + (when.empty() ? "" : ", " + when));
    }
    status_.choose(runs_title(want), std::move(rows), [this, runs](int k) {
        if (k >= 0 && static_cast<size_t>(k) < runs.size()) show_run(runs[static_cast<size_t>(k)].first, runs[static_cast<size_t>(k)].second);
    }, typed);
    if (runs.empty()) input_.find_wait(none);
    const std::string alt = kPrimaryMod == SDL_KMOD_GUI ? "Option+" : "Alt+";
    std::string keys;
    if (!branch.empty()) keys = alt + "A: " + (want.branch.empty() ? "only " + branch : "all branches") + ", ";
    status_.find_ask_footer(keys + alt + "F: " + (want.failed ? "passed ones too" : "only failed"));
    input_.find_on_alt([this, want, branch](u32 key) {
        if (key != SDLK_F && (key != SDLK_A || branch.empty())) return false;
        // (The list opened in its place lets go of this function: nothing of it is used after.)
        CiFeature& ci = *this;
        CiRunsWanted next = want;
        const std::string of = branch;
        if (key == SDLK_F) next.failed = !next.failed;
        else next.branch = next.branch.empty() ? of : std::string();
        const std::string was = ci.input_.find_typed_text();
        ci.input_.find_close(false);
        ci.runs_list(next, of, {}, "Reading the runs\xE2\x80\xA6", was);
        ci.runs_ask(next, of, true);
        return true;
    });
}

// A run's tab: its jobs and their steps, each marked, with how long it
// took; asked again each time it is opened.
void CiFeature::show_run(i64 run, const std::string& title) {
    server().ci_run(run, [this, run, title](const ForgeFault& f, const CiRunView& v) {
               if (failed(f)) return;
               auto tab = std::make_shared<CiTab>();
               tab->run = run, tab->title = title, tab->url = v.url;
               std::string text;
               std::vector<u32> off;
               std::vector<u8> style;
               auto put = [&](const std::string& line, u8 st, CiTab::Row row) {
                   off.push_back(static_cast<u32>(text.size()));
                   style.push_back(st);
                   text += line + "\n";
                   tab->rows.push_back(std::move(row));
               };
               put(std::string(ci_mark(v.status, v.conclusion)) + " " + title + "  " + v.title, 3, {});
               put(v.branch + ", " + v.event + ", " + v.sha.substr(0, 10), 4, {});
               if (!v.url.empty()) {
                   CiTab::Row row;
                   row.page = true;
                   put(v.url, 4, row);
               }
               put("", 0, {});
               for (const CiJobLine& l : ci_job_lines(v.jobs, static_cast<i64>(std::time(nullptr)))) put(l.text, l.failed ? 3 : l.step ? 4 : 0, job_row(l.job, l.failed, l.name));
               // Then its artefacts, under its jobs (none, if the server cannot say).
               server().ci_artefacts(run, [this, run, title, tab, text = std::move(text), off = std::move(off), style = std::move(style)](const ForgeFault&, const std::vector<CiArtefact>& arts) mutable {
                          if (!arts.empty()) {
                              auto put2 = [&](const std::string& line, u8 st, CiTab::Row row) {
                                  off.push_back(static_cast<u32>(text.size()));
                                  style.push_back(st);
                                  text += line + "\n";
                                  tab->rows.push_back(std::move(row));
                              };
                              put2("", 0, {});
                              put2("Artefacts", 3, {});
                              for (const CiArtefact& a : arts) {
                                  CiTab::Row row;
                                  row.artefact = a.name;
                                  row.artefact_id = a.id;
                                  row.size = a.size;
                                  row.expired = a.expired;
                                  put2("    \xF0\x9F\x93\xA6 " + row.artefact + "  " + size_text(row.size) + (row.expired ? "  (expired)" : ""), row.expired ? 4 : 0, row);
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

// Enter in a run's tab: its page, or the log of the job on that line.
bool CiFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->ci || (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const CiTab& t = *d->ci;
    if (line < t.rows.size()) {
        const CiTab::Row& r = t.rows[line];
        if (r.page) panels_.open_link_outside(t.url);
        else if (r.job) log(t.run, r.job, t.title + " " + r.name);
        else if (!r.artefact.empty()) artefact(t.run, t.title, {r.artefact_id, r.artefact, r.size, r.expired});
        else if (!r.file.empty()) docs_.open_file(r.file.c_str());
    }
    panels_.key_taken();
    return true;
}

// Enter on an artefact: downloaded into the cache (asked first; once there,
// not again), then read.
void CiFeature::artefact(i64 run, const std::string& title, const CiArtefact& a) {
    const std::string name = a.name;
    if (a.expired) return status_.notify("The artefact " + name + " has expired on " + server().name(), 1);
    const std::string dir = artefact_dir(server().name(), run, name);
    std::error_code ec;
    if (std::filesystem::is_directory(dir, ec) && !std::filesystem::is_empty(dir, ec)) return artefact_read(run, title, name, dir);
    if (!status_.confirm("Download the artefact " + name + " (" + size_text(a.size) + ") of " + title + " from " + server().name() + "?", "Download")) return;
    std::filesystem::remove_all(dir, ec);
    status_.notify("Downloading " + name + "\xE2\x80\xA6");
    server().ci_artefact(run, a, dir, [this, run, title, name, dir](const ForgeFault& f) {
        status_.unnotify("Downloading " + name + "\xE2\x80\xA6");
        if (failed(f)) {
            std::error_code e;
            std::filesystem::remove_all(dir, e);  // (not half of it, taken for all of it next time)
            return;
        }
        artefact_read(run, title, name, dir);
    });
}

// An artefact's folder: what blit reads in it, read (SARIF and other
// problem reports into the Problems tab, JUnit into the Tests tab, coverage
// files as coverage), the runner's paths in them taken as the repository's here; and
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
        const bool report = xml || lower_end(f, ".json") || lower_end(f, ".gcov") || lower_end(f, ".info") || lower_end(f, ".lcov") || base.starts_with("lcov");  // (coverage of any kind, told by its text)
        std::string body;
        if ((sarif || report) && fs_read(f, &body, 256u << 20)) {
            if (sarif) {
                std::string kind;
                std::vector<BuildProblem> found;
                if (read_problems(server().ci_here(body, root), root + "/" + base, [](const std::string& p) { return fs_kind(p) == 1; }, &found, &kind)) {
                    as = std::to_string(found.size()) + (found.size() == 1 ? " problem" : " problems");
                    for (BuildProblem& p : found) problems.push_back(std::move(p));
                }
            } else if (xml && (body.find("<testsuite") != std::string::npos || body.find("<testcase") != std::string::npos)) {
                std::vector<TestOutcome> got = parse_junit(body);
                const size_t bad = static_cast<size_t>(std::ranges::count(got, TestCase::kFailed, &TestOutcome::result));
                as = std::to_string(got.size()) + (got.size() == 1 ? " test" : " tests") + (bad ? ", " + std::to_string(bad) + " failed" : std::string());
                for (TestOutcome& o : got) {
                    o.from = f.starts_with(dir + "/") ? f.substr(dir.size() + 1) : f;  // (which build folder, where the artefact keeps their names)
                    outcomes.push_back(std::move(o));
                }
            } else if (const CoverageKind kind = coverage_kind(body); kind != CoverageKind::kNone) {
                std::vector<std::pair<std::string, FileCoverage>> got = parse_coverage(kind, server().ci_here(body, root), root);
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
    put(summary.empty() ? "Nothing in it that blit reads (SARIF, JUnit, coverage)" : summary, 0, {});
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

// A job's log, in a tab of the log view: each line with its time, its level
// and its step, the repository's files by their paths in it. It is read as a
// build's output is, its problems in the Problems tab: the cursor starts on
// the first, and Enter on a line that says one goes to it in the file here.
void CiFeature::log(i64 run, i64 job, const std::string& title) {
    status_.notify("Reading the log of " + title + "\xE2\x80\xA6");
    server().ci_job_log(run, job, [this, title](const ForgeFault& f, const std::vector<CiLogLine>& log) {
        status_.unnotify("Reading the log of " + title + "\xE2\x80\xA6");
        if (failed(f)) return;
        const std::string root = workspace_.git_root();
        std::vector<CiLogLine> here = log;
        BuildScan scan(root, [](const std::string& p) { return fs_kind(p) == 1; });
        for (CiLogLine& l : here) {
            l.text = server().ci_here(l.text, root);
            scan.feed(l.text + "\n");
        }
        scan.finish();
        // (shown by their paths in the repository, short enough to read)
        if (!root.empty())
            for (CiLogLine& l : here)
                for (size_t at = 0; (at = l.text.find(root + "/", at)) != std::string::npos;) l.text.erase(at, root.size() + 1);
        std::vector<BuildProblem> found = std::move(scan.found());
        LogGiven given;
        given.title = "CI log: " + title;
        given.entries = ci_log_entries(here);
        given.columns = {"step"};
        struct Place {
            std::string path;
            u32 line = 1, col = 0;
        };
        std::map<u64, Place> places;  // (by the log's line)
        for (const BuildProblem& p : found) {
            if (!p.out_line || p.out_line > given.entries.size()) continue;
            if (places.empty()) given.at = static_cast<size_t>(p.out_line - 1);
            places.try_emplace(p.out_line, Place{p.path, p.line, p.col});
            // (its level as the compiler's reader has it, whatever words the line has)
            u8& level = given.entries[static_cast<size_t>(p.out_line - 1)].level;
            if (p.severity == 1 || p.severity == 2) level = std::min<u8>(level, p.severity == 1 ? kLogError : kLogWarning);
        }
        given.enter = [this, places = std::move(places)](u64 line) {
            const auto at = places.find(line);
            return at != places.end() && !at->second.path.empty() && docs_.open_place(at->second.path, at->second.line, at->second.col);
        };
        const Doc* d = panels_.log_show(&logs_[title], std::move(given));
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
    const auto done = [this, title, cancel](const ForgeFault& f) {
        if (failed(f)) return;
        status_.notify(cancel ? title + " cancelled" : "The failed jobs of " + title + " run again");
    };
    if (cancel) server().ci_cancel(run, done);
    else server().ci_rerun(run, done);
}

void CiFeature::browse() {
    const Doc* d = docs_.front_doc();
    if (!d || !d->ci) return status_.notify("No CI run's tab in front", 1);
    if (d->ci->url.empty()) return status_.notify("No address known for " + d->ci->title, 1);
    panels_.open_link_outside(d->ci->url);
}

}  // namespace blit
