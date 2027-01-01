// Assertions across seeds: a regression's jobs, or a folder of results that
// were run elsewhere, as a grid with a line for each assertion and a column
// for each job (its test and its seed). A cell says whether the assertion
// failed there and how often, held and how often it was triggered, or was
// never triggered; those that failed come first, then those no seed
// triggered. A cell opens its log at the failure, and runs its test again
// with its seed. The results (each job's log, and the reports beside it:
// svchecks.hpp) are read, and the grid made of them (svmatrix.hpp), on a
// worker, as the jobs end.
#include <SDL3/SDL.h>

#include <algorithm>

#include "appsv.hpp"
#include "appsvtab.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "hdlaccess.hpp"
#include "svmatrix.hpp"
#include "textbox.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 64u << 20;  // of one results file read

constexpr u32 kNameWide = 52;

// A state's mark, its colour, and what it is said as.
struct Mark {
    const char* mark;
    u8 style;
    const char* said;
};
Mark mark_of(CheckCell::State s) {
    switch (s) {
        case CheckCell::kFailed: return {"\xE2\x9C\x97", kStError, "failed"};
        case CheckCell::kWarned: return {"!", kStWarn, "warned"};
        case CheckCell::kHeld: return {"\xE2\x9C\x93", kStOk, "held"};
        case CheckCell::kNever: return {"\xE2\x97\x8B", kStWarn, "never triggered"};
        case CheckCell::kUnsaid: return {"\xC2\xB7", kStMuted, "not said"};
        case CheckCell::kNone: break;
    }
    return {" ", kStMuted, ""};
}
Mark mark_of(JobState s) {
    switch (s) {
        case JobState::kPassed: return {"\xE2\x9C\x93", kStOk, "passed"};
        case JobState::kFailed: return {"\xE2\x9C\x97", kStError, "failed"};
        case JobState::kRunning: return {"\xE2\x80\xA6", kStAccent, "running"};
        case JobState::kStopped: return {"-", kStWarn, "stopped"};
        case JobState::kWaiting: break;
    }
    return {"\xC2\xB7", kStMuted, "waiting"};
}

// Text put in `n` columns: cut at its end (or at its start: a path's end
// says more), and filled up.
std::string fit(const std::string& s, u32 n, bool keep_end = false) {
    const u32 w = width_of(s);
    if (w <= n) return s + std::string(n - w, ' ');
    std::vector<size_t> at;  // (each character's start)
    for (size_t i = 0; i < s.size(); ++i)
        if ((static_cast<u8>(s[i]) & 0xC0) != 0x80) at.push_back(i);
    for (size_t k = 1; k < at.size(); ++k) {
        const std::string cut = keep_end ? "\xE2\x80\xA6" + s.substr(at[k]) : s.substr(0, at[at.size() - k]) + "\xE2\x80\xA6";
        if (const u32 c = width_of(cut); c <= n) return cut + std::string(n - c, ' ');
    }
    return std::string(n, ' ');
}

std::string name_of(const CheckRow& r) {
    const std::string at = r.what.path.empty() ? r.what.name : r.what.path;
    return r.what.worded && !r.what.path.empty() ? at + ": " + r.what.name : at;
}

std::string times(u32 n) { return n == 1 ? "once" : std::to_string(n) + " times"; }

// A job's results: its log, and what is in its folder.
CheckResults results_of(const std::string& log, const std::string& dir) {
    std::vector<std::string> texts(1);
    fs_read(log, &texts[0], kMostText);
    for (const std::string& f : files_under(dir, {".log", ".txt", ".dat", ".json", ".yml", ".yaml", ".rpt", ".report"}, 2, 64)) {
        std::string text;
        if (f != log && fs_read(f, &text, kMostText)) texts.push_back(std::move(text));
    }
    return checks_read(texts);
}

}  // namespace

