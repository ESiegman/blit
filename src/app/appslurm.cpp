// Batch jobs (slurm.hpp; Slurm's, and HTCondor's: condor.hpp): "Slurm:
// Submit the file as a job" and "HTCondor: Submit the file as a job" hand the
// file in front to its machine's scheduler. Every job of the user's there,
// submitted from blit or not, is a row of the Build tab's Jobs section
// (jobrows.hpp), where Enter follows its log, Delete cancels it and N opens
// its node; the queue is asked for them when the tab is first shown, at
// "Show the batch jobs", and by a thread while one of them is in it: always
// for those submitted from here, and only while the tab shows for the others.
// The latest submitted from here that is still in the queue is a word on the
// status bar ("48211 R").
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "appslurm.hpp"
#include "appgpu.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "hops.hpp"
#include "jobnodes.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "slurm.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

using SchedulerPtr = std::shared_ptr<Scheduler>;

// The folder whose machine's queues have the jobs of what is done in `dir`:
// itself, or for a job's node the same folder on the machine it was sent from.
std::string queue_folder(std::string dir) {
    std::string host, there;
    while (split_remote(dir, &host, &there) && hop_kind(host) && hop_kind(host)->job) {
        const std::string from = hop_machine(host);
        dir = from.empty() ? there : remote_path(from, there);
        if (from.empty()) break;
    }
    return dir;
}

std::string host_of(const std::string& dir) {
    std::string host, there;
    return split_remote(dir, &host, &there) ? host : std::string();
}

}  // namespace

struct SlurmFeature::Job {
    SchedulerPtr sched;
    std::string host;    // the machine its queue is on ("": this one)
    std::string id;      // the job's ("48211"); an array's (a cluster's) tasks are its rows in `tasks`
    std::string dir;     // the folder there its scheduler is asked from
    std::string name;    // the script's file's name, till the queue says the job's
    std::string state;   // as its scheduler says it (RUNNING); "" before the first look
    std::string out;     // its log, as its machine names it ("": not known yet)
    std::string nodes;   // those it runs on, as its scheduler lists them
    std::string work;    // the folder it works in, as its machine names it
    std::vector<SchedJob> tasks;  // an array's, as the queue lists them
    std::string label;   // as its row names it ("": its id)
    bool folded = false;  // (its row is of several tasks, counted by state)
    bool live = true;    // still in the queue
    bool own = false;    // submitted from this blit: watched whatever is shown, and its end said
    std::string key() const { return std::string(sched->scheme()) + " " + id + "@" + host; }
    std::string shown() const { return label.empty() ? id : label; }
};

struct SlurmFeature::JobsUi {
    // A scheduler on a machine: whether it is to be asked what it has.
    struct Queue {
        SchedulerPtr sched;
        std::string host, dir;
        bool want = false;   // asked at the next look, whatever is known of its jobs
        bool loud = false;   // and what it says is told (it was asked for)
        bool known = false;  // it has answered (or is not there)
        u64 asked = 0;       // when it last was
    };
    const std::vector<SchedulerPtr> scheds = schedulers();
    std::mutex mu;
    std::vector<Job> jobs;                          // (mu)
    std::vector<Queue> queues;                      // (mu) one for each scheduler of each machine
    std::vector<std::pair<std::string, int>> said;  // (mu) for the bottom line
    std::condition_variable_any cv;
    bool poke = false;     // (mu) looked at again at once
    bool looking = false;  // (mu) the queue being asked now
    bool seen = false;     // (mu) the rows drawn since the last look: the jobs not submitted from here are watched
    int poll_ms = 5000;    // the quickest it is asked (slurm.poll)
    u64 quiet_since = 0;   // (mu) when a job was last submitted or changed: the longer since, the less often it is asked
    u64 looked = 0;        // (mu) when the last look ended
    int asking = 0;        // (main thread) submits and cancels on their way
    u64 gen = 0;        // (mu) the jobs' rows changed
    u64 drawn = 0;      // (main thread) the gen last given the Build tab
    std::jthread watcher;

