#include "pty.hpp"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string_view>

extern char** environ;

namespace blit {

std::string find_program(const std::string& name, const char* path) {
    if (name.find('/') != std::string::npos) return name;
    const std::string_view dirs = path && *path ? path : "/usr/bin:/bin";
    for (size_t at = 0; at <= dirs.size();) {
        const size_t colon = dirs.find(':', at);
        const std::string_view d = dirs.substr(at, colon == std::string_view::npos ? std::string_view::npos : colon - at);
        const std::string full = std::string(d.empty() ? "." : d) + "/" + name;
        struct stat st;
        if (::stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(full.c_str(), X_OK) == 0) return full;
        if (colon == std::string_view::npos) break;
        at = colon + 1;
    }
    return {};
}

std::vector<std::string> merged_env(const std::vector<std::string>* base, std::span<const std::string> env) {
    std::vector<std::string> envs;
    auto add = [&](std::string_view var) {
        const std::string_view key = var.substr(0, var.find('=') + 1);
        bool replaced = false;
        for (const std::string& mine : env) replaced |= mine.starts_with(key);
        if (!replaced) envs.emplace_back(var);
    };
    if (base) {
        for (const std::string& e : *base) add(e);
    } else {
        for (char** e = environ; e && *e; ++e) add(*e);
    }
    envs.insert(envs.end(), env.begin(), env.end());
    return envs;
}

void signal_group(pid_t pid, int sig, bool exited, int tty) {
    if (pid <= 0) return;
    if (tty >= 0)
        if (const pid_t front = ::tcgetpgrp(tty); front > 0 && front != pid) ::kill(-front, sig);
    ::kill(-pid, sig);
    // (Not again to one that its group's signal has reached: it could take the
    // second as another Ctrl+C.)
    if (!exited && ::getpgid(pid) != pid) ::kill(pid, sig);
}


bool pty_spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, unsigned rows, unsigned cols, Pty* out,
               std::string* err, const std::vector<std::string>* base) {
    if (argv.empty()) return *err = "nothing to run", false;
    const char* path = nullptr;
    if (base) {
        for (const std::string& e : *base)
            if (e.starts_with("PATH=")) path = e.c_str() + 5;
    } else {
        path = std::getenv("PATH");
    }
    const std::string program = find_program(argv[0], path);
    if (program.empty()) return *err = "cannot find " + argv[0], false;
    if (struct stat st{}; !cwd.empty() && (::stat(cwd.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || ::access(cwd.c_str(), X_OK) != 0)) {
        const int e = st.st_mode && !S_ISDIR(st.st_mode) ? ENOTDIR : errno;
        return *err = "cannot start " + argv[0] + " in " + cwd + ": " + std::strerror(e), false;
    }
    const int master = ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);  // (a program another thread starts meanwhile would hold it open)
    if (master < 0) return *err = std::string("cannot open a pseudo-terminal: ") + std::strerror(errno), false;
    // The program's end of it is opened here and not by the child, which could
    // only end with a number if it could not be.
    char name[128];
    const int slave = ::grantpt(master) == 0 && ::unlockpt(master) == 0 && ::ptsname_r(master, name, sizeof name) == 0 ? ::open(name, O_RDWR | O_NOCTTY | O_CLOEXEC) : -1;
    if (slave < 0) {
        *err = std::string("cannot open a pseudo-terminal: ") + std::strerror(errno);
        ::close(master);
        return false;
    }
    struct winsize ws{};
    ws.ws_row = static_cast<unsigned short>(rows ? rows : 24);
    ws.ws_col = static_cast<unsigned short>(cols ? cols : 80);
    ::ioctl(master, TIOCSWINSZ, &ws);

    // Everything the child needs, made before it exists.
    std::vector<std::string> args_store(argv.begin(), argv.end());
    std::vector<char*> args;
    for (std::string& a : args_store) args.push_back(a.data());
    args.push_back(nullptr);
    std::vector<std::string> envs = merged_env(base, env);
    std::vector<char*> envp;
    for (std::string& e : envs) envp.push_back(e.data());
    envp.push_back(nullptr);

    const int max_fd = static_cast<int>(std::clamp<long>(::sysconf(_SC_OPEN_MAX), 256, 4096));
    const pid_t pid = ::fork();
    if (pid < 0) {
        *err = std::string("cannot start ") + argv[0] + ": " + std::strerror(errno);
        ::close(slave), ::close(master);
        return false;
    }
    if (pid == 0) {
        // The child: a session of its own, the terminal its controlling
        // one, and it as its input, output and errors. (Only calls that
        // are safe after fork in a program with threads.)
        ::setsid();
        ::ioctl(slave, TIOCSCTTY, 0);
        ::ioctl(slave, TIOCSWINSZ, &ws);  // (macOS forgets the size given before the terminal's first open)
        ::fcntl(slave, F_SETFD, 0);  // (dup2 leaves the flag on one that is 0 to 2 already)
        ::dup2(slave, 0);
        ::dup2(slave, 1);
        ::dup2(slave, 2);
        if (slave > 2) ::close(slave);
        ::close(master);
        for (int fd = 3; fd < max_fd; ++fd) ::close(fd);  // (nothing of blit's is the shell's)
        if (!cwd.empty() && ::chdir(cwd.c_str()) != 0) {  // (looked at before: gone since, or shut to this program alone)
            constexpr char kWhy[] = "blit: this folder cannot be entered: ";
            (void)!::write(2, kWhy, sizeof kWhy - 1);
            (void)!::write(2, cwd.data(), cwd.size());
            (void)!::write(2, "\r\n", 2);
            ::_exit(126);
        }
        // (Signals the parent ignores are not the program's to ignore: blit's
        // agent ignores SIGHUP, and a shell that keeps an ignored hangup
        // ignored, as dash does, would pass that on to its jobs, which a
        // terminal hung up on would then not end.)
        ::signal(SIGPIPE, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGQUIT, SIG_DFL);
        ::signal(SIGCHLD, SIG_DFL);
        ::signal(SIGHUP, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        ::execve(program.c_str(), args.data(), envp.data());
        ::_exit(127);
    }
    ::close(slave);
    ::fcntl(master, F_SETFL, ::fcntl(master, F_GETFL) | O_NONBLOCK);
    out->pid = pid;
    out->fd = master;
    return true;
}

bool pipe_spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, bool quiet, Piped* out, std::string* err,
                const std::vector<std::string>* base, bool session) {
    // (A bare name is looked for on the PATH it is given: posix_spawnp looks
    // on this process's.)
    std::string first;
    if (cwd.empty() && !argv.empty())
        for (const std::string& e : env)
            if (e.starts_with("PATH=")) {
                first = find_program(argv[0], e.c_str() + 5);
                if (first.empty()) return *err = std::format("cannot run {}: {}", argv[0], std::strerror(ENOENT)), false;
            }
    int in[2], from[2], er[2] = {-1, -1};
    if (::pipe(in) != 0) return *err = "cannot make a pipe", false;
    if (::pipe(from) != 0) {
        ::close(in[0]), ::close(in[1]);
        return *err = "cannot make a pipe", false;
    }
    if (!quiet && ::pipe(er) != 0) {
        ::close(in[0]), ::close(in[1]), ::close(from[0]), ::close(from[1]);
        return *err = "cannot make a pipe", false;
    }
    for (const int fd : {in[1], from[0], er[0]}) {
        if (fd < 0) continue;
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
    // Into its folder by way of a shell (posix_spawn has no portable way),
    // which then becomes the program itself.
    std::vector<std::string> words;
    if (!cwd.empty()) words = {"/bin/sh", "-c", "cd \"$1\" && shift && exec \"$@\"", "sh", cwd};
    words.insert(words.end(), argv.begin(), argv.end());
    std::vector<char*> args;
    for (std::string& w : words) args.push_back(w.data());
    args.push_back(nullptr);
    std::vector<std::string> envs = merged_env(base, env);
    std::vector<char*> envp;
    for (std::string& e : envs) envp.push_back(e.data());
    envp.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, from[1], 1);
    if (quiet) posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    else posix_spawn_file_actions_adddup2(&fa, er[1], 2);
    for (const int fd : {in[0], from[1], er[1]})
        if (fd >= 0) posix_spawn_file_actions_addclose(&fa, fd);
    // (A process group of its own: what it starts in turn, a language
    // server's worker, is ended with it when blit goes.)
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, static_cast<short>((session ? POSIX_SPAWN_SETSID : POSIX_SPAWN_SETPGROUP) | POSIX_SPAWN_SETSIGDEF));
    posix_spawnattr_setpgroup(&attr, 0);
    {  // (what the agent ignores, a hangup above all, not ignored by what it starts)
        sigset_t def;
        sigemptyset(&def);
        for (const int sig : {SIGHUP, SIGTERM, SIGINT, SIGQUIT, SIGPIPE}) sigaddset(&def, sig);
        posix_spawnattr_setsigdefault(&attr, &def);
    }
    pid_t pid = 0;
    const int rc = ::posix_spawnp(&pid, first.empty() ? args[0] : first.c_str(), &fa, &attr, args.data(), envp.data());
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    ::close(in[0]), ::close(from[1]);
    if (er[1] >= 0) ::close(er[1]);
    if (rc != 0) {
        ::close(in[1]), ::close(from[0]);
        if (er[0] >= 0) ::close(er[0]);
        *err = std::format("cannot run {}: {}", words.empty() ? "" : words[0], std::strerror(rc));
        return false;
    }
    *out = {.pid = pid, .in = in[1], .out = from[0], .err = er[0]};
    return true;
}

void pty_resize(int fd, unsigned rows, unsigned cols, unsigned width_px, unsigned height_px) {
    struct winsize ws{};
    ws.ws_row = static_cast<unsigned short>(rows);
    ws.ws_col = static_cast<unsigned short>(cols);
    ws.ws_xpixel = static_cast<unsigned short>(width_px < 65536 ? width_px : 0);
    ws.ws_ypixel = static_cast<unsigned short>(height_px < 65536 ? height_px : 0);
    ::ioctl(fd, TIOCSWINSZ, &ws);
}

}  // namespace blit
