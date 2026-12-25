// Batch jobs (slurm.hpp): "Slurm: Submit the file as a job" runs sbatch on
// the file in front, on its machine; the jobs submitted are watched by a
// thread that asks squeue (then scontrol, or sacct, once the queue has let one go)
// only while one of them is still in the queue. They are rows of the Build
// tab's Jobs section (builds.cpp), where Enter follows a job's log and
// Delete cancels it, and the latest that is still in the queue is a word on
// the status bar ("48211 R").
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

#include "appslurm.hpp"
#include "appgpu.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "mainqueue.hpp"
#include "scripthooks.hpp"
#include "remote.hpp"
#include "slurm.hpp"
#include "wake.hpp"

namespace blit {

struct SlurmFeature::JobsUi {
    std::unique_ptr<Scheduler> sched = slurm_scheduler();
    struct Job {
        std::string id;      // the job's ("48211"); an array's tasks are its rows in `tasks`
        std::string dir;     // the folder it was submitted from (ssh://... on another machine)
        std::string name;    // the script's file's name, till the queue says the job's
        std::string state;   // as Slurm says it (RUNNING); "" before the first look
        std::string out;     // its log, as its machine names it
        std::vector<SchedJob> tasks;  // an array's, as squeue lists them
        bool live = true;    // still in the queue
    };
    std::mutex mu;
    std::vector<Job> jobs;                          // (mu) the latest submitted last
    std::vector<std::pair<std::string, int>> said;  // (mu) for the bottom line
    std::condition_variable_any cv;
    bool poke = false;     // (mu) looked at again at once
    bool looking = false;  // (mu) the queue being asked now
    int poll_ms = 5000;    // the quickest it is asked (slurm.poll)
    u64 quiet_since = 0;   // (mu) when a job was last submitted or changed: the longer since, the less often it is asked
    int asking = 0;        // (mu) submits and cancels on their way
    u64 gen = 0;        // (mu) the jobs' rows changed
    u64 drawn = 0;      // (main thread) the gen last given the Build tab
    std::jthread watcher;
    std::vector<std::jthread> asks;  // a submit or a cancel, on a thread of its own
};

namespace {

// How long between looks at the queue: slurm.poll's at quickest (the
// tests' BLIT_SLURM_POLL_MS), for a minute after a job was submitted or
// changed; then, a job running, every 15 s; all of them waiting (which can
// be hours), every 30 s and after ten minutes every minute. (Sites watch for
// a user's squeue asked every few seconds all day.)
int poll_every_ms(int quickest, bool running, u64 quiet_ns) {
    if (const char* e = std::getenv("BLIT_SLURM_POLL_MS"); e && *e) return std::max(20, std::atoi(e));
    constexpr u64 kMinute = 60'000'000'000ull;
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
std::string folded(const std::vector<SchedJob>& tasks) {
    std::vector<std::pair<std::string, int>> counts;
    for (const SchedJob& t : tasks) {
        const std::string s = slurm_short_state(t.state);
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

}  // namespace

void SlurmFeature::jobs_start() {
    if (ui_) return;
    ui_ = std::make_shared<JobsUi>();
    JobsUi* u = ui_.get();
    u->poll_ms = static_cast<int>(workspace_.config().slurm_poll * 1000);
    u->watcher = std::jthread([u](std::stop_token stop) {
        std::unique_lock lock(u->mu);
        while (!stop.stop_requested()) {
            const bool any = std::ranges::any_of(u->jobs, [](const JobsUi::Job& j) { return j.live; });
            if (!any) {
                u->cv.wait(lock, stop, [&] { return u->poke; });
            } else if (!u->poke) {
                const bool running = std::ranges::any_of(u->jobs, [](const JobsUi::Job& j) { return j.live && j.state == "RUNNING"; });
                u->cv.wait_for(lock, stop, std::chrono::milliseconds(poll_every_ms(u->poll_ms, running, now_ns() - u->quiet_since)), [&] { return u->poke; });
            }
            if (u->poke) u->quiet_since = now_ns();  // (a job submitted or cancelled: asked often again for a while)
            u->poke = false;
            if (stop.stop_requested()) return;
            u->looking = true;
            // Each folder's queue asked once (a machine each), the lock let go meanwhile.
            std::vector<std::string> dirs;
            for (const JobsUi::Job& j : u->jobs)
                if (j.live && std::ranges::find(dirs, j.dir) == dirs.end()) dirs.push_back(j.dir);
            for (const std::string& dir : dirs) {
                std::vector<std::string> ids;
                for (const JobsUi::Job& j : u->jobs)
                    if (j.live && j.dir == dir) ids.push_back(j.id);
                lock.unlock();
                std::vector<SchedJob> queue;
                std::string why;
                const bool listed = u->sched->list(dir, &queue, &why);
                // Those the queue has let go of: how they ended, from scontrol or sacct.
                // (One that could not be asked about, the machine gone meanwhile, is asked about again.)
                std::vector<std::pair<std::string, SchedJob>> gone;
                if (listed)
                    for (const std::string& id : ids)
                        if (std::ranges::none_of(queue, [&](const SchedJob& q) { return q.id == id || q.array == id; })) {
                            SchedJob s;
                            if (!u->sched->show(dir, id, &s)) s.state = "?";
                            gone.emplace_back(id, s);
                        }
                lock.lock();
                bool changed = false;
                for (JobsUi::Job& j : u->jobs) {
                    if (!j.live || j.dir != dir) continue;
                    if (std::ranges::find(ids, j.id) == ids.end()) continue;  // (submitted since the queue was asked: it is not known of there)
                    if (!listed) {
                        if (j.state != "?") u->said.emplace_back("Slurm's queue could not be read: " + why, kWarn);
                        changed |= j.state != "?";
                        j.state = "?";
                        continue;
                    }
                    std::vector<SchedJob> tasks;
                    const SchedJob* one = nullptr;
                    for (const SchedJob& q : queue) {
                        if (q.id == j.id) one = &q;
                        if (q.array == j.id) tasks.push_back(q);
                    }
                    const std::string was = j.state + "|" + folded(j.tasks);
                    if (one || !tasks.empty()) {
                        if (one) {
                            j.state = one->state;
                            if (!one->name.empty()) j.name = one->name;
                            if (!one->out.empty()) j.out = one->out;
                        } else {
                            j.state = std::ranges::any_of(tasks, [](const SchedJob& t) { return t.state == "RUNNING"; }) ? "RUNNING" : tasks.front().state;
                            if (!tasks.front().name.empty()) j.name = tasks.front().name;
                            for (const SchedJob& t : tasks)
                                if (!t.out.empty() && t.state == "RUNNING") j.out = t.out;
                        }
                        j.tasks = std::move(tasks);
                    } else {
                        for (const auto& [id, s] : gone)
                            if (id == j.id) {
                                j.state = s.state.empty() ? kJobEndUnknown : s.state;
                                if (!s.out.empty()) j.out = s.out;
                            }
                        j.tasks.clear();
                        if (j.state == "?" || slurm_live(j.state)) {  // (not in squeue's list yet, but scontrol has it: still waiting)
                            changed |= was != j.state + "|";
                            continue;
                        }
                        j.live = false;
                        u->said.emplace_back("Job " + j.id + (j.name.empty() ? "" : " (" + j.name + ")") + ": " + (j.state == "COMPLETED" ? "done" : j.state == kJobEndUnknown ? "ended; Slurm no longer says how" : j.state), j.state == "COMPLETED" ? kInfo : kWarn);
                    }
                    changed |= was != j.state + "|" + folded(j.tasks);
                }
                if (changed) ++u->gen, u->quiet_since = now_ns();
                if (changed || !u->said.empty()) post_wake(Wake::kJobs);
            }
            u->looking = false;
            post_wake(Wake::kJobs);
        }
    });
}

// "Slurm: Submit the file as a job": sbatch on the file in front (saved), in its folder.
void SlurmFeature::job_submit() {
    const Doc& d = *docs_.front_doc();
    const std::string path = d.ed.path;
    if (path.empty() || d.term) return status_.notify("The tab has no file to submit");
    if (d.ed.modified()) return status_.notify(base_name(path) + " has changes not saved: sbatch reads the file", kWarn);
    // (#SBATCH after the first command: sbatch takes no notice of it.)
    const std::string script = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 1u << 20));
    if (const std::vector<u32> late = slurm_late_directives(script); !late.empty())
        status_.notify("#SBATCH on line " + std::to_string(late.front()) + " comes after the first command: sbatch takes no notice of it", kWarn);
    jobs_start();
    JobsUi* u = ui_.get();
    const std::string dir = parent_of(path);
    {
        std::lock_guard lock(u->mu);
        ++u->asking;
    }
    u->asks.emplace_back([u, dir, path](std::stop_token) {
        std::string id, why;
        const bool ok = u->sched->submit(dir, path, &id, &why);
        SchedJob s;
        if (ok) u->sched->show(dir, id, &s);  // (where its output goes, said now: StdOut=)
        std::lock_guard lock(u->mu);
        --u->asking;
        if (!ok) {
            u->said.emplace_back("Not submitted: " + why, kError);
        } else {
            JobsUi::Job j;
            j.id = id;
            j.dir = dir;
            j.name = s.name.empty() ? base_name(path) : s.name;
            if (s.state != kJobEndUnknown) j.state = s.state;  // (not known yet, just submitted)
            j.out = s.out;
            u->jobs.push_back(std::move(j));
            u->said.emplace_back("Submitted batch job " + id, kInfo);
            ++u->gen;
            u->poke = true;
            u->cv.notify_all();
        }
        post_wake(Wake::kJobs);
    });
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

std::vector<Builds::Host::Job> SlurmFeature::jobs_rows() {
    std::vector<Builds::Host::Job> rows;
    if (!ui_) return rows;
    std::lock_guard lock(ui_->mu);
    for (auto it = ui_->jobs.rbegin(); it != ui_->jobs.rend(); ++it) {  // (the latest first)
        const JobsUi::Job& j = *it;
        Builds::Host::Job r;
        r.name = j.name;
        if (!j.tasks.empty()) {
            r.id = j.id + "_%a";
            r.state = folded(j.tasks);
        } else {
            r.id = j.id;
            r.state = j.state.empty() ? "\xE2\x80\xA6" : slurm_short_state(j.state);
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

// (The tests' jobsdump: each row as the Build tab has it, and the status bar's word.)
std::string SlurmFeature::jobs_dump() {
    std::string out;
    for (const Builds::Host::Job& r : jobs_rows()) out += (out.empty() ? "" : " | ") + r.id + " " + r.state + " " + r.name;
    const std::string w = jobs_word();
    return (out.empty() ? "no jobs" : out) + " ;; " + (w.empty() ? "no word" : w);
}

// The status bar's word: the latest job still in the queue, and its state.
std::string SlurmFeature::jobs_word() {
    if (!ui_) return {};
    std::lock_guard lock(ui_->mu);
    for (auto it = ui_->jobs.rbegin(); it != ui_->jobs.rend(); ++it)
        if (it->live) return it->id + " " + (it->tasks.empty() ? (it->state.empty() ? std::string("\xE2\x80\xA6") : slurm_short_state(it->state)) : folded(it->tasks));
    return {};
}

void SlurmFeature::job_follow(size_t i) {
    if (!ui_) return;
    std::string path, id;
    {
        std::lock_guard lock(ui_->mu);
        if (i >= ui_->jobs.size()) return;
        const JobsUi::Job& j = ui_->jobs[ui_->jobs.size() - 1 - i];
        path = on_machine(j.dir, j.out);
        id = j.id;
    }
    if (path.empty()) return status_.notify("Slurm has not said where job " + id + " writes its output");
    if (!docs_.open_file(path.c_str())) status_.notify("Job " + id + "'s log is not there yet: " + path, kWarn);
}

void SlurmFeature::job_cancel(size_t i) {
    if (!ui_) return;
    std::string id, dir;
    {
        std::lock_guard lock(ui_->mu);
        if (i >= ui_->jobs.size()) return;
        const JobsUi::Job& j = ui_->jobs[ui_->jobs.size() - 1 - i];
        if (!j.live) return status_.notify("Job " + j.id + " is not in the queue");
        id = j.id, dir = j.dir;
    }
    if (!status_.confirm("Cancel job " + id + "?", "Cancel it")) return;
    JobsUi* u = ui_.get();
    {
        std::lock_guard lock(u->mu);
        ++u->asking;
    }
    u->asks.emplace_back([u, id, dir](std::stop_token) {
        std::string why;
        const bool ok = u->sched->cancel(dir, id, &why);
        std::lock_guard lock(u->mu);
        --u->asking;
        if (!ok) u->said.emplace_back("Job " + id + " was not cancelled: " + why, kError);
        u->poke = true;
        u->cv.notify_all();
        post_wake(Wake::kJobs);
    });
}

// "Dump a batch job's GPU waves", for a job whose kernel hangs: its steps
// sent SIGQUIT (scancel --signal=QUIT, not its batch script), on which
// rocr-debug-agent, where the job loaded it (HSA_TOOLS_LIB), writes every
// wave to its stderr, the job's log; that opened as a GPU dump a moment
// later. Asked first: without the agent, SIGQUIT ends the program.
void SlurmFeature::job_dump_waves() {
    if (!ui_) return status_.notify("No batch job was submitted from here");
    struct Live {
        std::string id, dir, out, name;
    };
    std::vector<Live> live;
    {
        std::lock_guard lock(ui_->mu);
        for (auto it = ui_->jobs.rbegin(); it != ui_->jobs.rend(); ++it)
            if (it->live && it->state == "RUNNING") live.push_back({it->id, it->dir, on_machine(it->dir, it->out), it->name});
    }
    if (live.empty()) return status_.notify("No batch job is running");
    auto go = [this, live](int k) {
        if (k < 0 || static_cast<size_t>(k) >= live.size()) return;
        const Live j = live[static_cast<size_t>(k)];
        if (!status_.confirm("Send job " + j.id + "'s steps SIGQUIT?\nWith ROCm's rocr-debug-agent loaded (HSA_TOOLS_LIB) it writes its GPU's waves to the job's log; without it, the program ends.", "Send it", "Cancel", false)) return;
        JobsUi* u = ui_.get();
        {
            std::lock_guard lock(u->mu);
            ++u->asking;
        }
        u->asks.emplace_back([this, u, j](std::stop_token stop) {
            std::string why;
            const bool ok = u->sched->signal(j.dir, j.id, "QUIT", &why);
            {
                std::lock_guard lock(u->mu);
                --u->asking;
                if (!ok) u->said.emplace_back("Job " + j.id + " was not sent SIGQUIT: " + why, kError);
            }
            if (ok && !j.out.empty()) {
                // (The agent's writing, and the file system's catching up on a cluster: a moment.)
                for (int i = 0; i < 20 && !stop.stop_requested(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                tasks_.main_queue().post([this, path = j.out] { perf_.gpu_dump_open(path); });
            } else if (ok) {
                std::lock_guard lock(u->mu);
                u->said.emplace_back("Job " + j.id + " was sent SIGQUIT; Slurm has not said where its log is", kWarn);
            }
            post_wake(Wake::kJobs);
            post_wake(Wake::kRemote);
        });
    };
    if (live.size() == 1) return go(0);
    std::vector<std::string> items;
    for (const Live& l : live) items.push_back(l.id + "  " + l.name);
    status_.choose("Dump the GPU's waves of", std::move(items), go);
}

}  // namespace blit