// The run in front (the regression's tab), else the one going on or the last, else the newest kept.
void SvFeature::matrix_show() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("No project folder open", 1);
    SvUi& u = ui();
    if (const Doc* d = docs_.front_doc(); d && d->sv && d->sv->kind == kSvRegress && !d->sv->live && !d->sv->kept.empty()) return matrix_open(RegressRun(d->sv->run), d->sv->kept, false);
    if (u.checks_last && u.checks) {
        show_tab("Assertions: " + u.checks->run.name, kSvMatrix);
        return matrix_fill();
    }
    if (u.reg && u.reg->root == *root) return matrix_open(u.reg->run, u.reg->json, true);
    std::vector<std::string> runs;
    for (const FsEntry& e : fs_list(*root + "/.blit/regress"))
        if (!e.dir && e.name.ends_with(".json")) runs.push_back(*root + "/.blit/regress/" + e.name);
    std::ranges::sort(runs, std::greater<>());
    for (const std::string& p : runs) {
        std::string text;
        RegressRun r;
        if (fs_read(p, &text, 16u << 20) && regress_run_read(text, &r)) return matrix_open(r, p, false);
    }
    status_.notify("No regression has been run in this project yet: \"Run a regression\xE2\x80\xA6\", or \"Open a folder of assertion results\xE2\x80\xA6\"", 1);
}

void SvFeature::matrix_open(const RegressRun& run, const std::string& from, bool live) {
    SvUi& u = ui();
    u.checks_last = false;
    if (!u.checks || u.checks->from != from) {
        u.checks = std::make_shared<SvUi::Checks>();
        u.checks->from = from;
        u.checks->run = run;
        u.checks->jobs.resize(run.jobs.size());
        u.checks->asked.resize(run.jobs.size());
        if (live) u.checks->live = u.reg;
    }
    show_tab("Assertions: " + run.name, kSvMatrix);
    matrix_sync();
}

// A folder of results that blit did not run: each run's files in it or in folders of their own.
void SvFeature::matrix_folder() {
    const std::string* root = workspace_.open_folder();
    status_.ask_folder("The folder of the runs' results (logs, coverage.dat, assertion reports)", root ? *root + "/" : std::string(), [this](const std::string& picked) -> std::string {
        if (picked.empty()) return {};
        std::string dir = full_path(picked);
        while (dir.size() > 1 && dir.ends_with('/')) dir.pop_back();
        if (fs_kind(dir) == 1) dir = folder(dir);
        if (fs_kind(dir) != 2) return "No folder " + picked;
        matrix_folder_read(dir);
        return {};
    });
}

void SvFeature::matrix_folder_read(const std::string& dir) {
    SvUi& u = ui();
    auto checks = std::make_shared<SvUi::Checks>();
    checks->from = dir, checks->results = true, checks->reading = true;
    checks->run.name = leaf(dir);
    u.checks = checks, u.checks_last = true;
    show_tab("Assertions: " + leaf(dir), kSvMatrix);
    matrix_fill();
    tasks_.job([this, dir, weak = std::weak_ptr<SvUi::Checks>(checks)](std::stop_token stop) -> std::function<void()> {
        std::map<std::string, std::vector<std::string>> folders;
        for (const std::string& f : files_under(dir, {".log", ".txt", ".out", ".dat", ".json", ".yml", ".yaml", ".rpt", ".report", "transcript"}, 6, 8000)) folders[folder(f)].push_back(f);
        std::vector<RegressJob> jobs;
        std::vector<std::shared_ptr<const CheckResults>> results;
        for (const auto& [at, files] : folders) {
            if (stop.stop_requested()) return [] {};
            std::vector<std::string> names, texts;
            for (const std::string& f : files) {
                std::string text;
                if (!fs_read(f, &text, kMostText)) continue;
                names.push_back(f.substr(dir.size() + 1));
                texts.push_back(std::move(text));
            }
            for (const ResultsJob& r : results_jobs(names, texts)) {
                std::vector<std::string> own;
                for (const size_t i : r.files) own.push_back(std::move(texts[i]));
                auto res = std::make_shared<CheckResults>(checks_read(own));
                if (res->rows.empty()) continue;  // (a build's log, a settings file)
                RegressJob j = r.job;
                const LogVerdict v = judge_log(dir + "/" + names[r.files[0]], 0, [&] { return stop.stop_requested(); });
                const bool bad = !v.passed || std::ranges::any_of(res->rows, [](const AssertRow& x) { return x.fails > 0; });
                j.state = bad ? JobState::kFailed : JobState::kPassed;
                j.error = v.error, j.error_line = v.line;
                j.log = dir + "/" + names[r.files[0]];
                jobs.push_back(std::move(j));
                results.push_back(std::move(res));
            }
        }
        std::vector<const CheckResults*> all;
        for (const auto& r : results) all.push_back(r.get());
        return [this, weak, jobs = std::move(jobs), results = std::move(results), grid = check_matrix(all)]() mutable {
            const std::shared_ptr<SvUi::Checks> c = weak.lock();
            if (!c) return;
            c->run.jobs = std::move(jobs), c->jobs = std::move(results), c->grid = std::move(grid);
            c->asked.assign(c->jobs.size(), 1);
            c->reading = false;
            matrix_fill();
            matrix_read();
        };
    });
}

