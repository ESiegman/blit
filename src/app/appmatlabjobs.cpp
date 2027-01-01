// The "MATLAB jobs" tab: matlabparallel.hpp's page of what blit's MATLAB
// says of its pool and of a cluster profile's jobs, and what the keys do to
// the row the cursor is on. MATLAB answers only at its prompt, so it is
// asked again only while it is idle there; what the pool's workers take of
// the machine is read from the machine itself, and goes on while it runs.
#include "appmatlabjobs.hpp"

#include <algorithm>
#include <ctime>
#include <utility>

#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "matlabparallel.hpp"
#include "missing.hpp"
#include "mltbx.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kSecond = 1'000'000'000;
constexpr u64 kLoadNs = 2 * kSecond;  // (the workers' load, while the tab is on show)

std::string one_line(std::string_view s) {
    s = str_trim(s);
    return std::string(str_trim(s.substr(0, s.find('\n'))));
}

}  // namespace

enum class MatlabJobsFeature::Do : u8 { kLog, kResults, kCancel, kDelete, kAgain };

struct MatlabJobsFeature::Ui {
    u64 tab = 0;
    MlParallel now;
    std::string profile;  // the one chosen ("": MATLAB's default)
    std::string running;  // what MATLAB was running when last looked at
    MlJobsPage page;
    bool asked = false, again = false;
    bool sees = false, sees_first = false;  // (the workers' machine being asked; not asked before)
    std::vector<std::function<void()>> then;
    u64 due_ns = 0, load_due_ns = 0, load_ns = 0;
    std::map<i64, MlUsed> used;
    i64 placed = -1;  // the line the cursor was put on last
    i64 wanted = 0;   // the job just sent, to put it on
    i64 cancelled = 0;  // the one the user just cancelled: its end is no news
};

MatlabJobsFeature::MatlabJobsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, InputAccess& input, MatlabAccess& matlab)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), input_(input), matlab_(matlab), ui_(std::make_shared<Ui>()) {}
MatlabJobsFeature::~MatlabJobsFeature() = default;

std::string MatlabJobsFeature::here(const std::string& path) const {
    std::string host, there;
    if (path.find("://") != std::string::npos || !split_remote(workspace_.build_root(), &host, &there)) return path;
    return remote_prefix(host) + path;
}

void MatlabJobsFeature::open() {
    input_.keys_to_main(false);
    const u64 had = ui_->tab && panels_.tab_open(ui_->tab) ? ui_->tab : 0;
    if (Doc* d = panels_.view_open(&ui_->tab, "MATLAB jobs")) d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    if (ui_->tab != had) ui_->placed = panels_.tab_cursor_line(ui_->tab), ui_->page = {};
    look();
    fill();
}

std::string MatlabJobsFeature::dump() const {
    std::string out = ui_->tab ? panels_.tab_text(ui_->tab) : std::string();
    std::ranges::replace(out, '\n', '|');
    return out;
}

// Something went wrong that the user asked for: a product it takes that is
// not installed offered with it.
void MatlabJobsFeature::failed(const std::string& what, const std::string& why) {
    for (const std::string& p : matlab_missing_products(why)) missing_note("matlab:" + p, "");
    status_.notify(what + ": " + one_line(why), 1, why);
}

// ---------------------------------------------------------------- asked

void MatlabJobsFeature::look(std::function<void()> then) {
    Ui& u = *ui_;
    if (then) u.then.push_back(std::move(then));
    if (u.asked) {  // (what has changed since: asked once more)
        u.again = true;
        return;
    }
    u.asked = true;
    // (The jobs known whole are of the profile shown: another's are all to be told.)
    const bool same = u.profile.empty() || u.profile == u.now.profile;
    matlab_.matlab_question("parallel", {u.profile, same ? matlab_parallel_known(u.now) : std::string()},
                            [this](const std::string& json, const std::string& why) { answered(json, why); });
}

