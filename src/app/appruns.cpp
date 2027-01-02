// The Recent Runs feed (appruns.hpp): runs kept as they end, listed in the
// side panel's Runs tab, opened, and "what changed" from commit to commit.
#include "appruns.hpp"

#include <SDL3/SDL.h>
#include <sys/stat.h>

#include <algorithm>
#include <ctime>
#include <iterator>
#include <optional>
#include <span>
#include <utility>

#include "amount.hpp"
#include "apptest.hpp"
#include "blitstate.hpp"
#include "buildkeep.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "hwtools.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "statedb.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr size_t kListed = 5000;  // the runs the tab lists at most (all there are: 2,000, and those pinned)
constexpr size_t kMostCommand = 32u << 10;  // the longest command kept (to run again)

std::string when_text(i64 t) {
    char b[32];
    const std::time_t tt = t;
    std::tm tm{};
    ::localtime_r(&tt, &tm);
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

const char* mark_of(const FeedRun& r) { return r.stopped ? "\xE2\x96\xA0" : r.status == 0 ? "\xE2\x9C\x93" : "\xE2\x9C\x97"; }

}  // namespace

RunsFeature::RunsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, FrameAccess& frame)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), frame_(frame), runs_(std::make_shared<std::vector<FeedRun>>()) {
    finished_runs().on_begin = [this](const RunHandle& r) { began(r); };
    finished_runs().on_end = [this](const RunHandle& r) { ended(r); };
}

RunsFeature::~RunsFeature() { finished_runs().on_begin = finished_runs().on_end = {}; }

u64 RunsFeature::limit() { return static_cast<u64>(workspace_.config().results_mb) << 20; }

// The project the feed is of: the folder open, else where builds run.
std::string RunsFeature::root() {
    if (const std::string* top = workspace_.open_folder()) return *top;
    return workspace_.build_root();
}

void RunsFeature::over(const BuildRunOver& o, const std::vector<std::string>& env, const std::string& whose) {
    if (o.dir.empty() || finished_runs().has_terminal(o.doc) || finished_runs().take_line(o.line)) return;  // (kept by who ran it)
    const std::string proj = feed_root(o.dir, workspace_.open_folder());
    FeedRun r;
    r.kind = feed_kind(o.kind, o.name, o.cmd);
    r.name = o.name.empty() ? o.cmd.substr(0, 80) : o.name;
    // (One in a clean environment: the task's own command, not the script
    // that makes that first, which has the project's environment in it.)
    const bool clean = !o.line.empty() && !o.cmd.empty();
    r.cmd = o.line.empty() || clean ? o.cmd : o.line;
    if (clean) r.maker = "clean", r.ask = "{\"v\":1}";
    if (std::string kept = command_without_values(r.cmd, env); kept != r.cmd) {
        std::vector<std::string> had;
        for (const std::string& e : env)
            if (const std::string name = e.substr(0, e.find('=') + 1); kept != command_with_values(kept, {name})) had.push_back(name);
        if (!clean) r.ask = "{\"v\":1," + kept_env_json(kept_env(whose, had)) + "}";
        r.cmd = std::move(kept);
    }
    if (r.cmd.size() > kMostCommand) r.cmd.clear();
    r.dir = o.dir, r.status = o.status, r.stopped = o.stopped, r.errors = o.errors, r.warnings = o.warnings, r.seconds = o.seconds, r.log = o.log;
    r.ended = static_cast<i64>(std::time(nullptr));
    r.started = o.started_at > 0 ? o.started_at : r.ended - static_cast<i64>(o.seconds);
    // (A build that went well: the program it made, its size kept with its numbers.)
    const std::string program = r.kind == "build" && o.status == 0 && !o.stopped ? program_made() : std::string();
    keep(std::move(r), proj, program, o.doc, {}, false, {});
}

std::string RunsFeature::program_made() {
    if (std::string program = build_.build_program(); !program.empty()) return program;
    // (Firmware is none of this machine's programs: the one the run configuration names, the chosen one's or the only one's.)
    const auto names_one = [](const BuildTask& t) { return t.config && t.matlab.empty() && t.python.empty() && !t.program.empty(); };
    const std::vector<BuildTask> tasks = build_.build_tasks();
    const BuildTask* c = build_.run_config();
    if (!c && std::ranges::count_if(tasks, names_one) == 1) c = &*std::ranges::find_if(tasks, names_one);
    return c && names_one(*c) ? c->program : std::string();
}