    Job* find(const Scheduler* s, const std::string& host, const std::string& id) {
        for (Job& j : jobs)
            if (j.sched.get() == s && j.host == host && j.id == id) return &j;
        return nullptr;
    }
    Job* find(const std::string& key) {
        for (Job& j : jobs)
            if (j.key() == key) return &j;
        return nullptr;
    }
    // A machine's queues asked at the next look: one scheduler's, or (null) each.
    void ask(const std::string& dir, const Scheduler* only, bool loud) {
        const std::string host = host_of(dir);
        for (const SchedulerPtr& s : scheds) {
            if (only && s.get() != only) continue;
            auto it = std::ranges::find_if(queues, [&](const Queue& q) { return q.sched == s && q.host == host; });
            if (it == queues.end()) it = queues.insert(queues.end(), Queue{s, host, dir});
            it->dir = dir, it->want = true, it->loud |= loud;
        }
        poke = true;
        cv.notify_all();
    }
    bool watched(const Job& j) const { return j.live && (j.own || seen); }
    void take(const Queue& q, const std::vector<std::string>& ids, const std::vector<SchedJob>& listed, const std::vector<std::pair<std::string, SchedJob>>& gone);
    void look(std::unique_lock<std::mutex>& lock, const std::stop_token& stop);
};

