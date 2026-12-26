#include "process.hpp"

#if !defined(_WIN32)

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <chrono>
#include <cstring>
#include <string_view>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#include <unistd.h>

#include "paths.hpp"
#include "spawn.hpp"

extern char** environ;

namespace blit {
namespace {

void close_fd(int& fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
}

int status_of(int st) { return WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : kProcessFailed; }

// The PATH an environment gives (data() null: none, or blit's own).
std::string_view path_in(const std::vector<std::string>* env) {
    if (env)
        for (const std::string& e : *env)
            if (e.starts_with("PATH=")) return std::string_view(e).substr(5);
    return {};
}

// Where a bare name is on that PATH, seen from the folder the program starts
// in; "" on none of it. (posix_spawnp looks on blit's own PATH, whatever
// environment the program is given.)
std::string found_in(std::string_view path, const std::string& name, const std::string& cwd) {
    for (size_t at = 0; !name.empty() && at <= path.size();) {
        const size_t end = std::min(path.find(':', at), path.size());
        std::string dir(path.substr(at, end - at));
        at = end + 1;
        if (!dir.starts_with('/')) dir = (cwd.empty() ? "." : cwd) + (dir.empty() ? "" : "/" + dir);
        const std::string full = dir + "/" + name;
        if (is_program(full)) return full;
    }
    return {};
}

}  // namespace

// A pipe both of whose ends are close-on-exec from the start: the child's
// end goes to it by dup2, which clears the flag on the copy only.
bool pipe_cloexec(int fds[2]) {
#if defined(__APPLE__)
    if (::pipe(fds) != 0) return false;
    // (macOS has no pipe2: the window between these is the caller's thread
    // only, as every other start in blit goes through here and closes all
    // but 0, 1 and 2 in the child.)
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
#else
    return ::pipe2(fds, O_CLOEXEC) == 0;
#endif
}

i64 process_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool process_start(const ProcessSpec& spec, Process* p, std::string* why) {
    *p = {};
    auto fail = [&](int e) {
        if (why) *why = std::strerror(e);
        errno = e;
        return false;
    };
    if (spec.argv.empty()) return fail(EINVAL);
    int in[2] = {-1, -1}, out[2] = {-1, -1}, err[2] = {-1, -1};
    auto close_all = [&] {
        for (int* fds : {in, out, err}) close_fd(fds[0]), close_fd(fds[1]);
    };
    if ((spec.in == Stdio::kPipe && !pipe_cloexec(in)) || (spec.out == Stdio::kPipe && !pipe_cloexec(out)) ||
        (spec.err == Stdio::kPipe && !pipe_cloexec(err))) {
        const int e = errno;
        close_all();
        return fail(e);
    }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    switch (spec.in) {
        case Stdio::kNull: posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0); break;
        case Stdio::kPipe: posix_spawn_file_actions_adddup2(&fa, in[0], 0); break;
        case Stdio::kFile: posix_spawn_file_actions_addopen(&fa, 0, spec.in_file.c_str(), O_RDONLY, 0); break;
        default: break;
    }
    switch (spec.out) {
        case Stdio::kNull: posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0); break;
        case Stdio::kPipe: posix_spawn_file_actions_adddup2(&fa, out[1], 1); break;
        default: break;
    }
    switch (spec.err) {
        case Stdio::kNull: posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0); break;
        case Stdio::kPipe: posix_spawn_file_actions_adddup2(&fa, err[1], 2); break;
        case Stdio::kOut: posix_spawn_file_actions_adddup2(&fa, 1, 2); break;
        case Stdio::kAppend: posix_spawn_file_actions_addopen(&fa, 2, spec.log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644); break;
        case Stdio::kInherit:
        case Stdio::kFile: break;
    }
    if (!spec.cwd.empty()) {
#if defined(__APPLE__) && defined(__MAC_26_0) && __MAC_OS_X_VERSION_MIN_REQUIRED >= __MAC_26_0
        posix_spawn_file_actions_addchdir(&fa, spec.cwd.c_str());
#else
        posix_spawn_file_actions_addchdir_np(&fa, spec.cwd.c_str());
#endif
    }
    posix_spawnattr_t attr;
    spawn_attr_init(&attr);
    short flags = 0;
#if defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#elif defined(__GLIBC__)
    posix_spawn_file_actions_addclosefrom_np(&fa, 3);  // (glibc: the same, as the last of the file actions)