// The commit checked out as a run begins: one that goes on for hours may
// end at another.
void RunsFeature::began(const RunHandle& r) {
    const std::string proj = feed_root(r->dir, workspace_.open_folder());
    if (proj.empty() || throwaway_path(proj)) return;
    tasks_.job_at(is_remote(proj), [r, proj](std::stop_token) -> std::function<void()> {
        return [r, h = git_head_read(proj)] {
            if (r->began_ns) r->run.commit = h.commit, r->run.branch = h.branch, r->head_read = true;
        };
    });
}

void RunsFeature::ended(const RunHandle& r) {
    const std::string proj = feed_root(r->dir, workspace_.open_folder());
    if (proj.empty()) {
        if (r->kept) r->kept({});
        return;
    }
    FeedRun run = r->run;
    if (run.cmd.size() > kMostCommand) run.cmd.clear(), run.ask.clear();
    keep(std::move(run), proj, {}, 0, std::move(r->results), r->head_read, std::move(r->kept));
}

void RunsFeature::keep(FeedRun run, const std::string& proj, const std::string& program, u64 doc, std::vector<RunResult> results, bool head_read, std::function<void(const std::vector<RunFile>&)> told) {
    ++pending_;
    const bool taken = tasks_.job_at(is_remote(proj), [this, r = std::move(run), proj, program, doc, results = std::move(results), head_read, told, most = limit()](std::stop_token stop) mutable -> std::function<void()> {
        if (!head_read) {
            const GitHead h = git_head_read(proj);
            r.commit = h.commit, r.branch = h.branch;
        }
        const std::shared_ptr<StateDb> db = project_runs_db(proj);
        if (!db) return [this, told] {
            --pending_;
            if (told) told({});
        };
        std::string why;
        if (!feed_add(*db, r, &why)) return [this, why, name = r.name, told] {
            --pending_;
            if (told) told({});
            status_.notify("The run of " + name + " could not be kept: " + why, 1);
        };
        struct stat st{};
        if (!program.empty() && !is_remote(program) && ::stat(program.c_str(), &st) == 0 && S_ISREG(st.st_mode))
            (void)feed_metrics_add(*db, r.commit, r.branch, r.id, r.ended, {{"program size: " + program.substr(program.rfind('/') + 1), static_cast<double>(st.st_size), "B"}});
        const bool whole = results_keep(*db, r.id, std::move(results), most, stop, &why);
        db->trim();
        (void)results_trim(*db, most);  // (the files of the runs that went, with them)
        // (A build Ninja ran: how long each file took to compile, for "Find what makes the build slow".)
        // (Not on another machine: its .ninja_log is there.)
        if (r.kind == "build" && !is_remote(proj))
            for (const std::string& build : ninja_build_dirs(proj, r.started)) compile_times_keep(proj, build);
        const i64 id = r.id;
        return [this, id, doc, proj, whole, why, name = r.name, told, files = told ? results_of(*db, id) : std::vector<RunFile>()] {
            --pending_;
            if (told) told(files);
            if (!whole) status_.notify_act("The files of " + name + " were not kept with its run: " + why, 1, "Clean up\xE2\x80\xA6", [this] { clean_pick(); });
            std::erase_if(tabs_, [this](const auto& t) { return !docs_.find_doc(t.second); });  // (the tabs closed since)
            if (doc) tabs_[id] = doc;
            if (proj == root()) refresh();
        };
    });
    if (taken) return;
    --pending_;
    if (told) told({});
}