// The jobs' states as the regression has them now, and the results of those that have ended asked for.
void SvFeature::matrix_sync() {
    if (!svui_ || !svui_->checks || svui_->checks->results) {
        if (svui_ && svui_->checks) matrix_fill();
        return;
    }
    SvUi::Checks& c = *svui_->checks;
    if (!docs_.find_doc(svui_->tab_ids[kSvMatrix])) return;
    if (const std::shared_ptr<SvUi::Regress> r = c.live.lock()) {
        c.run.seconds = r->run.seconds;
        for (size_t i = 0; i < r->run.jobs.size() && i < c.run.jobs.size(); ++i)
            if (!c.again.contains(i)) c.run.jobs[i] = r->run.jobs[i];
    }
    for (size_t i = 0; i < c.run.jobs.size(); ++i) {
        const RegressJob& j = c.run.jobs[i];
        if (c.asked[i] || (j.state != JobState::kPassed && j.state != JobState::kFailed)) continue;
        c.asked[i] = 1;
        if (!j.error.starts_with("the compile failed")) c.pending.push_back({i, j.log, job_folder(j), j.status, false});
    }
    matrix_read();
    matrix_fill();
}

// A column's job run again by itself: what it came to in place of what it was.
void SvFeature::matrix_again(size_t job, const std::string& log, const std::string& dir, int status) {
    if (!svui_ || !svui_->checks || job >= svui_->checks->run.jobs.size()) return;
    svui_->checks->pending.push_back({job, log, dir, status, true});
    matrix_read();
    matrix_fill();
}

// What is waiting read on a worker, all at once, and the grid made again of
// everything read so far.
void SvFeature::matrix_read() {
    if (!svui_ || !svui_->checks) return;
    SvUi::Checks& c = *svui_->checks;
    if (c.reading || c.pending.empty()) return;
    c.reading = true;
    std::vector<std::string> ids;
    for (const RegressJob& j : c.run.jobs) ids.push_back(j.id);
    tasks_.job([this, weak = std::weak_ptr<SvUi::Checks>(svui_->checks), pending = std::exchange(c.pending, {}), jobs = c.jobs, ids](std::stop_token stop) mutable -> std::function<void()> {
        std::vector<std::pair<size_t, RegressJob>> now;
        for (const SvUi::Checks::Pending& p : pending) {
            if (stop.stop_requested()) return [] {};
            jobs[p.job] = std::make_shared<CheckResults>(results_of(p.log, p.dir));
            if (!p.again) continue;
            // (Its log kept: the next run of this configuration writes over it.)
            RegressJob j;
            const LogVerdict v = judge_log(p.log, p.status, [&] { return stop.stop_requested(); });
            j.state = v.passed ? JobState::kPassed : JobState::kFailed;
            j.status = p.status, j.error = v.error, j.error_line = v.line;
            j.cause = v.passed ? std::string() : regress_cause(v.error);
            std::string name = ids[p.job], err;
            std::ranges::replace(name, '/', '_');
            j.log = folder(p.log) + "/again/" + name + ".log";
            if (!fs_mkdirs(folder(j.log), &err) || !fs_copy(p.log, j.log, &err, stop)) j.log = p.log;
            now.push_back({p.job, std::move(j)});
        }
        std::vector<const CheckResults*> all;
        for (const auto& r : jobs) all.push_back(r.get());
        return [this, weak, jobs = std::move(jobs), now = std::move(now), grid = check_matrix(all)]() mutable {
            const std::shared_ptr<SvUi::Checks> to = weak.lock();
            if (!to) return;
            to->reading = false;
            to->jobs = std::move(jobs), to->grid = std::move(grid);
            for (auto& [i, j] : now) {
                RegressJob& had = to->run.jobs[i];
                had.state = j.state, had.status = j.status, had.error = std::move(j.error), had.error_line = j.error_line, had.cause = std::move(j.cause), had.log = std::move(j.log);
                to->again.insert(i);
            }
            if (!svui_ || svui_->checks != to) return;
            matrix_fill();
            matrix_read();
        };
    });
}