void MatlabJobsFeature::answered(const std::string& json, const std::string& why) {
    Ui& u = *ui_;
    u.asked = false;
    u.due_ns = now_ns() + every_ns();
    if (!why.empty()) {
        u.again = false;
        u.then.clear();
        if (why != "interrupted") failed("MATLAB's pool and jobs", why);
        return fill();
    }
    MlParallel now;
    if (!matlab_parallel_read(json, u.now, &now)) {
        u.then.clear();
        return status_.notify("MATLAB's pool and jobs: its answer could not be read", 1);
    }
    if (!now.missing.empty() && !now.unlicensed) missing_note("matlab:" + now.missing, "");
    for (const MlJob& j : matlab_jobs_ended(u.now, now)) {
        if (j.id == u.cancelled) continue;
        const std::string name = "Batch job " + std::to_string(j.id) + (j.name.empty() ? "" : " (" + j.name + ")");
        std::string said = name + (j.went_wrong() ? " failed" : " has finished");
        if (!j.failures.empty()) said += ": " + one_line(j.failures[0].error);
        if (u.tab && panels_.tab_in_front(u.tab)) status_.notify(said, j.went_wrong() ? 1 : 0);
        else status_.notify_act(said, j.went_wrong() ? 1 : 0, "Show", [this] { open(); });
    }
    // (The load stays with its worker until it is measured again.)
    for (MlWorker& w : now.pool.list)
        for (const MlWorker& had : u.now.pool.list)
            if (had.pid == w.pid && had.host == w.host) w.cpu = had.cpu, w.rss_kb = had.rss_kb;
    u.now = std::move(now);
    u.due_ns = now_ns() + every_ns();
    fill();
    look_at_workers();
    if (std::exchange(u.again, false)) return look();
    for (const auto& t : std::exchange(u.then, {})) t();
}

// What the workers' processes take, asked of MATLAB's machine: twice at
// first, half a second apart, as a load is between two looks.
void MatlabJobsFeature::look_at_workers() {
    Ui& u = *ui_;
    if (u.sees || !u.now.pool.here || !u.tab || !panels_.on_show(u.tab)) return;
    const std::string script = worker_use_script(u.now.pool.list);
    if (script.empty()) return;
    std::string host, there;
    split_remote(workspace_.build_root(), &host, &there);
    u.sees = true;
    tasks_.host_run(host, {"/bin/sh", "-c", script}, {}, [this, ui = ui_](int, const std::string& out, const std::string&) {
        const u64 at = now_ns();
        std::map<i64, MlUsed> used = worker_use_read(out);
        const bool first = ui->used.empty();
        worker_use_take(&ui->now.pool.list, ui->used, used, static_cast<double>(at - ui->load_ns) * 1e-9);
        ui->used = std::move(used);
        ui->load_ns = at;
        ui->load_due_ns = at + (first ? kSecond / 2 : kLoadNs);
        ui->sees = false;
        fill();
    });
}

// Whether what was last heard is going to change: work under way.
bool MatlabJobsFeature::followed() const {
    return std::ranges::any_of(ui_->now.jobs, [](const MlJob& j) { return j.state == "queued" || j.state == "running"; });
}

// (The tab on show: every 3 seconds while something goes on, else 15; not on show, only for a job to end.)
u64 MatlabJobsFeature::every_ns() const {
    const bool shown = ui_->tab && panels_.on_show(ui_->tab);
    return shown && (followed() || !ui_->now.pool.calls.empty() || ui_->now.pool.busy > 0) ? 3 * kSecond : 15 * kSecond;
}

void MatlabJobsFeature::tick() {
    Ui& u = *ui_;
    if (!u.now.heard && !u.asked) return;
    const bool shown = u.tab && panels_.on_show(u.tab);
    if (std::string r = matlab_.matlab_running(); r != u.running) {
        u.running = std::move(r);
        if (u.running.empty()) u.due_ns = 0;  // (what it ran may have started a pool, or a job)
        if (shown) fill();
    }
    if (u.asked) return;
    const u64 now = now_ns();
    if (shown && now >= u.load_due_ns) look_at_workers();
    if ((shown || followed()) && now >= u.due_ns && matlab_.matlab_idle()) look();
}