void RunsFeature::refresh() {
    const std::string proj = root();
    if (proj.empty()) {
        runs_ = std::make_shared<std::vector<FeedRun>>();
        listed_ = proj;
        reshow();
        ++gen_;
        return;
    }
    loading_ = true;
    ++pending_;
    // (The commit checked out on another machine: asked there, after the list is shown, where the filter needs it.)
    const bool far = is_remote(proj);
    tasks_.job([this, proj, far, most = limit()](std::stop_token) -> std::function<void()> {
        auto got = std::make_shared<std::vector<FeedRun>>();
        ResultsUse use;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj)) *got = feed_recent(*db, kListed), use = results_use(*db, most);
        return [this, got, proj, use, far, head = far ? std::string() : git_head_read(proj).commit] {
            --pending_;
            loading_ = false;
            // (The one chosen stays chosen, under those newer than it.)
            const FeedRun* const on = listed_ == proj ? row(sel_) : nullptr;
            const i64 chosen = on ? on->id : 0;
            if (listed_ != proj) warned_over_ = false;
            if (!far || listed_ != proj) head_ = head;
            runs_ = got;
            listed_ = proj;
            use_ = use;
            reshow(chosen);
            ++gen_;
            status_.redraw();
            if (use.over() && !std::exchange(warned_over_, true))
                status_.notify_act("The pinned runs' files take " + size_text(use.pinned) + ", more than the " + size_text(use.limit) + " a project's may (build.results_mb): no other run's are kept until some are unpinned", 1, "Show the runs",
                                   [this] { panels_.panel_focus(true); });
        };
    });
    if (!far || !filter_.asks_head()) return;
    ++pending_;
    const bool taken = tasks_.job_at(true, [this, proj](std::stop_token) -> std::function<void()> {
        return [this, proj, head = git_head_read(proj).commit] {
            --pending_;
            if (listed_ != proj || head_ == head) return;
            const FeedRun* const on = row(sel_);
            head_ = head;
            reshow(on ? on->id : 0);
            ++gen_;
            status_.redraw();
        };
    });
    if (!taken) --pending_;
}

void RunsFeature::reshow(i64 chosen) {
    rows_.clear();
    const i64 now = static_cast<i64>(std::time(nullptr));
    for (size_t i = 0; i < runs_->size(); ++i) {
        const FeedRun& r = (*runs_)[i];
        if ((!kind_.empty() && r.kind != kind_) || !filter_.pass(r, head_, now)) continue;
        if (chosen && r.id == chosen) sel_ = static_cast<u32>(rows_.size());
        rows_.push_back(i);
    }
    if (sel_ >= rows_.size()) sel_ = rows_.empty() ? 0 : static_cast<u32>(rows_.size() - 1);
}

// ---- which are listed

void RunsFeature::filter_ask(const std::string& typed, const std::string& wrong) {
    status_.ask("Only runs with (status == failed and commit == HEAD; kind, name, command, branch, took > 10m, age < 2h, pinned; or a word)", typed, [this](const std::string& s) {
        RunFilter f;
        if (std::string why; !RunFilter::read(s, &f, &why)) return filter_ask(s, why);
        filter_ = std::move(f);
        sel_ = top_ = 0;
        reshow();
        ++gen_;
        if (filter_.asks_head()) refresh();  // (the commit checked out now)
        status_.redraw();
    });
    if (!wrong.empty()) status_.find_ask_footer(wrong, true);
}

void RunsFeature::kind_pick() {
    std::vector<std::string> ids = {""}, items = {"All runs (" + std::to_string(runs_->size()) + ")"};
    for (const std::string_view k : run_kinds()) {
        const auto n = std::ranges::count(*runs_, k, &FeedRun::kind);
        if (!n && k != kind_) continue;
        ids.emplace_back(k);
        items.push_back(std::string(k) + " (" + std::to_string(n) + ")");
    }
    status_.choose("Show which runs?", std::move(items), [this, ids](int i) {
        if (i < 0 || static_cast<size_t>(i) >= ids.size()) return;
        kind_ = ids[static_cast<size_t>(i)];
        sel_ = top_ = 0;
        reshow();
        ++gen_;
        status_.redraw();
    });
}

// ---- one of them