void SvFeature::matrix_fill() {
    if (!svui_ || !svui_->checks) return;
    SvUi::Checks& c = *svui_->checks;
    Doc* d = docs_.find_doc(svui_->tab_ids[kSvMatrix]);
    if (!d || !d->sv || d->sv->kind != kSvMatrix) return;
    // Where the cursor is, by what is there: the rows are put in order again.
    std::string at_name;
    size_t at_job = static_cast<size_t>(-1);
    const u64 was = d->ed.buf.line_of(d->ed.cursor());
    const bool fresh = was == 0 || was >= d->sv->acts.size();
    if (!fresh) {
        at_name = d->sv->acts[was].path;
        const u32 col = d->ed.col_between(d->ed.buf.line_start(was), d->ed.cursor());
        for (size_t k = 0; k < c.cols.size(); ++k)
            if (col >= c.starts[k] && col < (k + 1 < c.starts.size() ? c.starts[k + 1] : c.end)) at_job = c.cols[k];
    }
    // The columns: the jobs by test and configuration, then by seed.
    const std::vector<RegressJob>& jobs = c.run.jobs;
    c.cols.resize(jobs.size());
    for (size_t i = 0; i < jobs.size(); ++i) c.cols[i] = i;
    auto same = [&](size_t a, size_t b) { return jobs[a].test == jobs[b].test && jobs[a].config == jobs[b].config && jobs[a].plusargs == jobs[b].plusargs; };
    std::map<std::string, size_t> first;  // (each group in the order of its first job)
    auto group_key = [&](const RegressJob& j) {
        std::string k = j.test + "\n" + j.config;
        for (const std::string& p : j.plusargs) k += "\n" + p;
        return k;
    };
    std::vector<size_t> group(jobs.size());
    for (size_t i = 0; i < jobs.size(); ++i) group[i] = first.try_emplace(group_key(jobs[i]), i).first->second;
    auto seed_less = [&](const std::string& a, const std::string& b) { return a.size() != b.size() ? a.size() < b.size() : a < b; };
    std::ranges::stable_sort(c.cols, [&](size_t a, size_t b) { return group[a] != group[b] ? group[a] < group[b] : jobs[a].seed != jobs[b].seed && seed_less(jobs[a].seed, jobs[b].seed); });
    bool configs = false;
    size_t seed_wide = 1;
    for (const RegressJob& j : jobs) configs = configs || j.config != jobs[0].config, seed_wide = std::max(seed_wide, j.seed.size());
    std::vector<const CheckRow*> rows;
    u32 name_wide = 12, count_wide = 0;
    bool counted = false;
    for (const CheckRow& r : c.grid.rows) {
        for (const CheckCell& x : r.cells) counted = counted || x.state == CheckCell::kHeld || x.state == CheckCell::kNever;
        if (c.flagged_only && !r.failed && !r.untriggered()) continue;
        rows.push_back(&r);
        name_wide = std::max(name_wide, std::min(kNameWide, width_of(name_of(r))));
        for (const CheckCell& x : r.cells) count_wide = std::max(count_wide, static_cast<u32>(cell_count(x.count).size()));
    }
    u32 wide = std::max<u32>(static_cast<u32>(seed_wide), 1 + count_wide) + 2;
    const bool marks = c.cells == 2 || (c.cells == 0 && name_wide + 4 + wide * jobs.size() > 170);
    if (marks) wide = 2;
    c.starts.clear();
    u32 at = name_wide + 4;
    std::vector<std::pair<std::string, u32>> heads;  // (each group's name, and where it starts)
    for (size_t k = 0; k < c.cols.size();) {
        const RegressJob& j = jobs[c.cols[k]];
        const std::string name = (j.test.empty() ? "(no test)" : j.test) + (configs ? " \xC2\xB7 " + j.config : std::string());
        heads.push_back({name, at});
        const u32 from = at;
        for (const size_t g = c.cols[k]; k < c.cols.size() && same(c.cols[k], g); ++k, at += wide) c.starts.push_back(at);
        at = std::max(at, from + std::min<u32>(width_of(name), 24) + 1) + 1;
    }
    c.end = at;
    // A line's cells: what `put` says of each column, each at its place.
    SvOut o;
    auto cells = [&](u32 from, auto&& put) {
        for (size_t k = 0; k < c.cols.size(); ++k) {
            const std::pair<std::string, u8> x = put(c.cols[k]);
            if (c.starts[k] > from) o.put(std::string(c.starts[k] - from, ' '));
            o.put(x.first, x.second);
            from = std::max(from, c.starts[k]) + width_of(x.first);
        }
    };

    o.put("Assertions across seeds", kStAccent);
    o.put("  \xC2\xB7 ", kStMuted);
    o.put(std::to_string(c.grid.failed) + " failed", c.grid.failed ? kStError : kStMuted);
    o.put(", ", kStMuted);
    o.put(std::to_string(c.grid.untriggered) + " never triggered", c.grid.untriggered ? kStWarn : kStMuted);
    o.put(", of " + std::to_string(c.grid.rows.size()) + "  \xC2\xB7 " + std::to_string(jobs.size()) + (jobs.size() == 1 ? " job" : " jobs") + "  \xC2\xB7 " + c.run.name + (c.results ? "" : "  \xC2\xB7 " + c.run.started), kStMuted);
    if (c.reading || !c.pending.empty()) o.put("  \xC2\xB7 reading the results", kStAccent);
    if (!c.again.empty()) o.put("  \xC2\xB7 " + std::to_string(c.again.size()) + " run again, shown as that came out", kStMuted);
    o.end();
    for (const CheckCell::State s : {CheckCell::kFailed, CheckCell::kHeld, CheckCell::kNever, CheckCell::kWarned, CheckCell::kUnsaid}) {
        const Mark m = mark_of(s);
        o.put(std::string(m.mark) + " ", m.style);
        o.put(std::string(m.said) + (s == CheckCell::kFailed ? ", how often" : s == CheckCell::kHeld ? ", times triggered" : "") + (s == CheckCell::kUnsaid ? "" : "   "), kStMuted);
    }
    o.end();
    o.put("Enter the log at the failure, on a name its source \xC2\xB7 r run the cell's test and seed again \xC2\xB7 t its time in the waves \xC2\xB7 f failed and never triggered only \xC2\xB7 c counts or marks only", kStMuted);
    o.end();
    if (!counted && !c.grid.rows.empty() && !c.reading) {
        o.put("These results do not say how often an assertion was triggered, only which failed (docs/hdl.md, \"Assertions across seeds\")", kStWarn);
        o.end();
    }
    c.said_at = o.acts.size();
    o.end();
    o.end();
    size_t top = 0;  // (the first assertion's line)
    if (jobs.empty() || (c.grid.rows.empty() && !c.reading && c.pending.empty() && std::ranges::none_of(jobs, [](const RegressJob& j) { return j.state == JobState::kWaiting || j.state == JobState::kRunning; }))) {
        o.put(c.reading ? "Reading\xE2\x80\xA6" : c.results ? "No results that name an assertion in this folder" : "The jobs' logs name no assertion", kStMuted);
        o.end();
    }
    if (!jobs.empty()) {
        u32 from = 0;
        for (size_t k = 0; k < heads.size(); ++k) {
            const u32 room = (k + 1 < heads.size() ? heads[k + 1].second : c.end) - heads[k].second - 1;
            o.put(std::string(heads[k].second - from, ' '));
            o.put(fit(heads[k].first, room), kStAccent);
            from = heads[k].second + room;
        }
        o.end();
        SvAct head;
        head.point = 1;
        for (size_t l = 0, tall = marks ? seed_wide : 1; l < tall; ++l) {  // (a digit a line, where only the marks fit)
            const std::string said = l + 1 == tall ? "  seed" : "";
            o.put(said, kStMuted);
            cells(static_cast<u32>(said.size()), [&](size_t i) {
                const std::string& s = jobs[i].seed;
                if (!marks) return std::pair{s, kStMuted};
                const size_t blank = seed_wide - s.size();
                return std::pair{l < blank ? std::string(" ") : s.substr(l - blank, 1), kStMuted};
            });
            o.end(head);
        }
        o.put("  the run", kStMuted);
        cells(9, [&](size_t i) {
            const Mark m = mark_of(jobs[i].state);
            return std::pair{std::string(m.mark), m.style};
        });
        o.end(head);
    }
    // The assertions, under what became of them.
    const char* titles[] = {"Failed", "Never triggered, in any run", "Warned", "The rest"};
    int part = -1;
    size_t to = 0;
    for (const CheckRow* r : rows) {
        const int p = r->failed ? 0 : r->untriggered() ? 1 : r->warned ? 2 : 3;
        if (p != part) {
            part = p;
            const auto n = std::ranges::count_if(rows, [&](const CheckRow* x) { return (x->failed ? 0 : x->untriggered() ? 1 : x->warned ? 2 : 3) == p; });
            o.end();
            o.put(std::string(titles[p]) + " (" + std::to_string(n) + ")", p == 0 ? kStError : p == 3 ? kStAccent : kStWarn);
            o.end();
        }
        SvAct a;
        a.file = r->what.file, a.line = r->what.line;
        a.group = r - c.grid.rows.data();
        a.path = name_of(*r);
        if (!top) top = o.acts.size();
        if (!at_name.empty() && a.path == at_name) to = o.acts.size();
        const bool said = p < 3;
        o.put("  " + fit(a.path, name_wide, true), said ? kStPlain : kStMuted);
        cells(name_wide + 2, [&](size_t i) {
            const CheckCell& x = r->cells[i];
            const Mark m = mark_of(x.state);
            // (one seed that did not trigger it is no matter where another did)
            const u8 style = x.state == CheckCell::kNever && !r->untriggered() ? kStMuted : m.style;
            return std::pair{std::string(m.mark) + (marks ? std::string() : cell_count(x.count)), style};
        });
        o.end(a);
    }
    if (c.flagged_only && rows.empty() && !c.grid.rows.empty()) {
        o.end();
        o.put("No assertion failed, and every one was triggered (f shows them all)", kStOk);
        o.end();
    }
    const size_t line = fresh ? (top ? top : 0) : to ? to : std::min<size_t>(was, o.acts.size() - 1);
    // (A new grid: on the first assertion's first failure.)
    if (fresh && top && !rows.empty()) {
        at_job = c.cols[0];
        for (const size_t i : c.cols)
            if (rows[0]->cells[i].state == CheckCell::kFailed) {
                at_job = i;
                break;
            }
    }
    d->sv->acts = std::move(o.acts);
    tab_fill(*d, std::move(o.text), std::move(o.off), std::move(o.style), line == was ? -1 : static_cast<i64>(line));
    for (size_t k = 0; k < c.cols.size(); ++k)
        if (c.cols[k] == at_job) d->ed.move_to(d->ed.off_at(line, c.starts[k]), false);
    status_.redraw();
}