#endif
    if (spec.session) {
        flags |= POSIX_SPAWN_SETSID;
    } else if (spec.group) {
        flags |= POSIX_SPAWN_SETPGROUP;
        posix_spawnattr_setpgroup(&attr, 0);
    }
    spawn_attr_flags(&attr, flags);
    std::vector<char*> args;
    args.reserve(spec.argv.size() + 1);
    for (const std::string& a : spec.argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    std::vector<char*> envp;
    if (spec.env) {
        envp.reserve(spec.env->size() + 1);
        for (const std::string& e : *spec.env) envp.push_back(const_cast<char*>(e.c_str()));
        envp.push_back(nullptr);
    }
    char** const env = spec.env ? envp.data() : environ;
    pid_t pid = -1;
    int rc = ENOENT;
    if (spec.argv[0].find('/') != std::string::npos) rc = ::posix_spawn(&pid, args[0], &fa, &attr, args.data(), env);
    else if (const std::string_view path = path_in(spec.env); path.data() == nullptr) rc = ::posix_spawnp(&pid, args[0], &fa, &attr, args.data(), env);
    else if (const std::string at = found_in(path, spec.argv[0], spec.cwd); !at.empty()) rc = ::posix_spawnp(&pid, at.c_str(), &fa, &attr, args.data(), env);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    close_fd(in[0]), close_fd(out[1]), close_fd(err[1]);
    if (rc != 0) {
        close_all();
        return fail(rc);
    }
    p->pid = pid;
    p->in = in[1], p->out = out[0], p->err = err[0];
    p->group = spec.group || spec.session;
    return true;
}

int process_wait(pid_t pid, int ms) {
    if (pid <= 0) return kProcessFailed;
    int st = 0;
    if (ms < 0) {
        for (;;) {
            const pid_t r = ::waitpid(pid, &st, 0);
            if (r == pid) return status_of(st);
            if (r < 0 && errno != EINTR) return kProcessFailed;
        }
    }
    const i64 until = process_now_ms() + ms;
    for (;;) {
        const pid_t r = ::waitpid(pid, &st, WNOHANG);
        if (r == pid) return status_of(st);
        if (r < 0 && errno != EINTR) return kProcessFailed;
        if (process_now_ms() >= until) return kProcessRunning;
        ::usleep(2000);
    }
}

void process_kill(const Process& p, int sig) {
    if (p.pid > 0) ::kill(p.group ? -p.pid : p.pid, sig);
}

int process_end(const Process& p, int asked_ms, int alone_ms) {
    return process_end_by([&](int ms) { return process_wait(p.pid, ms); }, [&](int sig) { process_kill(p, sig); }, asked_ms, alone_ms);
}

int process_end_by(const std::function<int(int ms)>& wait, const std::function<void(int sig)>& kill, int asked_ms, int alone_ms) {
    int code = wait(alone_ms);
    if (code != kProcessRunning) return code;
    if (asked_ms > 0) {
        kill(SIGTERM);
        code = wait(asked_ms);
        if (code != kProcessRunning) return code;
    }
    kill(SIGKILL);
    return wait(3000);  // (only reaped: and one the system cannot let go of yet holds nobody up for good)
}

bool write_whole(int fd, std::string_view bytes) {
    while (!bytes.empty()) {
        const ssize_t k = ::write(fd, bytes.data(), bytes.size());
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        bytes.remove_prefix(static_cast<size_t>(k));
    }
    return true;
}

void process_read_all(int fd, std::string* out, i64 until_ms, std::stop_token stop, size_t most) {
    char buf[16384];
    for (;;) {
        const i64 now = process_now_ms();
        if (now >= until_ms || stop.stop_requested()) return;
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, static_cast<int>(std::min<i64>(until_ms - now + 1, stop.stop_possible() ? 200 : 1000)));
        if (r < 0 && errno != EINTR) return;
        if (r <= 0) continue;
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k == 0 || (k < 0 && errno != EINTR && errno != EAGAIN)) return;
        if (k > 0) out->append(buf, static_cast<size_t>(k));
        if (out->size() > most) return;
    }
}

