#pragma once
// TaskRunner: work done apart from the frame. A command in a terminal
// tab, a program on a machine, work on a worker thread or on the one
// that reaches other machines, each giving back what is to run on the
// main thread, and the main thread's queue itself.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "runningjobs.hpp"

namespace blit {

class MainQueue;

class TaskRunner {
public:
    virtual ~TaskRunner() = default;

    // A command run in a terminal tab of the build panel, in `dir`, titled
    // `title`; `ended` given its exit status on the main thread, however it
    // ends: kClosed if its tab was closed first (or another run took its
    // place there), when what it wrote is not whole.
    static constexpr int kClosed = 129;  // (128 + SIGHUP, as a shell says it: its program was hung up on)
    virtual void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int status)> ended = {}) = 0;

    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread. (Of this one's, the first 64 MB; `whole`:
    // all of it, however much.)
    virtual void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done, bool whole = false) = 0;

    // (The tests: the main loop turned until `done` says so, false at the
    // limit.)
    virtual bool settle_until(const std::function<bool()>& done, u64 limit_ms) = 0;

    // `work` run on the worker that reads and writes files on other machines
    // (after what it was asked before), what it gives back then run on the
    // main thread (false: there is none, a build without other machines,
    // and it was not taken).
    virtual bool remote_errand(std::function<std::function<void()>(std::stop_token)> work) = 0;

    // `work` run on a worker thread, what it gives back then run on the main
    // thread. Where a feature's work goes that begins and ends (a program
    // run, a file read): no thread, lock or list of its own. The work stops
    // when blit closes, or when the source given back is asked to (what it
    // gives is run then too: it says itself whether it is still wanted).
    // (On the list of running jobs by the note said as it began: runningjobs.hpp.)
    std::stop_source job(std::function<std::function<void()>(std::stop_token)> work) {
        const u64 id = running_jobs().work("work of blit's own", {kThreads});
        return telling_job([id, work = std::move(work)](std::stop_token stop, const Tell&) -> std::function<void()> {
            return [id, then = work(std::move(stop))] { running_jobs().work_over(id, then); };
        });
    }
    // The same, for work that says how far it is: what it tells is run on
    // the main thread meanwhile, in order, all of it before what it gives back.
    using Tell = std::function<void(std::function<void()>)>;
    virtual std::stop_source telling_job(std::function<std::function<void()>(std::stop_token, const Tell& tell)> work) = 0;

    // The same, on the list of running jobs by what it says of itself: for
    // work a person would ask after (a check, a run, a search through much).
    // Its stop, if it gives none, is the source given back: what the work
    // gives back is then run, stopped or not, and has to say so itself.
    std::stop_source telling_job(JobFacts facts, std::function<std::function<void()>(std::stop_token, const Tell& tell)> work) {
        const bool own_stop = facts.stop != nullptr;
        facts.waits.push_back(kThreads);
        const u64 id = running_jobs().begin(std::move(facts));
        std::stop_source source = telling_job([id, work = std::move(work)](std::stop_token stop, const Tell& tell) -> std::function<void()> {
            return [id, then = work(std::move(stop), tell)] {
                running_jobs().end(id);
                if (then) then();
            };
        });
        if (!own_stop) running_jobs().set_stop(id, [source]() mutable { source.request_stop(); });
        return source;
    }
    std::stop_source job(JobFacts facts, std::function<std::function<void()>(std::stop_token)> work) {
        return telling_job(std::move(facts), [work = std::move(work)](std::stop_token stop, const Tell&) { return work(std::move(stop)); });
    }
    static constexpr const char* kThreads = "c and c++ tools";  // (the tests' waits' word for the threads these are on: App::busy_now)

    // The two above by where the work is: `far`, it waits on another machine;
    // else on a worker of its own, so that it waits for nothing asked of one.
    // False: another machine's, and there is no worker for those.
    bool job_at(bool far, std::function<std::function<void()>(std::stop_token)> work) {
        if (far) return remote_errand(std::move(work));
        job(std::move(work));
        return true;
    }

    // A file made for one tab (Doc::made_file) removed, wherever it is.
    void forget_made(const std::string& path) {
        (void)job_at(is_remote(path), [path](std::stop_token) -> std::function<void()> {
            fs_forget_made(path);
            return {};
        });
    }

    // The main thread's queue, which a worker posts to.
    virtual MainQueue& main_queue() = 0;
};

}  // namespace blit