namespace {

// The grid's cell at a tab's cursor: its row (null: a heading's line) and its job (-1: the names').
struct Spot {
    const CheckRow* row = nullptr;
    i64 job = -1;
};

Spot spot_of(const Doc& d, const std::vector<size_t>& cols, const std::vector<u32>& starts, u32 end, const CheckMatrix& grid) {
    Spot s;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    if (!d.sv || line >= d.sv->acts.size()) return s;
    const SvAct& a = d.sv->acts[line];
    if (a.group >= 0 && static_cast<size_t>(a.group) < grid.rows.size()) s.row = &grid.rows[static_cast<size_t>(a.group)];
    if (!s.row && a.point != 1) return s;
    const u32 col = d.ed.col_between(d.ed.buf.line_start(line), d.ed.cursor());
    for (size_t k = 0; k < cols.size(); ++k)
        if (col >= starts[k] && col < (k + 1 < starts.size() ? starts[k + 1] : end)) s.job = static_cast<i64>(cols[k]);
    return s;
}

}  // namespace

std::string SvFeature::matrix_said(const Doc& d) {
    if (!svui_ || !svui_->checks) return {};
    const SvUi::Checks& c = *svui_->checks;
    const Spot s = spot_of(d, c.cols, c.starts, c.end, c.grid);
    std::string out;
    if (s.job >= 0) {
        const RegressJob& j = c.run.jobs[static_cast<size_t>(s.job)];
        out = (j.test.empty() ? std::string() : j.test) + (j.seed.empty() ? "" : (j.test.empty() ? "seed " : " seed ") + j.seed) + (j.config.empty() ? "" : " (" + j.config + ")");
        if (out.empty()) out = j.id;
        out += ": ";
        if (!s.row) return out + mark_of(j.state).said + (j.error.empty() ? "" : ": " + j.error);
        const std::string name = name_of(*s.row);
        out = (width_of(name) > kNameWide ? fit(name, kNameWide) : name) + ", " + out;  // (its name is out of sight where a wide grid is scrolled)
        const CheckCell& x = s.row->cells[static_cast<size_t>(s.job)];
        switch (x.state) {
            case CheckCell::kFailed:
            case CheckCell::kWarned: {
                out += std::string(mark_of(x.state).said) + " " + times(x.count) + (x.time.empty() ? "" : ", first at " + x.time) + (x.message.empty() || s.row->what.worded ? "" : ": " + x.message);
                break;
            }
            case CheckCell::kHeld: out += s.row->what.cover ? "hit " + times(x.count) : s.row->what.worded ? "checked " + times(x.count) + ", held" : "triggered " + times(x.count) + ", held"; break;
            case CheckCell::kNever: out += s.row->what.cover ? "never hit" : s.row->what.worded ? "never reached" : "never triggered"; break;
            case CheckCell::kUnsaid: out += x.named ? "did not fail; how often it was triggered is not said" : "its results do not name this one"; break;
            case CheckCell::kNone:
                out += j.state == JobState::kPassed || j.state == JobState::kFailed ? (j.error.starts_with("the compile failed") ? j.error : "no results") : std::string(mark_of(j.state).said);
                break;
        }
        return out;
    }
    if (!s.row) return {};
    const CheckRow& r = *s.row;
    if (!r.what.file.empty()) out = leaf(r.what.file) + (r.what.line ? ":" + std::to_string(r.what.line) : "") + "  ";
    std::string part;
    for (const auto& [n, said] : {std::pair{r.failed, "failed"}, std::pair{r.warned, "warned"}, std::pair{r.held, "held"}, std::pair{r.never, "never triggered"}})
        if (n) part += (part.empty() ? "" : ", ") + std::string(said) + " in " + std::to_string(n);
    return out + (part.empty() ? "did not fail" : part) + " of " + std::to_string(r.cells.size()) + (r.cells.size() == 1 ? " job" : " jobs");
}