int process_run(ProcessSpec spec, std::string* out, int ms, std::stop_token stop, std::string_view input, std::string* err) {
    if (out) out->clear();
    if (err) err->clear();
    if (spec.in == Stdio::kPipe && input.empty()) spec.in = Stdio::kNull;
    if (!out && spec.out == Stdio::kPipe) spec.out = Stdio::kNull;
    if (!err && spec.err == Stdio::kPipe) spec.err = Stdio::kNull;
    if ((ms > 0 || stop.stop_possible()) && !spec.session) spec.group = true;  // (one that may be ended before its time is killed whole, with what it started)
    Process p;
    if (!process_start(spec, &p, nullptr)) return kProcessFailed;
    const i64 until = ms > 0 ? process_now_ms() + ms : INT64_MAX;
    size_t wrote = 0;
    i64 ended = 0, heard = 0;  // (when it was seen to have ended, and when its output last said something since)
    if (p.in >= 0) ::fcntl(p.in, F_SETFL, ::fcntl(p.in, F_GETFL) | O_NONBLOCK);
    bool late = false;
    while (p.in >= 0 || p.out >= 0 || p.err >= 0) {
        const i64 now = process_now_ms();
        if (now >= until || stop.stop_requested()) {
            late = true;
            break;
        }
        // Its output's end is that of every program that has it open, one it
        // left running too (MATLAB's first since the Mac started leaves its
        // service, for good). Once it has ended itself: what is still to be
        // read, until half a second is quiet, three at most.
        if (siginfo_t info{}; !ended && ::waitid(P_PID, static_cast<id_t>(p.pid), &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid != 0) ended = heard = now;
        if (ended && (now - heard >= 500 || now - ended >= 3000)) break;
        pollfd fds[3];
        int n = 0;
        if (p.in >= 0) fds[n++] = {p.in, POLLOUT, 0};
        if (p.out >= 0) fds[n++] = {p.out, POLLIN, 0};
        if (p.err >= 0) fds[n++] = {p.err, POLLIN, 0};
        const int r = ::poll(fds, static_cast<nfds_t>(n), static_cast<int>(std::min<i64>(until - now + 1, 200)));
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        for (int k = 0; k < n; ++k) {
            if (!fds[k].revents) continue;
            if (fds[k].fd == p.in) {
                const ssize_t w = ::write(p.in, input.data() + wrote, input.size() - wrote);
                if (w > 0) wrote += static_cast<size_t>(w);
                if (wrote >= input.size() || (w < 0 && errno != EINTR && errno != EAGAIN)) close_fd(p.in);  // (all of it, or it reads no more)
                continue;
            }
            const bool is_out = fds[k].fd == p.out;
            int& fd = is_out ? p.out : p.err;
            std::string* to = is_out ? out : err;
            char buf[16384];
            const ssize_t got = ::read(fd, buf, sizeof buf);
            if (got > 0) to->append(buf, static_cast<size_t>(got)), heard = process_now_ms();
            if (got == 0 || (got < 0 && errno != EINTR && errno != EAGAIN) || to->size() > (64u << 20)) close_fd(fd);
        }
    }
    close_fd(p.in), close_fd(p.out), close_fd(p.err);
    if (!late) {
        // (its output closed: now its end, in the time that is left)
        for (;;) {
            const i64 left = until == INT64_MAX ? -1 : std::max<i64>(0, until - process_now_ms());
            const int code = process_wait(p.pid, stop.stop_possible() ? static_cast<int>(left < 0 ? 200 : std::min<i64>(left, 200)) : static_cast<int>(left));
            if (code != kProcessRunning) return code;
            if (stop.stop_requested() || (until != INT64_MAX && process_now_ms() >= until)) break;
        }
    }
    process_kill(p, SIGKILL);
    (void)process_wait(p.pid);  // (killed: only reaped)
    return kProcessKilled;
}

bool process_start_apart(const std::vector<std::string>& argv, const std::string& cwd) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.cwd = cwd;
    spec.in = spec.out = spec.err = Stdio::kNull;
    spec.session = true;
    Process p;
    if (!process_start(spec, &p)) return false;
    // (Waited for by a thread of its own, which nothing waits for: blit's
    // child still, but never its zombie, and it goes on after blit.)
    std::thread([pid = p.pid] { (void)process_wait(pid); }).detach();
    return true;
}

std::vector<std::string> process_args(pid_t pid) {
    std::vector<std::string> out;
    std::string buf;
    size_t at = 0, count = ~size_t{0};
#if defined(__APPLE__)
    int max = 0;
    size_t size = sizeof max;
    int which[2] = {CTL_KERN, KERN_ARGMAX};
    if (::sysctl(which, 2, &max, &size, nullptr, 0) != 0 || max <= 0) return out;
    buf.resize(static_cast<size_t>(max));
    int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid};
    size = buf.size();
    if (::sysctl(mib, 3, buf.data(), &size, nullptr, 0) != 0 || size < sizeof(int)) return out;
    buf.resize(size);
    int argc = 0;
    std::memcpy(&argc, buf.data(), sizeof argc);
    count = static_cast<size_t>(std::max(argc, 0));
    at = buf.find('\0', sizeof argc);  // (after the program's path, and the padding after it)
    while (at < buf.size() && buf[at] == '\0') ++at;
#elif defined(__linux__)
    const int fd = ::open(("/proc/" + std::to_string(pid) + "/cmdline").c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return out;
    char chunk[4096];
    for (ssize_t k; (k = ::read(fd, chunk, sizeof chunk)) > 0;) buf.append(chunk, static_cast<size_t>(k));
    ::close(fd);
#else
    (void)pid;
#endif
    while (out.size() < count && at < buf.size()) {
        const size_t end = std::min(buf.find('\0', at), buf.size());
        out.emplace_back(buf, at, end - at);
        at = end + 1;
    }
    return out;
}

}  // namespace blit

#endif