void RunsFeature::open(size_t i) {
    const FeedRun* const at = row(i);
    if (!at) return;
    const FeedRun& r = *at;
    // (Its tab, while it is open: the output as it is, its problems marked.)
    if (const auto it = tabs_.find(r.id); it != tabs_.end()) {
        if (const Doc* d = docs_.find_doc(it->second); d && d->term) return docs_.show_doc(it->second);
        tabs_.erase(it);
    }
    const std::string proj = listed_;
    const i64 id = r.id;
    ++pending_;
    tasks_.job([this, proj, id](std::stop_token) -> std::function<void()> {
        std::optional<FeedRun> got;
        std::vector<RunFile> files;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj)) got = feed_get(*db, id), files = results_of(*db, id);
        return [this, got = std::move(got), files = std::move(files)] {
            --pending_;
            if (!got) return status_.notify("That run is no longer kept");
            const FeedRun& k = *got;
            // (A command of several lines: its first.)
            const size_t line = k.cmd.find('\n');
            std::string head = k.kind + ": " + k.name + "\n$ " + k.cmd.substr(0, line) + (line == std::string::npos ? "" : "\xE2\x80\xA6") + "\nin " + k.dir + ", " + when_text(k.started) + ", " + time_text(k.seconds * 1e9) + ", " + k.summary;
            if (!k.commit.empty()) head += "\nat " + k.commit.substr(0, 10) + (k.branch.empty() ? std::string() : " (" + k.branch + ")");
            for (const RunFile& f : files) head += (&f == files.data() ? "\nfiles: " : ", ") + run_file_words(f);
            head += "\n\n";
            const u32 body = static_cast<u32>(head.size());
            std::string text = head + (k.log.empty() ? std::string("(no output was kept)") : k.log);
            if (!panels_.view_open(&log_view_, "Run output")) return;
            panels_.view_fill(log_view_, std::move(text), {0, body}, {3, 0}, -1, 0);
        };
    });
}

void RunsFeature::open_results(size_t i) {
    const FeedRun* const at = row(i);
    if (!at) return;
    ++pending_;
    tasks_.job([this, proj = listed_, r = *at](std::stop_token) -> std::function<void()> {
        std::vector<RunFile> files;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj)) files = results_of(*db, r.id);
        return [this, r, files = std::move(files)]() mutable {
            --pending_;
            if (files.empty()) return status_.notify("No files were kept with " + r.name + ": Enter shows its output");
            std::string gone;
            for (const RunFile& f : files)
                if (f.state != RunFile::kKept) gone += (gone.empty() ? "" : ", ") + run_file_words(f);
            std::erase_if(files, [](const RunFile& f) { return f.state != RunFile::kKept; });
            if (files.empty()) return status_.notify("The files of " + r.name + " are not there: " + gone + ". Shift+R runs it again");
            if (files.size() == 1) return show_result(r, files[0]);
            std::vector<std::string> items;
            for (const RunFile& f : files) items.push_back(run_file_words(f));
            status_.choose("Open which file of " + r.name + "?", std::move(items), [this, r, files](int n) {
                if (n >= 0 && static_cast<size_t>(n) < files.size()) show_result(r, files[static_cast<size_t>(n)]);
            });
        };
    });
}

void RunsFeature::show_result(const FeedRun& r, const RunFile& f) {
    const RunMaker* const m = finished_runs().maker(r.maker);
    const int kind = fs_kind(f.path);
    if (kind != 1 && !(kind == 2 && m && m->open)) return status_.notify(f.name + " of " + r.name + " is no longer where it was kept: " + f.path, 1);
    if (m && m->open) return m->open(r, f);
    if (docs_.open_file(f.path) && docs_.front_doc()) docs_.front_doc()->read_only = true;  // (what the run made, as it made it)
}

void RunsFeature::pin(size_t i) {
    const FeedRun* const at = row(i);
    if (!at) return;
    ++pending_;
    tasks_.job([this, proj = listed_, id = at->id, name = at->name, on = !at->pinned](std::stop_token) -> std::function<void()> {
        std::string why = "the project's state could not be opened";
        const std::shared_ptr<StateDb> db = project_runs_db(proj);
        const bool ok = db && run_pin(*db, id, on, &why);
        return [this, ok, why, name, on] {
            --pending_;
            if (!ok) return status_.notify(name + " could not be " + (on ? "pinned: " : "unpinned: ") + why, 1);
            refresh();
        };
    });
}

// ---- the files kept, cleaned up