// What the cell at the cursor is, on the line left empty for it over the
// grid; where that is scrolled away, after the cursor's line, or over the
// line under it if that is where there is room.
void SvFeature::matrix_marks(FrameDesc& fd, Font& font) {
    if (!svui_ || !svui_->checks || !svui_->tab_ids[kSvMatrix]) return;
    SvUi& u = *svui_;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        if (g.doc != u.tab_ids[kSvMatrix]) continue;
        const Doc* d = docs_.find_doc(g.doc);
        if (!d || !d->sv) continue;
        const std::string said = matrix_said(*d);
        if (said.empty()) continue;
        if (said != u.matrix_note || u.matrix_note_font != font.generation()) {
            TextBox box;
            box.resize(std::min<u32>(width_of(said) + 2, 200), 1);
            box.put(font, 0, 1, said, kInkAccent);
            u.matrix_note = said, u.matrix_note_font = font.generation();
            u.matrix_note_cells = std::move(box.cells);
        }
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        const u32 end = d->ed.col_between(d->ed.buf.line_start(line), d->ed.line_end(line)), n = static_cast<u32>(u.matrix_note_cells.size());
        const u32 right = g.first_col + (g.cols > g.lead ? g.cols - g.lead : 0);
        GridNote note{line, end + 2, u.matrix_note_cells.data(), n};
        if (g.row_of(u.checks->said_at) >= 0) {
            note.line = u.checks->said_at, note.col = g.first_col;
        } else if (end + 2 + n > right) {  // (under the cursor's own cell, as far as there is room)
            const u32 cur = d->ed.col_between(d->ed.buf.line_start(line), d->ed.cursor());
            note.line = line + 1 < d->ed.buf.line_count() ? line + 1 : line - 1;
            note.col = std::max(g.first_col, std::min(cur, right > n ? right - n : 0));
        }
        std::vector<GridNote>& notes = u.matrix_view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        notes.push_back(note);
        g.notes = notes;
    }
}

