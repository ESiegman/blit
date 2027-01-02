// "Git: Build and test two versions in copies…": a base (a commit, a branch,
// a tag) and a candidate (the files as they are, or another commit), each in
// a tree of its own (disposable.hpp), built and tested there one after the
// other (comparerun.hpp). The checkout is only read: it can be worked in
// meanwhile. The Comparison tab shows how far it is and how each ended; what
// was made stays until it is taken away there.
#include "appcomparerun.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <thread>
#include <utility>
#include <vector>

#include "apprevision.hpp"
#include "comparerun.hpp"
#include "disposable.hpp"
#include "doc.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "json.hpp"
#include "look.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kKeptMost = 8;  // runs whose copies may lie about, before one more is begun

std::string ago(i64 at) {
    const i64 s = std::max<i64>(0, static_cast<i64>(std::time(nullptr)) - at);
    if (s < 90) return "just now";
    if (s < 5400) return std::to_string((s + 30) / 60) + " minutes ago";
    if (s < 129600) return std::to_string((s + 1800) / 3600) + " hours ago";
    return std::to_string((s + 43200) / 86400) + " days ago";
}

std::string version_said(const TreeInput& t) { return t.rev.empty() ? "the files as they are" : t.rev.substr(0, 10); }

// What makes the run again, for Recent runs: the commits by their hashes.
std::string asked_json(const std::string& top, const SidesAsk& a, const std::vector<std::string>& commits) {
    json::Writer w;
    w.begin_object().member("v", 1).member("top", top).member("dir", a.dir).key("sides").begin_array();
    for (size_t i = 0; i < a.sides.size(); ++i) w.begin_object().member("name", a.sides[i].name).member("rev", commits[i].empty() ? a.sides[i].rev : commits[i]).end_object();
    w.end_array().key("steps").begin_array();
    for (const SideStep& s : a.steps) w.begin_object().member("test", s.test).member("command", s.command).end_object();
    w.end_array().end_object();
    return std::move(w.out);
}

}  // namespace

struct CompareRunFeature::Asked {
    std::string top;
    SidesAsk ask;
    std::vector<std::string> commits = {"", ""};  // what each was as it was chosen ("": the files as they are)
    std::string was, now;                         // the two, as they were chosen
};

struct CompareRunFeature::Data {
    u64 tab = 0;
    // What the tab shows.
    DisposableRecord record;
    SidesAsk ask;
    SidesState state;
    std::vector<std::string> logs;
    // The one that goes on.
    bool busy = false;
    std::string running;  // (its id, once it has one)
    std::string doing;
    std::stop_source work;
    RunHandle kept;
};

CompareRunFeature::CompareRunFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), d_(std::make_unique<Data>()) {
    finished_runs().maker("comparison", {.again = [this](const FeedRun& r) { rerun(r); }});
}
CompareRunFeature::~CompareRunFeature() = default;

bool CompareRunFeature::free() {
    if (!d_->busy) return true;
    status_.notify_act("Two versions are being built already: " + d_->doing, 0, "Stop it", [this] { stop(); });
    return false;
}

void CompareRunFeature::stop() {
    if (!d_->busy) return status_.notify("No two versions are being built");
    d_->work.request_stop();
}

// ---- what to compare

void CompareRunFeature::pick() {
    if (!free()) return;
    const GitStatus* st = repo_.git_status_known();
    const std::string top = repo_.git_summary().root;
    std::string host, there;
    if (!st || top.empty()) return status_.notify("Not in a git repository");
    if (split_remote(top, &host, &there)) return status_.notify("Two versions are built on this machine only, and " + there + " is on " + host);
    if (fs_kind(top + "/.git") == 0) return status_.notify("Two versions are copied out of a git repository, and this one is Jujutsu's alone");
    if (st->head_full.empty()) return status_.notify("There is no commit yet to compare with");
    auto a = std::make_shared<Asked>();
    a->top = full_path(top);
    if (const std::string* open = workspace_.open_folder(); open && full_path(*open).starts_with(a->top + "/")) a->ask.dir = full_path(*open).substr(a->top.size() + 1);
    RevisionAsk base;
    base.prompt = "Build and test which version, as the base";
    base.wants.for_git = base.wants.current = true;
    base.chose = [this, a](const std::string& chosen) { named(chosen, [this, a](const std::string& rev, const std::string& commit) {
        a->ask.sides = {{.name = "base", .rev = rev}, {.name = "candidate"}};
        a->commits[0] = commit, a->was = rev;
        status_.choose("Against it", {"The files as they are now", "Another commit, branch or tag\xE2\x80\xA6"}, [this, a](int i) {
            if (i == 0) return a->now = "the files as they are", commands(a);
            if (i != 1) return;
            RevisionAsk other;
            other.prompt = "Against which version";
            other.wants.for_git = other.wants.current = true;
            other.chose = [this, a](const std::string& to) {
                named(to, [this, a](const std::string& name, const std::string& hash) { a->ask.sides[1].rev = a->now = name, a->commits[1] = hash, commands(a); });
            };
            repo_.git_choose(std::move(other));
        });
    }); };
    repo_.git_choose(std::move(base));
}