namespace {

// How long between looks at the queue: slurm.poll's at quickest (the
// tests' BLIT_SLURM_POLL_MS), for a minute after a job was submitted or
// changed; then, a job running, every 15 s; all of them waiting (which can
// be hours), every 30 s and after ten minutes every minute. (Sites watch for
// a user's squeue asked every few seconds all day.)
constexpr u64 kMinute = 60'000'000'000ull;
int poll_every_ms(int quickest, bool running, u64 quiet_ns) {
    if (const char* e = std::getenv("BLIT_SLURM_POLL_MS"); e && *e) return std::max(20, std::atoi(e));
    if (quiet_ns < kMinute) return quickest;
    if (running) return std::max(quickest, 15'000);
    return std::max(quickest, quiet_ns < 10 * kMinute ? 30'000 : 60'000);
}

// A job's log as blit opens it: on its folder's machine.
std::string on_machine(const std::string& dir, const std::string& path) {
    if (path.empty()) return {};
    std::string host, there;
    return split_remote(dir, &host, &there) ? remote_path(host, path) : path;
}

// An array's tasks folded into one row's state: "2 R 8 PD".
std::string folded(const Scheduler& sched, const std::vector<SchedJob>& tasks) {
    std::vector<std::pair<std::string, int>> counts;
    for (const SchedJob& t : tasks) {
        const std::string s = sched.short_state(t.state);
        int n = 1;
        if (t.task.starts_with("[")) {  // ("[4-10]", "[4-10%2]", "[1,3,5-7]": those waiting)
            n = 0;
            std::string_view list = std::string_view(t.task).substr(1, t.task.find_first_of("%]") - 1);
            while (!list.empty()) {
                const size_t comma = list.find(',');
                const std::string_view part = list.substr(0, comma);
                const size_t dash = part.find('-');
                const int a = std::atoi(std::string(part.substr(0, dash)).c_str()), b = dash == std::string_view::npos ? a : std::atoi(std::string(part.substr(dash + 1)).c_str());
                n += std::max(1, b - a + 1);
                list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
            }
        }
        auto it = std::ranges::find_if(counts, [&](const auto& c) { return c.first == s; });
        if (it == counts.end()) counts.emplace_back(s, n);
        else it->second += n;
    }
    std::string out;
    for (const auto& [s, n] : counts) out += (out.empty() ? "" : " ") + std::to_string(n) + " " + s;
    return out;
}

// Its state as its row and the status bar have it.
std::string state_words(const Scheduler& sched, const std::string& state, bool many, const std::vector<SchedJob>& tasks) {
    if (many && !tasks.empty()) return folded(sched, tasks);
    return state.empty() ? "\xE2\x80\xA6" : sched.short_state(state);
}

constexpr size_t kEndsAsked = 16;  // (how many jobs not submitted from here are asked at one look how they ended: each is a command)

}  // namespace

// What a queue said, taken: the jobs in it, those not seen before among
// them, and how those it has let go of ended. (mu held. ids: the jobs that
// were known of as it was asked.)
void SlurmFeature::JobsUi::take(const Queue& q, const std::vector<std::string>& ids, const std::vector<SchedJob>& listed, const std::vector<std::pair<std::string, SchedJob>>& gone) {
    const Scheduler& s = *q.sched;
    bool changed = false;
    // Each job of the queue's, an array's tasks together, as it is in its order.
    std::vector<std::pair<std::string, std::vector<SchedJob>>> now;
    for (const SchedJob& l : listed) {
        const std::string& id = l.array.empty() ? l.id : l.array;
        auto it = std::ranges::find(now, id, &std::pair<std::string, std::vector<SchedJob>>::first);
        if (it == now.end()) it = now.insert(now.end(), {id, {}});
        it->second.push_back(l);
    }
    for (auto& [id, tasks] : now) {
        const bool live = std::ranges::any_of(tasks, [&](const SchedJob& t) { return s.live(t.state); });
        Job* j = find(&s, q.host, id);
        if (!j) {
            Job n;
            n.sched = q.sched, n.host = q.host, n.id = id, n.dir = q.dir;
            jobs.push_back(std::move(n));
            j = &jobs.back();
            changed = true;
        }
        if (!j->live && !live) continue;  // (over, and known to be)
        const std::string was = j->shown() + "|" + j->name + "|" + j->nodes + "|" + state_words(s, j->state, j->folded, j->tasks);
        const bool was_live = std::exchange(j->live, live);  // (one that had ended may be back: requeued)
        const auto running = std::ranges::find_if(tasks, [](const SchedJob& t) { return t.state == "RUNNING"; });
        const SchedJob& first = running == tasks.end() ? tasks.front() : *running;
        j->state = first.state;
        if (!first.name.empty()) j->name = first.name;
        if (!first.dir.empty()) j->work = first.dir;
        if (const auto out = std::ranges::find_if(tasks.rbegin(), tasks.rend(), [&](const SchedJob& t) { return !t.out.empty() && t.state == first.state; }); out != tasks.rend()) j->out = out->out;
        j->nodes = first.nodes;
        const bool several = !first.array.empty();
        j->folded = several && (j->folded || s.folds(tasks.size()));
        j->label = !several ? std::string() : j->folded ? s.folded_id(id) : first.id;
        j->tasks = several ? std::move(tasks) : std::vector<SchedJob>();
        if (!live) {
            j->nodes.clear(), j->tasks.clear();
            if (was_live && j->own) said.emplace_back("Job " + j->shown() + (j->name.empty() ? "" : " (" + j->name + ")") + ": " + (j->state == "COMPLETED" ? "done" : j->state), j->state == "COMPLETED" ? kInfo : kWarn);
        }
        changed |= was != j->shown() + "|" + j->name + "|" + j->nodes + "|" + state_words(s, j->state, j->folded, j->tasks);
    }
    for (Job& j : jobs) {
        if (!j.live || j.sched != q.sched || j.host != q.host || std::ranges::find(ids, j.id) == ids.end()) continue;  // (submitted since the queue was asked: it is not known of there)
        const auto it = std::ranges::find(gone, j.id, &std::pair<std::string, SchedJob>::first);
        if (it == gone.end()) continue;
        const SchedJob& end = it->second;
        const std::string was = j.state;
        j.state = end.state.empty() ? kJobEndUnknown : end.state;
        if (!end.out.empty()) j.out = end.out;
        if (!end.dir.empty()) j.work = end.dir;
        changed |= was != j.state || !j.tasks.empty() || !j.nodes.empty();
        j.tasks.clear(), j.nodes.clear();
        if (j.state == "?" || s.live(j.state)) continue;  // (not in the queue's list yet, but known of: still waiting)
        j.live = false;
        if (j.own)
            said.emplace_back("Job " + j.shown() + (j.name.empty() ? "" : " (" + j.name + ")") + ": " + (j.state == "COMPLETED" ? "done" : j.state == kJobEndUnknown ? "ended; " + std::string(s.name()) + " no longer says how" : j.state), j.state == "COMPLETED" ? kInfo : kWarn);
    }
    if (changed) ++gen, quiet_since = now_ns();
}

// Each queue that is wanted, or has a job that is watched, asked once, the
// lock let go meanwhile.
void SlurmFeature::JobsUi::look(std::unique_lock<std::mutex>& lock, const std::stop_token& stop) {
    std::vector<Queue> asked;
    for (Queue& q : queues) {
        if (!q.want && std::ranges::none_of(jobs, [&](const Job& j) { return j.sched == q.sched && j.host == q.host && watched(j); })) continue;
        asked.push_back(q);
        q.want = q.loud = false;
        q.asked = now_ns();
    }
    seen = false;
    struct Told {
        bool there = false;       // a scheduler is on that machine
        std::vector<std::string> why;  // what could not be read
    };
    std::vector<std::pair<std::string, Told>> told;  // (the machines whose answers are to be said)
    for (const Queue& q : asked) {
        std::vector<std::string> ids;
        std::vector<bool> own;
        for (const Job& j : jobs)
            if (j.live && j.sched == q.sched && j.host == q.host) ids.push_back(j.id), own.push_back(j.own);
        lock.unlock();
        std::vector<SchedJob> listed;
        std::string why;
        const Scheduler::Listed how = q.sched->list(q.dir, &listed, &why, stop);
        // Those the queue has let go of: how they ended.
        // (One that could not be asked about, the machine gone meanwhile, is asked about again.)
        std::vector<std::pair<std::string, SchedJob>> gone;
        size_t others = 0;
        for (size_t i = 0; how == Scheduler::Listed::kYes && i < ids.size() && !stop.stop_requested(); ++i) {
            if (std::ranges::any_of(listed, [&](const SchedJob& l) { return l.id == ids[i] || l.array == ids[i]; })) continue;
            if (!own[i] && ++others > kEndsAsked) continue;
            SchedJob s;
            if (!q.sched->show(q.dir, ids[i], &s, stop)) s.state = "?";
            gone.emplace_back(ids[i], s);
        }
        lock.lock();
        if (stop.stop_requested()) return;
        const auto at = std::ranges::find_if(queues, [&](const Queue& k) { return k.sched == q.sched && k.host == q.host; });
        if (at != queues.end()) at->known = how != Scheduler::Listed::kFailed;
        if (how == Scheduler::Listed::kYes) {
            take(q, ids, listed, gone);
        } else {
            bool first = false;
            for (Job& j : jobs)
                if (j.live && j.sched == q.sched && j.host == q.host && std::ranges::find(ids, j.id) != ids.end() && j.state != "?") first |= j.own, j.state = "?", ++gen, quiet_since = now_ns();
            if (first) said.emplace_back(std::string(q.sched->name()) + "'s queue could not be read: " + why, kWarn);
        }
        if (q.loud) {
            auto t = std::ranges::find(told, q.host, &std::pair<std::string, Told>::first);
            if (t == told.end()) t = told.insert(told.end(), {q.host, {}});
            t->second.there |= how != Scheduler::Listed::kMissing;
            if (how == Scheduler::Listed::kFailed) t->second.why.push_back(std::string(q.sched->name()) + "'s queue could not be read: " + why);
        }
        post_wake(Wake::kJobs);
    }
    for (const auto& [host, t] : told) {
        for (const std::string& why : t.why) said.emplace_back(why, kWarn);
        if (!t.there) said.emplace_back("No batch system (" + job_systems() + ") is on " + machine_name(host), kInfo);
        else if (t.why.empty() && std::ranges::none_of(jobs, [&](const Job& j) { return j.host == host && j.live; })) said.emplace_back("No job of yours is in the queue on " + machine_name(host), kInfo);
    }
}

void SlurmFeature::jobs_start() {
    if (ui_) return;
    ui_ = std::make_shared<JobsUi>();
    JobsUi* u = ui_.get();
    u->poll_ms = static_cast<int>(workspace_.config().slurm_poll * 1000);
    u->watcher = jthread_start([u](std::stop_token stop) {
        std::unique_lock lock(u->mu);
        while (!stop.stop_requested()) {
            const auto any = [&](auto is) { return std::ranges::any_of(u->jobs, [&](const Job& j) { return u->watched(j) && is(j); }); };
            if (!u->poke) {
                const bool was_seen = u->seen;
                const auto stirred = [&] { return u->poke || u->seen != was_seen; };
                if (!any([](const Job&) { return true; })) {
                    u->cv.wait(lock, stop, stirred);
                    continue;
                }
                // (Those not submitted from here: never as often as one just submitted.)
                const u64 quiet = now_ns() - u->quiet_since;
                const bool own = any([](const Job& j) { return j.own; }), running = any([](const Job& j) { return j.state == "RUNNING"; });
                const u64 every = static_cast<u64>(poll_every_ms(u->poll_ms, running, own ? quiet : std::max(quiet, kMinute))) * 1'000'000, since = now_ns() - u->looked;
                if (since < every) {
                    u->cv.wait_for(lock, stop, std::chrono::nanoseconds(every - since), stirred);
                    continue;
                }
            } else {
                u->quiet_since = now_ns();  // (a job submitted or cancelled: asked often again for a while)
            }
            u->poke = false;
            u->looking = true;
            u->look(lock, stop);
            if (stop.stop_requested()) return;
            u->looked = now_ns();
            u->looking = false;
            ++u->gen;  // (the rows drawn again, if they are on show: `seen`)
            post_wake(Wake::kJobs);
        }
    });
}

// "Slurm: Submit the file as a job", "HTCondor: Submit the file as a job":
// sbatch or condor_submit on the file in front (saved), in its folder.
void SlurmFeature::job_submit(const std::string& scheme) {
    const Doc& d = *docs_.front_doc();
    const std::string path = d.ed.path;
    jobs_start();
    const auto it = std::ranges::find_if(ui_->scheds, [&](const SchedulerPtr& s) { return s->scheme() == scheme; });
    if (it == ui_->scheds.end()) return;
    const SchedulerPtr sched = *it;
    const std::string reads = sched->submits();
    if (path.empty() || d.term) return status_.notify("The tab has no file to submit");
    if (d.ed.modified()) return status_.notify(base_name(path) + " has changes not saved: " + reads + " reads the file", kWarn);
    // (#SBATCH after the first command: sbatch takes no notice of it.)
    if (scheme == "slurm") {
        const std::string script = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 1u << 20));
        if (const std::vector<u32> late = slurm_late_directives(script); !late.empty())
            status_.notify("#SBATCH on line " + std::to_string(late.front()) + " comes after the first command: sbatch takes no notice of it", kWarn);
    }
    ++ui_->asking;
    tasks_.job([this, sched, dir = parent_of(path), path](const std::stop_token& stop) -> std::function<void()> {
        Job j;
        j.sched = sched, j.dir = dir, j.host = host_of(dir), j.own = true;
        std::string why;
        const bool ok = sched->submit(dir, path, &j.id, &why);
        SchedJob s;
        if (ok) sched->show(dir, j.id, &s, stop);  // (where its output goes, said now)
        j.name = s.name.empty() ? base_name(path) : s.name;
        if (s.state != kJobEndUnknown) j.state = s.state;  // (not known yet, just submitted)
        if (!sched->folds(1)) j.label = s.id;  // (HTCondor's "7.0", of the cluster 7)
        j.out = s.out, j.work = s.dir;
        return [this, ok, why, j] {
            --ui_->asking;
            if (!ok) return status_.notify("Not submitted: " + why, kError);
            status_.notify("Submitted batch job " + j.id, kInfo);
            std::lock_guard lock(ui_->mu);
            if (Job* had = ui_->find(j.sched.get(), j.host, j.id)) {  // (the queue was quicker to say it, or the number is an older job's)
                if (had->live) had->own = true;
                else *had = j;
            } else {
                ui_->jobs.push_back(j);
            }
            ++ui_->gen;
            ui_->ask(j.dir, j.sched.get(), false);
        };
    });
}