void RunsFeature::clean_pick() {
    const std::string proj = root();
    if (proj.empty()) return status_.notify("No folder open", 1);
    ++pending_;
    tasks_.job([this, proj, most = limit()](std::stop_token) -> std::function<void()> {
        constexpr ResultsClean kAll[] = {ResultsClean::kStrays, ResultsClean::kOld, ResultsClean::kAll};
        constexpr const char* kSaid[] = {"Files of no run, or not written whole", "Files of runs that ended more than 30 days ago", "Files of all runs that are not pinned"};
        std::vector<std::string> items;
        std::vector<std::pair<ResultsClean, u64>> which;
        ResultsUse use;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj)) {
            use = results_use(*db, most);
            for (size_t i = 0; i < std::size(kAll); ++i) {
                const u64 bytes = results_cleanable(*db, kAll[i], static_cast<i64>(std::time(nullptr)));
                if (!bytes || (!which.empty() && which.back().second == bytes)) continue;  // (no more than the one before)
                which.emplace_back(kAll[i], bytes);
                items.push_back(std::string(kSaid[i]) + " (" + size_text(bytes) + ")");
            }
        }
        return [this, use, which, items = std::move(items)]() mutable {
            --pending_;
            if (which.empty())
                return status_.notify(use.kept ? "Nothing to delete: the " + size_text(use.kept) + " kept are pinned runs'. Unpin one first (p in the Runs tab)" : std::string("No files of finished runs are kept"));
            status_.choose("Delete which files?", std::move(items), [this, which](int i) {
                if (i >= 0 && static_cast<size_t>(i) < which.size()) clean(which[static_cast<size_t>(i)].first, which[static_cast<size_t>(i)].second);
            });
            status_.find_ask_footer("Finished runs keep " + size_text(use.kept + use.strays) + ", " + size_text(use.pinned) + " of it pinned");
        };
    });
}

void RunsFeature::clean(ResultsClean which, u64 bytes) {
    if (!status_.confirm("Delete " + size_text(bytes) + " of finished runs' files? The runs stay in the list, with their commands and the end of their output.", "Delete them")) return;
    ++pending_;
    tasks_.job([this, proj = root(), which](std::stop_token) -> std::function<void()> {
        std::string why;
        u64 gone = 0;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj)) gone = results_clean(*db, which, static_cast<i64>(std::time(nullptr)), &why);
        return [this, gone, why] {
            --pending_;
            status_.notify("Deleted " + size_text(gone) + " of finished runs' files" + (why.empty() ? "" : "; " + why), why.empty() ? 0 : 1);
            refresh();
        };
    });
}

// The run's command as it was, in the folder it ran in, as the task of that
// name if there is one still (its kind, its problems' patterns, its row in
// the Build tab): what ran, not what the task is now, which the Build tab
// runs.
void RunsFeature::again(size_t i) {
    const FeedRun* const at = row(i);
    if (!at) return;
    const FeedRun& r = *at;
    if (r.cmd.empty()) return status_.notify("The command of " + r.name + " was not kept with its run: start it where it was started from");
    if (const std::string tool = hardware_tool_in_shell(r.cmd); !tool.empty() && !status_.hardware_armed("run " + tool + " (" + r.name + ")")) return;
    BuildTask task;
    bool known = false;
    const std::vector<BuildTask> tasks = build_.build_tasks();
    for (const BuildTask& t : tasks)
        if (!known && t.name == r.name) task = t, known = true;
    std::string line = r.cmd;
    if (const KeptEnv had = r.maker.empty() ? kept_env_read(r.ask) : KeptEnv(); !had.vars.empty()) {
        std::vector<std::string> now;
        std::string said;
        const bool whole = kept_env_now(had, kept_env_of(tasks, had), &now, &said);
        if (!said.empty()) status_.notify((whole ? r.name + ": " : r.name + " cannot be run again as it was: ") + said, whole ? 0 : 1);
        if (!whole) return;
        line = command_with_values(line, now);
    }
    // (The project's own files say what it runs where blit's state is kept among them.)
    const std::string proj = listed_;
    task.name = r.name, task.cmd = line;
    task.foreign = task.foreign || (!is_remote(proj) && project_state(proj, "state.db").starts_with(proj + "/"));
    if (!build_.trusted_for(proj, task)) return;
    if (!r.maker.empty()) {  // (no command in a terminal: who ran it runs it again)
        const RunMaker* const m = finished_runs().maker(r.maker);
        if (!m || !m->again || r.ask.empty()) return status_.notify("What ran " + r.name + " was not kept with it: start it where it was started from");
        return m->again(FeedRun(r));
    }
    std::string plugins, host, there;
    const std::string dir = r.dir, tmp = private_tmp_on(dir), own = path_there(tmp);
    std::string cmd = feed_command_again(line, is_remote(dir) ? std::string() : tmp, &plugins);
    const auto go = [this, dir, cmd, task, known] {
        const bool here = panels_.panel_has_keyboard();
        if (known) build_.run_task(dir, cmd, task);
        else tasks_.run_command(dir, cmd, task.name);
        if (here) panels_.panel_focus(true);  // (its terminal opened: the keyboard stays in the list)
    };
    // (Tests': blit's modules that they run with, in its own folder there.)
    if (plugins.empty() || own.empty() || !plugins.starts_with(own + "/")) return go();
    if (split_remote(dir, &host, &there)) plugins = remote_path(host, plugins);
    tasks_.job_at(is_remote(dir), [this, plugins, go](std::stop_token) -> std::function<void()> {
        const bool ok = TestsFeature::plugins_write(plugins);
        return [this, plugins, go, ok] {
            if (!ok) return status_.notify("Not run again: blit's modules that run the tests could not be written in " + plugins, 1);
            go();
        };
    });
}