// A version by the name it was chosen by (a whole hash: its start), and its commit.
void CompareRunFeature::named(const std::string& rev, std::function<void(const std::string& name, const std::string& commit)> then) {
    repo_.git_ask({"rev-parse", "--verify", "--quiet", "--end-of-options", rev + "^{commit}"}, "Find the commit", [this, rev, then = std::move(then)](bool ok, const std::string& text) {
        const std::string commit(str_trim(text));
        if (!ok || commit.size() < 40) return status_.notify("Git knows no commit called " + rev, 1);
        then(rev == commit ? commit.substr(0, 10) : rev, commit);
    });
}

// The two commands, from the last run there was here, or the project's files.
void CompareRunFeature::commands(const std::shared_ptr<Asked>& a) {
    tasks_.job([this, a](std::stop_token) -> std::function<void()> {
        SidesCommands c = sides_commands(a->top + (a->ask.dir.empty() ? "" : "/" + a->ask.dir));
        for (const DisposableRecord& r : disposables(disposable_dir())) {
            SidesAsk was;
            SidesState s;
            if (r.top != a->top || !sides_read(r, &was, &s) || was.dir != a->ask.dir || was.steps.empty()) continue;
            c = {};
            for (const SideStep& step : was.steps) (step.test ? c.test : c.build) = step.command;
            break;
        }
        return [this, a, c] {
            status_.ask("Build each with (empty: no build)", c.build, [this, a, c](const std::string& typed) -> std::string {
                a->ask.steps.clear();
                if (const std::string build(str_trim(typed)); !build.empty()) a->ask.steps.push_back({.command = build});
                status_.ask("Test each with (empty: no tests)", c.test, [this, a](const std::string& line) -> std::string {
                    const std::string test(str_trim(line));
                    if (test.empty() && a->ask.steps.empty()) return "There is nothing to build or to test";
                    if (!test.empty()) a->ask.steps.push_back({.test = true, .command = test});
                    begin(a);
                    return {};
                });
                return {};
            });
        };
    });
}

void CompareRunFeature::rerun(const FeedRun& r) {
    if (!free()) return;
    json::Doc ask;
    if (!ask.parse(r.ask) || ask.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was made was kept by another blit: start it with \"Git: Build and test two versions in copies\xE2\x80\xA6\"", 1);
    auto a = std::make_shared<Asked>();
    a->top = ask.root()["top"].str(), a->ask.dir = ask.root()["dir"].str();
    for (const json::Value t : ask.root()["sides"]) a->ask.sides.push_back({.name = std::string(t["name"].str()), .rev = std::string(t["rev"].str())});
    for (const json::Value s : ask.root()["steps"]) a->ask.steps.push_back({.test = s["test"].boolean(), .command = std::string(s["command"].str())});
    if (a->ask.sides.size() != 2) return;
    a->was = version_said(a->ask.sides[0]), a->now = version_said(a->ask.sides[1]);
    begin(a);
}

// ---- the run