// "Show the batch jobs": the queues of the machine of the file in front (or
// of the project's) asked, and said if there is none, or nothing in them.
void SlurmFeature::jobs_look() {
    jobs_start();
    const Doc* d = docs_.front_doc();
    const std::string dir = d && !d->term && !d->ed.path.empty() ? parent_of(d->ed.path) : workspace_.build_root();
    std::lock_guard lock(ui_->mu);
    ui_->ask(queue_folder(dir), nullptr, true);
}

// The Build tab looked at again by hand: every queue its rows are of, with its folder's.
void SlurmFeature::jobs_again() {
    jobs_start();
    std::lock_guard lock(ui_->mu);
    std::vector<std::string> dirs = {queue_folder(workspace_.build_root())};
    for (const JobsUi::Queue& q : ui_->queues)
        if (q.host != host_of(dirs[0]) && std::ranges::find(dirs, q.dir) == dirs.end()) dirs.push_back(q.dir);
    for (const std::string& dir : dirs) ui_->ask(dir, nullptr, false);
}

void SlurmFeature::jobs_sync() {
    if (!ui_) return;
    std::vector<std::pair<std::string, int>> said;
    {
        std::lock_guard lock(ui_->mu);
        said.swap(ui_->said);
        if (ui_->gen != ui_->drawn) {
            ui_->drawn = ui_->gen;
            build_.build_tab_changed();
        }
    }
    for (const auto& [text, level] : said) status_.notify(text, level);
    status_.redraw();
}