void RunsFeature::digest(const std::string& base) {
    const std::string proj = root();
    if (proj.empty()) return status_.notify("What changed: open a project folder first");
    if (throwaway_path(proj)) return status_.notify("Nothing is kept of the runs in a throwaway container");
    ++pending_;
    tasks_.job_at(is_remote(proj), [this, proj, base](std::stop_token) -> std::function<void()> {
        const GitHead h = git_head_read(proj);
        const std::shared_ptr<StateDb> db = project_runs_db(proj);
        if (!db) return [this] {
            --pending_;
            status_.notify("The project's state could not be opened", 1);
        };
        const std::string was = base.empty() ? feed_commit_before(feed_commits(*db), h.commit) : base;
        const FeedDigest d = feed_digest(h.commit, feed_metrics_of(*db, h.commit), feed_runs_of(*db, h.commit), was, was.empty() ? std::vector<FeedMetric>{} : feed_metrics_of(*db, was),
                                         was.empty() ? std::vector<FeedRun>{} : feed_runs_of(*db, was));
        std::string md = feed_digest_markdown(d);
        return [this, md = std::move(md)]() mutable {
            --pending_;
            panels_.open_page("What changed", std::move(md));
        };
    });
}

void RunsFeature::digest_pick() {
    const std::string proj = root();
    if (proj.empty()) return status_.notify("What changed: open a project folder first");
    tasks_.job_at(is_remote(proj), [this, proj](std::stop_token) -> std::function<void()> {
        std::vector<std::string> commits;
        std::vector<std::string> items;
        const std::string now = git_head_read(proj).commit;
        if (const std::shared_ptr<StateDb> db = project_runs_db(proj)) {
            for (const std::string& c : feed_commits(*db)) {
                if (c == now) continue;
                const std::vector<FeedRun> runs = feed_runs_of(*db, c);
                std::string item = c.substr(0, 10);
                if (!runs.empty()) item += "  " + (runs.back().branch.empty() ? std::string() : runs.back().branch + ", ") + std::to_string(runs.size()) + (runs.size() == 1 ? " run, " : " runs, ") + ago_text(static_cast<i64>(std::time(nullptr)) - runs.back().ended);
                commits.push_back(c);
                items.push_back(item);
            }
        }
        return [this, commits = std::move(commits), items = std::move(items)]() mutable {
            if (commits.empty()) return status_.notify("No other commit has runs or numbers kept yet");
            status_.choose("What changed since which commit?", std::move(items), [this, commits](int i) {
                if (i >= 0 && static_cast<size_t>(i) < commits.size()) digest(commits[static_cast<size_t>(i)]);
            });
        };
    });
}

std::string RunsFeature::heading() const { return kind_.empty() ? "Recent runs" : "Recent runs: " + kind_; }