bool SvFeature::matrix_key(Doc& d, const SDL_KeyboardEvent& k) {
    if (!svui_ || !svui_->checks || (k.mod & SDL_KMOD_SHIFT)) return false;
    SvUi::Checks& c = *svui_->checks;
    const Spot s = spot_of(d, c.cols, c.starts, c.end, c.grid);
    const RegressJob* j = s.job >= 0 ? &c.run.jobs[static_cast<size_t>(s.job)] : nullptr;
    const CheckCell* x = s.row && j ? &s.row->cells[static_cast<size_t>(s.job)] : nullptr;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (j) {
                if (fs_kind(j->log) != 1) return status_.notify("No log for " + j->id + (j->state == JobState::kWaiting ? ": it has not run" : ""), 1), true;
                const bool bad = x && (x->state == CheckCell::kFailed || x->state == CheckCell::kWarned);
                log_open(j->log, "Log: " + j->id, x ? (bad ? x->at : 0) : j->error_line);
            } else if (s.row) {
                SvAct a;
                a.file = s.row->what.file, a.line = s.row->what.line;
                go_source(a, folder(c.run.jobs.empty() ? c.from : c.run.jobs[0].log));
            }
            return true;
        }
        case SDLK_R:
            if (j) job_again(*j, s.job);
            else status_.notify("The cursor on a cell: its test runs again with its seed");
            return true;
        case SDLK_T:
            if (x) {
                SvAct a;
                a.time = x->time;
                go_time(a);
            }
            return true;
        case SDLK_F:
            c.flagged_only = !c.flagged_only;
            matrix_fill();
            return true;
        case SDLK_C:
            c.cells = c.cells == 2 || (c.cells == 0 && c.starts.size() > 1 && c.starts[1] - c.starts[0] == 2) ? 1 : 2;
            matrix_fill();
            return true;
        default: return false;
    }
}

}  // namespace blit