bool SlurmFeature::jobs_busy() {
    if (!ui_) return false;
    std::lock_guard lock(ui_->mu);
    return ui_->poke || ui_->looking || ui_->asking > 0 || !ui_->said.empty() || ui_->gen != ui_->drawn;
}

// The Build tab's rows, as it draws them: its folder's machine's queues are
// asked the first time (and one that could not be read, some time after).
std::vector<BuildJobRow> SlurmFeature::jobs_drawn() {
    const std::string dir = queue_folder(workspace_.build_root()), host = host_of(dir);
    jobs_start();
    {
        std::lock_guard lock(ui_->mu);
        const auto known = [&](const JobsUi::Queue& q) { return q.host == host && (q.known || q.want || now_ns() - q.asked < kMinute); };
        if (!dir.empty() && std::ranges::count_if(ui_->queues, known) < std::ssize(ui_->scheds)) ui_->ask(dir, nullptr, false);
        if (!std::exchange(ui_->seen, true)) ui_->cv.notify_all();
    }
    return jobs_rows();
}

// The Build tab's folder's machine's first, then each other's; Slurm's, then
// HTCondor's; the latest first.
std::vector<BuildJobRow> SlurmFeature::jobs_rows() {
    std::vector<BuildJobRow> rows;
    if (!ui_) return rows;
    const std::string here = host_of(queue_folder(workspace_.build_root()));
    std::lock_guard lock(ui_->mu);
    std::vector<const Job*> jobs;
    for (const Job& j : ui_->jobs) jobs.push_back(&j);
    const auto order = [&](const Job* j) { return std::tuple(j->host != here, j->host, std::ranges::find(ui_->scheds, j->sched) - ui_->scheds.begin(), -std::atoll(j->id.c_str())); };
    std::ranges::stable_sort(jobs, {}, order);
    for (const Job* j : jobs) {
        BuildJobRow r;
        r.key = j->key();
        r.id = j->shown();
        r.name = j->name;
        r.state = state_words(*j->sched, j->state, false, {});
        if (j->folded && !j->tasks.empty()) r.counts = folded(*j->sched, j->tasks);
        r.live = j->live;
        r.running = j->live && j->state == "RUNNING";
        r.bad = (!j->live && j->state != "COMPLETED" && j->state != kJobEndUnknown) || j->state == "HELD";
        if (j->host != here) r.on = machine_name(j->host);
        std::vector<std::string> nodes;
        for (const JobNode& n : nodes_of(*j))
            if (std::ranges::find(nodes, n.node) == nodes.end()) nodes.push_back(n.node);
        // (Without its domain, which HTCondor says: the row has little room. An address stays whole.)
        if (!nodes.empty() && nodes[0].find_first_not_of("0123456789.:") != std::string::npos) nodes[0].resize(std::min(nodes[0].size(), nodes[0].find('.')));
        if (!nodes.empty()) r.node = nodes[0] + (nodes.size() > 1 ? " +" + std::to_string(nodes.size() - 1) : "");
        rows.push_back(std::move(r));
    }
    return rows;
}