std::string RunsFeature::use_words() const {
    if (!use_.kept && !use_.strays) return {};
    return size_text(use_.kept) + " of " + size_text(use_.limit) + " kept" + (use_.pinned ? ", " + size_text(use_.pinned) + " pinned" : std::string());
}

void RunsFeature::panel_draw(TextBox& box, bool focused, bool ui_names, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at) {
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows;
    if (listed_ != root() && !loading_) refresh();
    const bool some = rows_.size() != runs_->size();
    {
        const u32 c = put(box, font, 1, 0, heading(), ink::kHeading);
        if (c + 2 < cols) put(box, font, 1, c + 1, std::to_string(rows_.size()) + (some ? " of " + std::to_string(runs_->size()) : std::string()), ink::kMuted);
    }
    list_y_ = 2;
    if (!filter_.empty() && rows > 4) {
        put(box, font, 2, 0, "/", ink::kMuted);
        name_at(2, 2, filter_.text(), cols > 2 ? cols - 2 : 1, ink::kAccent);
        list_y_ = 3;
    }
    const std::string used = use_words();
    // (Under them: what is kept, and the keys, on as many rows as there is room for.)
    const u32 keys_rows = rows > 16 ? 3 : rows > 12 ? 2 : 1, under = keys_rows + (rows > 8 && !used.empty() ? 1 : 0);
    body_ = rows > list_y_ + under ? rows - list_y_ - under : 0;
    if (rows_.empty() && rows > 3) {
        u32 y = list_y_;
        const std::string why = loading_ ? std::string("Reading\xE2\x80\xA6")
                                : some   ? "No run is both of this kind and passes the filter. / changes the filter, t the kind."
                                         : std::string("No runs kept yet: builds, flashes, simulations, benchmarks, tests, sweeps, MPI runs, checks and profiles are listed here as they end.");
        for (const std::string& line : wrap_words(why, cols))
            if (y < rows - 1) put(box, font, y++, 0, line, ink::kMuted);
    }
    if (sel_ >= rows_.size()) sel_ = rows_.empty() ? 0 : static_cast<u32>(rows_.size() - 1);
    if (sel_ < top_) top_ = sel_;
    if (body_ && sel_ >= top_ + body_) top_ = sel_ - body_ + 1;
    // Columns words take: in the UI typeface fewer than they have characters.
    UiPaint* const ui = ui_names ? frame_.painter() : nullptr;
    const auto taken = [&](const std::string& s) { return ui ? static_cast<u32>((ui->text_w(s, 13) + font.cell_w() - 1) / font.cell_w()) : width_of(s); };
    // The kinds' column is as wide as the longest one listed.
    std::vector<std::string> kinds;
    u32 x = 0;
    for (size_t i = 0; i < rows_.size(); ++i)
        if (const std::string& k = row(i)->kind; std::ranges::find(kinds, k) == kinds.end()) kinds.push_back(k), x = std::max(x, 2 + taken(k) + 1);
    // On the right: how long, its commit, when; less of it until the names on
    // show are whole beside it, the least of it if none are.
    const i64 now = static_cast<i64>(std::time(nullptr));
    const auto right_of = [&](const FeedRun& f, int less) {
        const std::string dot = " \xC2\xB7 ", ago = ago_text(now - f.ended);
        if (less == 2) return f.pinned ? std::string("pinned") : ago;
        return (f.pinned ? "pinned" + dot : std::string()) + time_text(f.seconds * 1e9) + (less || f.commit.empty() ? std::string() : dot + f.commit.substr(0, 7)) + dot + ago;
    };
    int less = 0;
    for (u32 r = 0; r < body_ && top_ + r < rows_.size() && less < 2; ++r) {
        const FeedRun& f = *row(top_ + r);
        while (less < 2 && (x + taken(f.name) + 1 + taken(right_of(f, less)) > cols || width_of(right_of(f, less)) * 2 >= cols)) ++less;
    }
    for (u32 r = 0; r < body_ && top_ + r < rows_.size(); ++r) {
        const FeedRun& f = *row(top_ + r);
        const u32 y = list_y_ + r;
        put(box, font, y, 0, mark_of(f), f.stopped ? ink::kMuted : f.status == 0 ? ink::kAdded : ink::kError);
        name_at(y, 2, f.kind, x - 2, ink::kMuted);
        // (Written in cells, which are set flush at the row's end in the UI typeface.)
        std::string right = right_of(f, less);
        if (cols < x + 10 + 1 + taken(right) || width_of(right) * 2 >= cols) right.clear();
        const u32 rw = right.empty() ? 0 : taken(right) + 1;
        name_at(y, x, f.name, cols > x + rw ? cols - x - rw : 1, f.status != 0 && !f.stopped ? ink::kError : ink::kText);
        if (rw) put(box, font, y, cols - width_of(right), right, ink::kMuted);
        if (top_ + r == sel_) {
            if (focused) box.select_row(y);
            else
                for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
        }
    }
    if (under > keys_rows) put(box, font, rows - under, 0, fit_text(used, cols), use_.over() ? ink::kWarning : ink::kMuted);
    // (Those of the run chosen: its files only where it has some.)
    const FeedRun* const on = row(sel_);
    std::vector<Hint> keys = {{"Enter", "open"}, {"/", "filter"}, {"t", "kind"}, {"R", "again"}};
    if (on && on->files) keys.emplace_back("o", "files");
    if (use_.kept || use_.strays) keys.emplace_back("X", "clean up");
    keys.emplace_back("p", on && on->pinned ? "unpin" : "pin");
    keys.emplace_back("d", "what changed");
    keys.emplace_back("D", "since\xE2\x80\xA6");
    if (rows > 3) {
        std::span<const Hint> left = keys;
        for (u32 r = keys_rows; r > 0 && !left.empty(); --r) {
            const std::vector<Hint> fit = fit_hints(left, cols, font);
            put_hints(box, font, rows - r, 0, fit);
            left = left.subspan(fit.size());
        }
    }
}