void CompareRunFeature::begin(const std::shared_ptr<Asked>& a) {
    if (!free()) return;
    std::string runs;
    for (const SideStep& s : a->ask.steps) runs += (runs.empty() ? "" : "\n") + s.command;
    if (!build_.trusted_to_run(a->top, "What builds and tests it", runs, "this project's own code")) return;
    Data& d = *d_;
    const std::string what = a->was + " and " + a->now;
    a->ask.blit = program_path();
    d.busy = true, d.running.clear(), d.doing = "getting ready";
    FeedRun feed;
    feed.kind = "check", feed.maker = "comparison", feed.name = "Two versions: " + what, feed.cmd = runs;
    feed.dir = a->top + (a->ask.dir.empty() ? "" : "/" + a->ask.dir), feed.ask = asked_json(a->top, a->ask, a->commits);
    d.kept = finished_runs().begin(feed.dir, feed);
    JobFacts facts{.name = "Building and testing " + what, .kind = "check"};
    facts.progress = [this] { return d_->doing; };
    d.work = tasks_.telling_job(std::move(facts), [this, a, what](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        std::string why;
        SidesState last;
        DisposableRecord record;
        const std::string in = disposable_dir();
        size_t lying = 0;
        for (const DisposableRecord& r : disposables(in)) lying += !r.running;
        const bool many = lying >= kKeptMost;
        if (const std::shared_ptr<Disposable> run = many ? nullptr : Disposable::make(in, a->top, what, &why)) {
            // (The project's own environment, once its tools have said it.)
            const std::string dir = a->top + (a->ask.dir.empty() ? "" : "/" + a->ask.dir);
            ProjectEnv env = project_env(dir);
            while (!env.ready && !stop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(50)), env = project_env(dir);
            SidesAsk ask = a->ask;
            ask.env = env.vars;
            last = sides_run(*run, ask, stop, [&](const SidesState& s) {
                tell([this, s, ask, r = run->record()] {
                    d_->doing = s.doing.empty() ? "done" : s.doing;
                    const bool first = d_->running.empty();
                    d_->running = r.id;
                    if (!first && d_->record.id != r.id) return;  // (another is looked at)
                    d_->record = r, d_->record.running = true, d_->ask = ask, d_->state = s;
                    if (first) open();
                    if (d_->tab && panels_.tab_open(d_->tab)) fill();
                });
            });
            record = run->record();
        }
        return [this, why, last, many, record] {
            Data& now = *d_;
            now.busy = false;
            const bool stopped = last.stopped, well = last.why.empty() && !last.sides.empty() && std::ranges::all_of(last.sides, [](const SideRun& s) { return s.end == SideEnd::kWell; });
            const std::string said = many ? "The copies of " + std::to_string(kKeptMost) + " earlier comparisons are still there: take some away first" : !why.empty() ? "The two versions were not built: " + why : sides_sum(last);
            if (const RunHandle kept = std::exchange(now.kept, nullptr)) {
                kept->run.status = well ? 0 : 1, kept->run.stopped = stopped, kept->run.summary = said;
                if (!record.id.empty()) kept->run.log = sides_page(record, now.record.id == record.id ? now.ask : SidesAsk{}, last).text;
                finished_runs().end(kept);
            }
            if (now.record.id == record.id && !record.id.empty()) {
                now.record = record, now.record.running = false, now.state = last;
                if (now.tab && panels_.tab_open(now.tab)) fill();
            }
            if (many) return status_.notify_act(said, 1, "Show them", [this] { kept(); });
            if (record.id.empty()) return status_.notify(said, 1);
            if (stopped) return status_.notify("Building the two versions was stopped");
            if (now.tab && panels_.tab_in_front(now.tab) && now.record.id == record.id) return status_.notify(said, well ? 0 : 1);
            status_.notify_act(said, well ? 0 : 1, "Show", [this, id = record.id] { show(id); });
        };
    });
}

// ---- the earlier ones

void CompareRunFeature::kept() {
    tasks_.job([this](std::stop_token) -> std::function<void()> {
        return [this, all = disposables(disposable_dir())] {
            if (all.empty()) return status_.notify("No copies are kept: \"Git: Build and test two versions in copies\xE2\x80\xA6\" makes them");
            std::vector<std::string> rows;
            for (const DisposableRecord& r : all) {
                SidesAsk a;
                SidesState s;
                std::string row = r.what.empty() ? r.id : r.what;
                row += "  \xC2\xB7 " + std::string(path_base(r.top)) + ", " + ago(r.made);
                if (r.newer) row += "  \xC2\xB7 made by a later blit";
                else if (sides_read(r, &a, &s)) row += "  \xC2\xB7 " + (s.over ? sides_sum(s) : "still going on");
                rows.push_back(std::move(row));
            }
            status_.choose("Show which comparison", std::move(rows), [this, all](int i) {
                if (i >= 0 && static_cast<size_t>(i) < all.size()) show(all[static_cast<size_t>(i)].id);
            });
        };
    });
}