// The nodes a job runs on, for each of its tasks those it is on.
std::vector<JobNode> SlurmFeature::nodes_of(const Job& j) {
    if (j.tasks.empty()) return job_nodes_of(j.sched->scheme(), j.id, j.name, j.nodes);
    std::vector<JobNode> all;
    for (const SchedJob& t : j.tasks)
        for (JobNode& n : job_nodes_of(j.sched->scheme(), t.id, t.name, t.nodes)) all.push_back(std::move(n));
    return all;
}

// (The tests' jobsdump: each row as the Build tab has it, and the status bar's word.)
std::string SlurmFeature::jobs_dump() {
    std::string out, on;
    for (const BuildJobRow& r : jobs_rows()) {
        out += (out.empty() ? "" : " | ") + (r.on == on ? std::string() : "on " + r.on + ": ") + job_row_text(r);
        on = r.on;
    }
    const std::string w = jobs_word();
    return (out.empty() ? "no jobs" : out) + " ;; " + (w.empty() ? "no word" : w);
}

// The status bar's word: the latest job submitted from here still in the queue, and its state.
std::string SlurmFeature::jobs_word() {
    if (!ui_) return {};
    std::lock_guard lock(ui_->mu);
    for (auto it = ui_->jobs.rbegin(); it != ui_->jobs.rend(); ++it)
        if (it->live && it->own) return (it->folded ? it->id : it->shown()) + " " + state_words(*it->sched, it->state, it->folded, it->tasks);
    return {};
}