bool RunsFeature::panel_key(const SDL_KeyboardEvent& k) {
    if (k.mod & kPrimaryMod) return false;
    const u32 n = static_cast<u32>(rows_.size());
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    switch (k.key) {
        case SDLK_UP: sel_ = n ? (sel_ + n - 1) % n : 0; break;
        case SDLK_DOWN: sel_ = n ? (sel_ + 1) % n : 0; break;
        case SDLK_PAGEUP: sel_ = sel_ > std::max(1u, body_) ? sel_ - std::max(1u, body_) : 0; break;
        case SDLK_PAGEDOWN: sel_ = n ? std::min(n - 1, sel_ + std::max(1u, body_)) : 0; break;
        case SDLK_HOME: sel_ = 0; break;
        case SDLK_END: sel_ = n ? n - 1 : 0; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: open(sel_); break;
        case SDLK_D:
            if (shift) digest_pick();
            else digest();
            break;
        case SDLK_T: kind_pick(); break;  // (k goes up, in every list of the panel)
        case SDLK_SLASH: filter_ask(filter_.text()); break;
        case SDLK_O: open_results(sel_); break;
        case SDLK_P: pin(sel_); break;
        case SDLK_X:
            if (!shift) return false;
            clean_pick();
            break;
        case SDLK_R:
            if (shift) again(sel_);
            else refresh();
            break;
        default: return false;
    }
    ++gen_;
    status_.redraw();
    return true;
}

void RunsFeature::panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    if (b.button != SDL_BUTTON_LEFT || row < static_cast<int>(list_y_) || static_cast<u32>(row) - list_y_ >= body_) return;
    const u32 i = top_ + (static_cast<u32>(row) - list_y_);
    if (i >= rows_.size()) return;
    sel_ = i;
    if (b.clicks >= 2) open(i);  // (twice: it opens)
    ++gen_;
    status_.redraw();
}

std::string RunsFeature::dump(const std::string& what) {
    if (what == "panel") return heading() + " " + std::to_string(rows_.size()) + " of " + std::to_string(runs_->size()) + (filter_.empty() ? "" : " / " + filter_.text()) + " | " + use_words();
    std::string out;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const FeedRun& r = *row(i);
        out += (out.empty() ? "" : " | ") + r.kind + " " + r.name + " " + r.summary + (r.pinned ? " (pinned)" : "");
    }
    return out.empty() ? (loading_ ? std::string("reading") : std::string("none")) : out;
}

}  // namespace blit
