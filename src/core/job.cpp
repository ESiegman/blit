#include "job.hpp"
#include "fsio.hpp"  // (errno_text)

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>

#if !defined(_WIN32)
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#include <sys/wait.h>
#include <unistd.h>

#include "missing.hpp"
#include "process.hpp"
#include "threadstart.hpp"

extern char** environ;

#endif

namespace blit {

// The most of a program's output that is kept when it is not passed on as it comes (each of stdout and stderr).
static constexpr size_t kMaxOutput = 64u << 20;

Jobs::Jobs() = default;

Jobs::Job::~Job() {
    if (thread.joinable()) thread.join();
#if !defined(_WIN32)
    if (wake[0] >= 0) close(wake[0]);
    if (wake[1] >= 0) close(wake[1]);
#endif
}

Jobs::~Jobs() {
    stop_all();
    jobs_.clear();  // (each thread is waited for: a job that will not end is killed, see run())
}

void Jobs::set_notify(std::function<void()> fn) {
    std::lock_guard lock(mu_);
    notify_ = std::move(fn);
}

void Jobs::push(JobEvent e) {
    std::function<void()> tell;
    {
        std::lock_guard lock(mu_);
        // Told once for a run of events: take() takes all that are waiting,
        // so a program that pours out output is not one wake-up per read.
        if (events_.empty()) tell = notify_;
        events_.push_back(std::move(e));
    }
    if (tell) tell();
}

bool Jobs::waiting() const {
    std::lock_guard lock(mu_);
    return !events_.empty();
}

std::vector<JobEvent> Jobs::take() {
    std::vector<JobEvent> out;
    {
        std::lock_guard lock(mu_);
        out.swap(events_);
    }
    // Jobs that have ended are let go of here, on the thread that started them.
    std::erase_if(jobs_, [](const std::unique_ptr<Job>& j) { return j->done.load(); });
    return out;
}

u64 Jobs::start(JobSpec spec, bool now) {
    auto job = std::make_unique<Job>();
    job->id = next_++;
    Job* j = job.get();
#if !defined(_WIN32)
    if (pipe_cloexec(j->wake))
        for (const int fd : j->wake) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
#endif
    ++running_;
    if (held_ && !now) j->held = std::move(spec);
    else j->thread = jthread_start([this, j, s = std::move(spec)](std::stop_token st) mutable { run(j, std::move(s), std::move(st)); });
    jobs_.push_back(std::move(job));
    return j->id;
}

void Jobs::hold() { held_ = true; }

void Jobs::release() {
    held_ = false;
    for (const std::unique_ptr<Job>& job : jobs_) {
        if (!job->held) continue;
        Job* j = job.get();
        if (j->held_stopped) {  // (asked to end before it began: not run at all, and ended as a program SIGTERM ends)
            JobEvent e;
            e.id = j->id;
            e.code = 128 + SIGTERM;
            std::function<void(JobEvent&&)> sink = std::move(j->held->sink);
            j->held.reset();
            --running_;
            j->done = true;
            if (sink) sink(std::move(e));
            else push(std::move(e));
            continue;
        }
        j->thread = jthread_start([this, j, s = std::move(*j->held)](std::stop_token st) mutable { run(j, std::move(s), std::move(st)); });
        j->held.reset();
    }
}

bool Jobs::stop(u64 id) {
    for (const std::unique_ptr<Job>& j : jobs_)
        if (j->id == id && !j->done.load()) {
            if (j->held) {
                j->held_stopped = true;
                return true;
            }
            j->thread.request_stop();
#if !defined(_WIN32)
            {
                std::lock_guard lock(j->pid_mu);
                if (const int pid = j->pid.load(); pid > 0) kill(-pid, SIGTERM);  // (its group: what it started too)
            }
            if (j->wake[1] >= 0) (void)!write(j->wake[1], "x", 1);
#endif
            return true;
        }
    return false;
}

void Jobs::stop_all() {
    for (const std::unique_ptr<Job>& j : jobs_)
        if (!j->done.load()) stop(j->id);
}

#if defined(_WIN32)

void Jobs::run(Job* job, JobSpec, std::stop_token) {
    JobEvent e;
    e.id = job->id;
    e.code = -1;
    e.err = "running programs is not there yet on Windows";
    --running_;
    job->done = true;
    push(std::move(e));
}

#else

void Jobs::run(Job* job, JobSpec spec, std::stop_token stop) {
    JobEvent last;
    last.id = job->id;
    last.kind = JobEvent::kExit;
    last.code = -1;
    // (A job with a sink of its own gives it what happens, here on its thread; the rest are queued for take().)
    auto give = [&](JobEvent e) {
        if (spec.sink) spec.sink(std::move(e));
        else push(std::move(e));
    };
    auto finish = [&] {
        --running_;
        job->done = true;
        give(std::move(last));
    };
    if (spec.argv.empty() || spec.argv[0].empty()) {
        last.err = "no program to run";
        return finish();
    }
    if (spec.late_env) {
        for (std::string& more : spec.late_env(stop)) spec.env.push_back(std::move(more));
        if (stop.stop_requested()) {  // (asked to end while that was waited for: not run)
            last.code = 128 + SIGTERM;
            return finish();
        }
    }
    // The environment: this process's, with the job's own on top.
    std::vector<std::string> env;
    for (char** e = environ; e && *e; ++e) {
        const std::string_view var(*e);
        const std::string_view name = var.substr(0, var.find('=') + 1);
        bool replaced = false;
        for (const std::string& mine : spec.env) replaced |= std::string_view(mine).starts_with(name);
        if (!replaced) env.emplace_back(var);
    }
    for (const std::string& mine : spec.env) env.push_back(mine);
    // (In a process group of its own, which it leads: asked to end, the
    // program and what it started end together, nothing left running.)
    ProcessSpec run;
    run.argv = spec.argv;
    run.cwd = spec.cwd;
    run.env = &env;
    run.in = run.out = run.err = Stdio::kPipe;
    run.group = true;
    Process p;
    if (!process_start(run, &p)) {
        const int rc = errno;
        // (A folder that is not there fails as the program would: the folder is to blame.)
        struct stat st;
        if (!spec.cwd.empty() && (::stat(spec.cwd.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)))
            last.err = "cannot run " + spec.argv[0] + " in " + spec.cwd + ": no such folder" +
                       (spec.cwd.find("://") != std::string::npos ? " here (programs are run on this machine)" : "");
        else if (rc == ENOENT && spec.argv[0].find('/') == std::string::npos)
            last.err = not_installed(spec.argv[0], {});  // (not on the PATH: what runs through here, blit runs as asked)
        else
            last.err = "cannot run " + spec.argv[0] + ": " + errno_text(rc);
        return finish();
    }
    for (const int fd : {p.in, p.out, p.err}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    const pid_t pid = p.pid;
    job->pid = pid;
    if (stop.stop_requested()) kill(-pid, SIGTERM);  // (asked to end before it had begun)

    size_t sent = 0;
    bool in_open = true, out_open = true, err_open = true;
    if (spec.input.empty()) close(p.in), in_open = false;
    char buf[65536];
    // Once it has been asked to end it gets a moment to, by the clock (one
    // that goes on writing never lets a wait run out); then it is killed, and
    // whatever it left holding its pipes open is not waited for.
    constexpr u64 kMomentNs = 300'000'000ull;
    u64 asked_ns = 0, killed_ns = 0;
    bool killed = false;
    // A program that has ended, its output still held open by one it left in
    // the background ("daemon &"), is not waited for until that one ends too:
    // what comes is read until nothing has for a while, and not for long.
    constexpr u64 kQuietNs = 500'000'000ull, kLeftNs = 3'000'000'000ull;
    u64 left_ns = 0, heard_ns = 0;
    int pidfd = -1;  // (readable once it ends; without one it is looked at more and more seldom, up to twice a second)
#if defined(__linux__) && defined(SYS_pidfd_open)
    pidfd = static_cast<int>(::syscall(SYS_pidfd_open, pid, 0));
#endif
    int look_ms = 1;
    while (out_open || err_open) {
        // (A job asked to stop is looked at every 50 ms; one that is not
        // sleeps until its program says something or stop() wakes it.)
        const bool stopping = stop.stop_requested();
        pollfd fds[5] = {{in_open ? p.in : -1, POLLOUT, 0},
                         {out_open ? p.out : -1, POLLIN, 0},
                         {err_open ? p.err : -1, POLLIN, 0},
                         {stopping ? -1 : job->wake[0], POLLIN, 0},
                         {left_ns ? -1 : pidfd, POLLIN, 0}};
        const int n = ::poll(fds, 5, stopping || left_ns ? 50 : pidfd >= 0 ? -1 : look_ms);
        if (n < 0 && errno != EINTR) break;
        look_ms = std::min(look_ms * 2, 500);
        if (!left_ns && (pidfd < 0 || (n > 0 && fds[4].revents))) {
            siginfo_t info{};
            if (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid != 0) left_ns = heard_ns = now_ns();
        }
        if (stopping) {
            const u64 now = now_ns();
            if (!asked_ns) asked_ns = now;
            if (killed && now - killed_ns >= kMomentNs / 3) break;
            if (!killed && now - asked_ns >= kMomentNs) {
                kill(-pid, SIGKILL);
                killed = true;
                killed_ns = now;
            }
        }
        if (in_open && (fds[0].revents & (POLLOUT | POLLERR | POLLHUP))) {
            const ssize_t w = write(p.in, spec.input.data() + sent, spec.input.size() - sent);
            if (w > 0) sent += static_cast<size_t>(w);
            if (sent >= spec.input.size() || (w < 0 && errno != EAGAIN && errno != EINTR)) close(p.in), in_open = false;
        }
        auto drain = [&](int fd, std::string& into, bool& open, bool stream, u8 kind) {
            for (int part = 0; part < 64; ++part) {  // (then the rest is looked at again: its other output, and whether it is to stop)
                const ssize_t r = read(fd, buf, sizeof buf);
                if (r > 0) {
                    if (left_ns) heard_ns = now_ns();
                    if (stream) {
                        JobEvent e;
                        e.id = job->id;
                        e.kind = kind;
                        e.out.assign(buf, static_cast<size_t>(r));
                        give(std::move(e));
                    } else {
                        if (into.size() < kMaxOutput) {
                            into.append(buf, std::min<size_t>(static_cast<size_t>(r), kMaxOutput - into.size()));
                            if (into.size() >= kMaxOutput) into += "\n[blit: output cut at 64 MB]\n";
                        }
                    }
                } else if (r == 0 || (errno != EAGAIN && errno != EINTR)) {
                    close(fd);
                    open = false;
                    return;
                } else {
                    return;
                }
            }
        };
        if (out_open && (fds[1].revents & (POLLIN | POLLERR | POLLHUP))) drain(p.out, last.out, out_open, spec.stream_out, JobEvent::kOut);
        if (err_open && (fds[2].revents & (POLLIN | POLLERR | POLLHUP))) drain(p.err, last.err, err_open, spec.stream_err, JobEvent::kErr);
        if (const u64 now = now_ns(); left_ns && (now - heard_ns >= kQuietNs || now - left_ns >= kLeftNs)) break;
    }
    if (in_open) close(p.in);
    if (out_open) close(p.out);
    if (err_open) close(p.err);
    int status = 0;
    // Waited for without letting go of it, so that stop() can still signal
    // it; then reaped, and forgotten, under the lock. Not in a wait that
    // blocks: a program that closed its pipes and runs on (it went into the
    // background, or shut its output) would hold this thread, and quitting,
    // for ever. So its end is waited for with poll (on Linux its pidfd, which
    // is readable once it ends; else looked at more and more seldom, up to
    // 5 times a second), and once it has been asked to stop it gets the same
    // moment to as above, then is killed; one that even then does not end
    // (stuck in the kernel) is let go of after a second.
    siginfo_t info{};
    bool ended = false;
    for (int nap_ms = 1, stop_ms = 0;;) {
        info.si_pid = 0;
        const int r = waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 || info.si_pid != 0) {
            ended = r == 0 || errno == ECHILD;
            break;
        }
        const bool stopping = stop.stop_requested();
        if (stopping) {
            if (stop_ms >= 300 && !killed) kill(-pid, SIGKILL), killed = true, stop_ms = 0;
            else if (killed && stop_ms >= 1000) break;  // (not reaped: let go of)
        }
        pollfd fds[2] = {{pidfd, POLLIN, 0}, {stopping ? -1 : job->wake[0], POLLIN, 0}};
        const int wait_ms = stopping ? 50 : pidfd >= 0 ? -1 : nap_ms;
        ::poll(fds, 2, wait_ms);
        if (stopping) stop_ms += 50;
        nap_ms = std::min(nap_ms * 2, 200);
    }
    if (pidfd >= 0) close(pidfd);
    {
        std::lock_guard lock(job->pid_mu);
        if (ended)
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        job->pid = 0;
    }
    last.code = !ended ? -1 : WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
    finish();
}

#endif

}  // namespace blit