void SlurmFeature::job_ask(const std::string& key, JobAsk what) {
    if (!ui_) return;
    Job j;
    {
        std::lock_guard lock(ui_->mu);
        const Job* const at = ui_->find(key);
        if (!at) return;
        j = *at;
    }
    switch (what) {
        case JobAsk::kLog: return job_follow(j);
        case JobAsk::kCancel: return job_cancel(j);
        case JobAsk::kNode: return job_node(j);
        case JobAsk::kMenu: break;
    }
    std::vector<std::string> items = {"Follow its log"};
    std::vector<JobAsk> does = {JobAsk::kLog};
    if (j.live && !nodes_of(j).empty()) items.emplace_back("Open its node"), does.push_back(JobAsk::kNode);
    if (j.live) items.emplace_back("Cancel it"), does.push_back(JobAsk::kCancel);
    status_.choose("Job " + j.shown() + (j.name.empty() ? "" : ", " + j.name), std::move(items), [this, key, does](int k) {
        if (k >= 0 && static_cast<size_t>(k) < does.size()) job_ask(key, does[static_cast<size_t>(k)]);
    });
}

// A job's log opened; of an array's several running tasks, the one chosen's.
void SlurmFeature::job_follow(const Job& j) {
    std::vector<SchedJob> begun;
    for (const SchedJob& t : j.tasks)
        if (t.state == "RUNNING") begun.push_back(t);
    if (begun.empty()) return job_log(j, j.id, j.out);
    if (begun.size() == 1) return job_log(j, begun[0].id, begun[0].out);
    std::vector<std::string> items;
    for (const SchedJob& t : begun) items.push_back(t.id + "  " + t.name);
    status_.choose("Follow the log of", std::move(items), [this, j, begun](int k) {
        if (k >= 0 && static_cast<size_t>(k) < begun.size()) job_log(j, begun[static_cast<size_t>(k)].id, begun[static_cast<size_t>(k)].out);
    });
}

// The log of job `id` opened, its scheduler asked where it is when the queue's list did not say.
void SlurmFeature::job_log(const Job& j, const std::string& id, const std::string& out) {
    const auto open = [this, id, dir = j.dir, sched = j.sched](const std::string& at) {
        if (at.empty()) return status_.notify(std::string(sched->name()) + " has not said where job " + id + " writes its output");
        if (at == "/dev/null") return status_.notify("Job " + id + " keeps no log: its output goes to /dev/null");
        const std::string path = on_machine(dir, at);
        if (!docs_.open_file(path.c_str())) status_.notify("Job " + id + "'s log is not there yet: " + path, kWarn);
    };
    if (!out.empty()) return open(out);
    ++ui_->asking;
    tasks_.job([this, sched = j.sched, dir = j.dir, id, open](const std::stop_token& stop) -> std::function<void()> {
        SchedJob s;
        sched->show(dir, id, &s, stop);
        return [this, open, at = s.out] {
            --ui_->asking;
            open(at);
        };
    });
}