void CompareRunFeature::show(const std::string& id) {
    tasks_.job([this, id](std::stop_token) -> std::function<void()> {
        DisposableRecord found;
        SidesAsk ask;
        SidesState state;
        for (DisposableRecord& r : disposables(disposable_dir()))
            if (r.id == id) found = std::move(r);
        const bool read = sides_read(found, &ask, &state);
        return [this, found = std::move(found), ask = std::move(ask), state = std::move(state), read] {
            if (found.id.empty()) return status_.notify("Its copies are gone");
            if (found.newer) return status_.notify(found.folder + " was made by a later blit, which can show it and take it away", 1);
            if (!read) return clean(found.id);  // (not a comparison's, or one that ended before it wrote anything)
            d_->record = found, d_->ask = ask, d_->state = state;
            open();
            fill();
        };
    });
}

void CompareRunFeature::clean(const std::string& id) {
    if (!status_.confirm("Take the copies of this comparison away?\n\nThe two copies of the sources, what was built in them and their outputs go. The project itself is not touched.", "Take away")) return;
    tasks_.job([this, id](std::stop_token) -> std::function<void()> {
        std::string why;
        const bool ok = disposable_clean(disposable_dir(), id, &why);
        return [this, id, ok, why] {
            if (!ok) return status_.notify(why, 1);
            status_.notify("The comparison's copies are gone");
            if (d_->record.id != id) return;
            d_->record = {}, d_->logs.clear();
            if (d_->tab && panels_.tab_open(d_->tab)) panels_.view_fill(d_->tab, "Its copies were taken away.", {}, {}, 0, 0);
        };
    });
}

// ---- the tab

void CompareRunFeature::open() {
    if (Doc* t = panels_.view_open(&d_->tab, "Comparison")) {
        t->style_bits[1] = kInkAdded << kCellInkShift;
        t->style_bits[2] = kInkDiagnostic << kCellInkShift;
    }
}

void CompareRunFeature::fill() {
    Data& d = *d_;
    SidesPage p = sides_page(d.record, d.ask, d.state);
    d.logs = std::move(p.logs);
    panels_.view_fill(d.tab, std::move(p.text), std::move(p.off), std::move(p.style), -1, 0);
}

bool CompareRunFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if (!d.tab || d.record.id.empty() || !panels_.tab_in_front(d.tab) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER, going = d.busy && d.running == d.record.id;
    if (!enter && k.key != SDLK_X && k.key != SDLK_R && k.key != SDLK_D) return false;
    if (!panels_.view_keys()) return false;
    panels_.key_taken();
    if (enter) {
        const i64 line = panels_.tab_cursor_line(d.tab);
        if (line >= 0 && static_cast<size_t>(line) < d.logs.size() && !d.logs[static_cast<size_t>(line)].empty()) docs_.open_file(d.logs[static_cast<size_t>(line)], true);
        return true;
    }
    if (k.key == SDLK_X) {
        if (going) stop();
        return true;
    }
    if (going) return status_.notify("It is still going on: x stops it"), true;
    if (k.key == SDLK_D) return clean(d.record.id), true;
    if (!free()) return true;
    auto a = std::make_shared<Asked>();
    a->top = d.record.top, a->ask = d.ask;
    // (The commits it was made of, whatever has moved since.)
    for (TreeInput& t : a->ask.sides)
        if (const DisposableTree* made = d.record.tree(t.name); made && !made->working() && !made->commit.empty()) t.rev = made->commit;
    if (a->ask.sides.size() != 2) return status_.notify("Nothing was copied in it: start another"), true;
    a->was = version_said(a->ask.sides[0]), a->now = version_said(a->ask.sides[1]);
    begin(a);
    return true;
}

std::string CompareRunFeature::dump() {
    if (!d_->tab || !panels_.tab_open(d_->tab)) return "no comparison tab";
    std::string out = panels_.tab_text(d_->tab);
    std::ranges::replace(out, '\n', '|');
    return out;
}

}  // namespace blit