int MatlabJobsFeature::wait_ms() const {
    const Ui& u = *ui_;
    if (!u.now.heard) return -1;
    const bool shown = u.tab && panels_.on_show(u.tab);
    const u64 now = now_ns();
    u64 at = ~0ull;
    if (shown && !u.sees && u.now.pool.here && !u.now.pool.list.empty()) at = u.load_due_ns;
    if (!u.asked && (shown || followed()) && matlab_.matlab_idle()) at = std::min(at, u.due_ns);
    if (at == ~0ull) return -1;
    return at <= now ? 0 : static_cast<int>((at - now) / 1'000'000 + 1);
}

void MatlabJobsFeature::fill() {
    Ui& u = *ui_;
    if (!u.tab || !panels_.tab_open(u.tab)) return;
    const i64 at = panels_.tab_cursor_line(u.tab);
    // (The cursor stays on its job as others come above it; until it is moved, on the newest.)
    MlJobsPage::Row on;
    if (at >= 0 && at != u.placed && static_cast<size_t>(at) < u.page.rows.size()) on = u.page.rows[static_cast<size_t>(at)];
    if (u.wanted && u.now.job(u.wanted)) on = {MlJobsPage::Row::kJob, std::exchange(u.wanted, 0), 0};
    MlJobsPage p = matlab_jobs_page(u.now, matlab_.matlab_running(), u.asked, std::time(nullptr));
    i64 line = -1;
    using Row = MlJobsPage::Row;
    for (size_t i = 0; i < p.rows.size() && line < 0; ++i) {
        const Row& r = p.rows[i];
        if (on.kind == Row::kNone ? r.kind == Row::kJob : r.kind == on.kind && r.job == on.job && r.task == on.task) line = static_cast<i64>(i);
    }
    if (on.kind == Row::kNone && line >= 0 && (at < 0 || at == u.placed)) u.placed = line;
    else if (on.kind == Row::kPool || (on.kind == Row::kNone && at != u.placed)) line = std::min<i64>(at, static_cast<i64>(p.rows.size()) - 1);  // (the pool's rows: where it was)
    if (line < 0) line = at;
    const bool same = p.text == u.page.text && line == at && !panels_.tab_text(u.tab).empty();
    u.page.rows = p.rows;
    if (same) return;
    u.page.text = p.text;
    panels_.view_fill(u.tab, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
    status_.redraw();
}

// ---------------------------------------------------------------- keys

bool MatlabJobsFeature::key(const SDL_KeyboardEvent& k) {
    Ui& u = *ui_;
    if (!u.tab || !panels_.tab_in_front(u.tab) || !panels_.view_keys()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    const i64 at = panels_.tab_cursor_line(u.tab);
    MlJobsPage::Row r;
    if (at >= 0 && static_cast<size_t>(at) < u.page.rows.size()) r = u.page.rows[static_cast<size_t>(at)];
    const auto job = [&](Do what) {
        if (r.job) ask(r.job, what);
        else status_.notify("The cursor is on no batch job", 1);
    };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: act(); break;
        case SDLK_C: job(Do::kLog); break;
        case SDLK_O: job(Do::kResults); break;
        case SDLK_X: job(Do::kCancel); break;
        case SDLK_D: job(Do::kDelete); break;
        case SDLK_B: {
            const std::string root = workspace_.build_root();
            status_.ask_file("Send a MATLAB file (.m) as a batch job", (root.empty() ? workspace_.default_workdir() : root) + "/", [this](const std::string& file) -> std::string {
                std::string source;
                if (file.empty()) return {};
                if (!file.ends_with(".m") || !fs_read(file, &source, 16u << 20)) return "Send a batch job: a MATLAB script or function (.m), not " + file;
                send_file(file, source);
                return {};
            });
            break;
        }
        case SDLK_S: pool(); break;
        case SDLK_P:
            profile_pick("Batch jobs of the cluster profile", true, [this](const std::string& p) {
                ui_->profile = p;
                look();
                fill();
            });
            break;
        case SDLK_R:
            look();
            fill();
            break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

// Enter: a failed task's line; what a job can do; the pool started or stopped.
void MatlabJobsFeature::act() {
    using Row = MlJobsPage::Row;
    const i64 at = panels_.tab_cursor_line(ui_->tab);
    if (at < 0 || static_cast<size_t>(at) >= ui_->page.rows.size()) return;
    const Row r = ui_->page.rows[static_cast<size_t>(at)];
    if (r.kind == Row::kPool) return pool();
    const MlJob* j = r.job ? ui_->now.job(r.job) : nullptr;
    if (!j) return;
    if (r.kind == Row::kTask) {
        const auto t = std::ranges::find(j->failures, r.task, &MlTask::id);
        if (t != j->failures.end()) go_to_error(*t);
        return;
    }
    std::vector<std::pair<std::string, Do>> can;
    can.emplace_back("Show what it printed", Do::kLog);
    if (j->over()) {
        can.emplace_back("Open its results", Do::kResults);
        can.emplace_back("Run it again, as a new job", Do::kAgain);
    } else {
        can.emplace_back("Cancel it", Do::kCancel);
    }
    can.emplace_back("Delete it, with its results", Do::kDelete);
    std::vector<std::string> items;
    for (const auto& c : can) items.push_back(c.first);
    status_.choose("Batch job " + std::to_string(j->id) + " " + j->name, std::move(items), [this, can, id = j->id](int i) {
        if (i >= 0 && static_cast<size_t>(i) < can.size()) ask(id, can[static_cast<size_t>(i)].second);
    });
}

void MatlabJobsFeature::ask(i64 job, Do what) {
    const MlJob* j = ui_->now.job(job);
    if (!j) return;
    const std::string id = std::to_string(job), name = "Batch job " + id;
    if (what == Do::kResults && !j->over()) return status_.notify(name + " is " + j->state + ": it has no results yet", 1);
    if (what == Do::kCancel && j->over()) return status_.notify(name + " is over already", 1);
    if (what == Do::kDelete && !status_.confirm("Delete batch job " + id + (j->name.empty() ? "" : " (" + j->name + ")") + (j->over() ? ", with its results?" : "? It is " + j->state + ", and ends."), "Delete", "Cancel", false)) return;
    const char* word = what == Do::kLog ? "log" : what == Do::kResults ? "results" : what == Do::kCancel ? "cancel" : what == Do::kDelete ? "delete" : "again";
    if (const std::string r = matlab_.matlab_running(); !r.empty()) status_.notify("MATLAB is running " + r + ": it does this once that is done");
    matlab_.matlab_question("job", {ui_->now.profile, id, word}, [this, job, name, called = j->name, what](const std::string& json, const std::string& why) {
        if (!why.empty()) return failed(name, why);
        json::Doc doc;
        if (!doc.parse(json)) return status_.notify(name + ": MATLAB's answer could not be read", 1);
        const json::Value r = doc.root();
        switch (what) {
            case Do::kLog: return printed(job, called, std::string(r["text"].str()));
            case Do::kResults: return results(std::string(r["path"].str()));
            case Do::kCancel: ui_->cancelled = job, status_.notify(name + " is cancelled"); break;
            case Do::kDelete: status_.notify(name + " is deleted"); break;
            case Do::kAgain:
                ui_->wanted = r["id"].integer();
                status_.notify(name + " runs again as job " + std::to_string(ui_->wanted));
                break;
        }
        look();
    });
}

void MatlabJobsFeature::results(const std::string& path) {
    if (!path.empty()) docs_.open_file(here(path));
}

// What a job printed, and how its tasks failed, in a tab to be read.
void MatlabJobsFeature::printed(i64 job, const std::string& name, const std::string& text) {
    if (str_trim(text).empty()) return status_.notify("Batch job " + std::to_string(job) + " has printed nothing so far");
    const std::string dir = cache_dir() + "/matlab/jobs", file = dir + "/job" + std::to_string(job) + ".log";
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(file, text, &err)) return status_.notify("Not shown: " + err, 1);
    // (Open already, from before it had printed all of it: its text as it is now.)
    for (Doc* d : docs_.open_docs())
        if (d->ed.path == file) docs_.reread_text(d->id, text);
    docs_.open_file(file);
    if (Doc* d = docs_.front_doc(); d && d->ed.path == file) {
        d->read_only = true;
        panels_.retitle_front("Job " + std::to_string(job) + (name.empty() ? "" : " " + name));
    }
}

// A failed task's line, in the project's file where it is one of the
// project's (the worker may have run a copy of it, or have it at another
// path on the cluster).
void MatlabJobsFeature::go_to_error(const MlTask& t) {
    const std::vector<MlFrame> places = matlab_task_places(t, ui_->now.root);
    if (places.empty()) return status_.notify("No line of a file of yours: " + t.error, 1);
    std::string host, there;
    const std::string root = workspace_.build_root();
    if (!split_remote(root, &host, &there)) there = root;
    const auto go = [this, places](const std::vector<std::string>& found) {
        for (const MlFrame& f : places) {
            std::vector<std::string> named;
            for (const std::string& p : found)
                if (path_base(p) == path_base(f.file)) named.push_back(p);
            std::string at = matlab_place_pick(f.file, named);
            if (at.empty() && fs_kind(here(f.file)) == 1) at = f.file;
            if (at.empty()) continue;
            docs_.go_to(here(at), static_cast<u32>(f.line), 0);
            return;
        }
        status_.notify(std::string(path_base(places[0].file)) + " line " + std::to_string(places[0].line) + ": the file is not in the project (" + places[0].file + " on the worker)", 1);
    };
    if (there.empty()) return go({});
    std::vector<std::string> argv{"find", there, "-type", "f", "-not", "-path", "*/.*", "("};
    for (const MlFrame& f : places) {
        if (argv.back() != "(") argv.emplace_back("-o");
        argv.insert(argv.end(), {"-name", std::string(path_base(f.file))});
    }
    argv.emplace_back(")");
    tasks_.host_run(host, std::move(argv), {}, [go](int, const std::string& out, const std::string&) {
        std::vector<std::string> found;
        for (const std::string_view l : str_split(out, '\n'))
            if (!l.empty()) found.emplace_back(l);
        go(found);
    });
}

// ---------------------------------------------------------------- the pool, a job sent

void MatlabJobsFeature::profile_pick(const std::string& prompt, bool for_jobs, std::function<void(const std::string&)> chosen) {
    const auto pick = [this, prompt, for_jobs, chosen] {
        const MlParallel& p = ui_->now;
        if (!p.missing.empty()) return status_.notify(p.unlicensed ? "This MATLAB's license has no " + p.missing : p.missing + " is not installed in this MATLAB", 1);
        std::vector<std::string> names = p.profiles, notes;
        // ("Threads", MATLAB's own profile of threads inside it, has pools but takes no jobs.)
        if (for_jobs) std::erase(names, "Threads");
        if (names.empty()) return status_.notify("This MATLAB has no cluster profile that takes batch jobs", 1);
        // (The one shown first, then MATLAB's default.)
        std::ranges::stable_sort(names, {}, [&](const std::string& n) { return n == p.profile ? 0 : n == p.standard ? 1 : 2; });
        if (names.size() == 1) return chosen(names[0]);
        for (const std::string& n : names) notes.emplace_back(n == p.standard ? "default" : "");
        status_.choose(prompt, names, [names, chosen](int i) {
            if (i >= 0 && static_cast<size_t>(i) < names.size()) chosen(names[static_cast<size_t>(i)]);
        });
        status_.find_notes(std::move(notes));
    };
    if (ui_->now.heard) return pick();
    status_.notify("Asking MATLAB for its cluster profiles\xE2\x80\xA6");
    look([this, pick] {
        status_.unnotify("Asking MATLAB for its cluster profiles\xE2\x80\xA6");
        pick();
    });
}

void MatlabJobsFeature::pool() {
    // (Asked now: a pool may have come, or gone after its minutes without work.)
    look([this] {
        const MlPool& p = ui_->now.pool;
        const auto done = [this](const std::string& busy, const char* what, const char* did) {
            return [this, busy, what, did](const std::string&, const std::string& why) {
                status_.unnotify(busy);
                if (why.empty()) status_.notify(did);
                else failed(what, why);
                look();
            };
        };
        if (p.there) {
            if (p.busy > 0 && !status_.confirm("MATLAB's pool is working. Stop it all the same?", "Stop it", "Cancel", false)) return;
            const std::string busy = "Stopping MATLAB's parallel pool\xE2\x80\xA6";
            status_.notify(busy);
            return matlab_.matlab_question("pool_stop", {}, done(busy, "The pool was not stopped", "MATLAB's parallel pool has stopped"));
        }
        profile_pick("Start a parallel pool on", false, [this, done](const std::string& profile) {
            status_.ask("Workers (empty: as many as the profile " + profile + " says)", "", [this, done, profile](const std::string& typed) -> std::string {
                const std::string n(str_trim(typed));
                if (n.find_first_not_of("0123456789") != std::string::npos || n == "0") return "A number of workers: " + n;
                const std::string busy = "Starting a parallel pool on " + profile + "\xE2\x80\xA6";
                status_.notify(busy);
                matlab_.matlab_question("pool_start", {profile, n}, done(busy, "No parallel pool", "MATLAB's parallel pool is running"));
                return {};
            });
        });
    });
}

void MatlabJobsFeature::send() {
    const std::string file = docs_.front_file();
    if (!file.ends_with(".m") || docs_.front_language() != "matlab") return status_.notify("Send a batch job: a MATLAB script or function (.m) in front", 1);
    if (docs_.front_modified() && !docs_.front_save()) return;
    send_file(file, docs_.front_text());
}

void MatlabJobsFeature::send_file(const std::string& file, const std::string& source) {
    std::string host, there, root_host, root_there;
    split_remote(file, &host, &there);
    split_remote(workspace_.build_root(), &root_host, &root_there);
    if (host != root_host) return status_.notify("Send a batch job: the file is on another machine than blit's MATLAB", 1);
    const MlRunFile f = matlab_file_read(host.empty() ? file : there, source);
    if (f.kind == MlRunFile::kClass) return status_.notify("Send a batch job: " + f.name + " is a class (a script or a function is sent)", 1);
    profile_pick("Send " + f.name + " to", true, [this, f, source](const std::string& profile) { send_with(f, source, profile); });
}

void MatlabJobsFeature::send_with(const MlRunFile& f, const std::string& source, const std::string& profile) {
    status_.ask("Workers for its parfor and spmd (0: none, it runs on one worker)", "0", [this, f, source, profile](const std::string& typed) -> std::string {
        const std::string n = str_trim(typed).empty() ? "0" : std::string(str_trim(typed));
        if (n.find_first_not_of("0123456789") != std::string::npos) return "A number of workers: " + n;
        if (f.kind == MlRunFile::kScript) return send_now(f, profile, n, {}), std::string();
        const std::string inputs = codegen_default_args(source);
        if (inputs == "{}") return send_now(f, profile, n, inputs), std::string();
        status_.ask("Inputs of " + f.name + ", as MATLAB (its workspace's variables can be named)", inputs, [this, f, profile, n](const std::string& in) {
            std::string cell(str_trim(in));
            if (!cell.starts_with('{')) cell = "{" + cell + "}";
            send_now(f, profile, n, cell);
        });
        return {};
    });
}

void MatlabJobsFeature::send_now(const MlRunFile& f, const std::string& profile, const std::string& workers, const std::string& inputs) {
    const std::string busy = "Sending " + f.name + " to " + profile + "\xE2\x80\xA6";
    status_.notify(busy);
    const std::string outputs = f.kind == MlRunFile::kScript ? std::string() : std::to_string(f.outputs);
    matlab_.matlab_question("batch", {f.folder, f.name, profile, workers, outputs, inputs}, [this, busy, profile, name = f.name](const std::string& json, const std::string& why) {
        status_.unnotify(busy);
        if (!why.empty()) return failed(name + " was not sent", why);
        json::Doc doc;
        if (!doc.parse(json)) return status_.notify(name + ": MATLAB's answer could not be read", 1);
        ui_->wanted = doc.root()["id"].integer();
        status_.notify(name + " is batch job " + std::to_string(ui_->wanted) + " of " + profile);
        ui_->profile = profile;
        open();
    });
}

}  // namespace blit