// A job's node opened (the one chosen, of several) at the folder the job works in.
void SlurmFeature::job_node(const Job& j) {
    const std::vector<JobNode> nodes = nodes_of(j);
    if (nodes.empty()) return status_.notify("Job " + j.shown() + (j.live ? " runs on no node yet" : " is not in the queue"));
    const auto go = [this, nodes, host = j.host, work = j.work, dir = j.dir](int k) {
        if (k < 0 || static_cast<size_t>(k) >= nodes.size()) return;
        std::string on, there;
        if (!split_remote(dir, &on, &there)) there = dir;
        const std::string at = nodes[static_cast<size_t>(k)].at + (host.empty() ? "" : "@" + host) + (work.empty() ? there : work);
        session_.open_project(at);
    };
    if (nodes.size() == 1) return go(0);
    std::vector<std::string> items;
    for (const JobNode& n : nodes) items.push_back(n.id + "  " + n.node);
    status_.choose("Open the node of job " + j.shown(), std::move(items), go);
}

void SlurmFeature::job_cancel(const Job& j) {
    if (!j.live) return status_.notify("Job " + j.shown() + " is not in the queue");
    if (!status_.confirm("Cancel job " + j.shown() + (j.folded ? ", all its tasks?" : "?"), "Cancel it")) return;
    ++ui_->asking;
    tasks_.job([this, sched = j.sched, id = j.id, dir = j.dir](const std::stop_token&) -> std::function<void()> {
        std::string why;
        const bool ok = sched->cancel(dir, id, &why);
        return [this, ok, id, dir, sched, why] {
            --ui_->asking;
            if (!ok) status_.notify("Job " + id + " was not cancelled: " + why, kError);
            std::lock_guard lock(ui_->mu);
            ui_->ask(dir, sched.get(), false);
        };
    });
}

// "Dump a batch job's GPU waves", for a job whose kernel hangs: its steps
// sent SIGQUIT (scancel --signal=QUIT, not its batch script), on which
// rocr-debug-agent, where the job loaded it (HSA_TOOLS_LIB), writes every
// wave to its stderr, the job's log; that opened as a GPU dump a moment
// later. Asked first: without the agent, SIGQUIT ends the program.
void SlurmFeature::job_dump_waves() {
    if (!ui_) return status_.notify("No batch job is running");
    struct Live {
        SchedulerPtr sched;
        std::string id, dir, out, name;
    };
    std::vector<Live> live;
    {
        std::lock_guard lock(ui_->mu);
        for (auto it = ui_->jobs.rbegin(); it != ui_->jobs.rend(); ++it)
            if (it->live && it->state == "RUNNING" && it->sched->signals()) live.push_back({it->sched, it->id, it->dir, on_machine(it->dir, it->out), it->name});
    }
    if (live.empty()) return status_.notify("No batch job is running");
    auto go = [this, live](int k) {
        if (k < 0 || static_cast<size_t>(k) >= live.size()) return;
        const Live j = live[static_cast<size_t>(k)];
        if (!status_.confirm("Send job " + j.id + "'s steps SIGQUIT?\nWith ROCm's rocr-debug-agent loaded (HSA_TOOLS_LIB) it writes its GPU's waves to the job's log; without it, the program ends.", "Send it", "Cancel", false)) return;
        ++ui_->asking;
        tasks_.job([this, sched = j.sched, j](const std::stop_token& stop) -> std::function<void()> {
            std::string why;
            const bool ok = sched->signal(j.dir, j.id, "QUIT", &why);
            std::string log = j.out;
            if (SchedJob s; ok && log.empty() && sched->show(j.dir, j.id, &s, stop)) log = on_machine(j.dir, s.out);  // (the queue's list had not said)
            // (The agent's writing, and the file system's catching up on a cluster: a moment.)
            for (int i = 0; ok && !log.empty() && i < 20 && !stop.stop_requested(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            return [this, ok, why, j, log] {
                --ui_->asking;
                if (!ok) status_.notify("Job " + j.id + " was not sent SIGQUIT: " + why, kError);
                else if (log.empty()) status_.notify("Job " + j.id + " was sent SIGQUIT; Slurm has not said where its log is", kWarn);
                else perf_.gpu_dump_open(log);
            };
        });
    };
    if (live.size() == 1) return go(0);
    std::vector<std::string> items;
    for (const Live& l : live) items.push_back(l.id + "  " + l.name);
    status_.choose("Dump the GPU's waves of", std::move(items), go);
}

}  // namespace blit
