#include "loginpath.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common.hpp"

namespace blit {
namespace {

constexpr const char* kLaunchdPath = "/usr/bin:/bin:/usr/sbin:/sbin";
constexpr const char* kMark = "__blit_env__";

std::string kept_file() {
    std::string dir;
    if (const char* d = std::getenv("BLIT_CACHE_DIR"); d && *d) dir = d;
#if defined(__APPLE__)
    else if (const char* home = std::getenv("HOME"); home && *home) dir = std::string(home) + "/Library/Caches/blit";
#else
    else if (const char* x = std::getenv("XDG_CACHE_HOME"); x && *x) dir = std::string(x) + "/blit";
    else if (const char* home = std::getenv("HOME"); home && *home) dir = std::string(home) + "/.cache/blit";
#endif
    else return {};
    return dir + "/login-env";
}

// An environment as `env -0` gives it: NAME=value entries, NUL after each.
// Only one with a PATH is one.
std::vector<std::string> entries(std::string_view text) {
    std::vector<std::string> out;
    bool path = false;
    while (!text.empty()) {
        const size_t nul = text.find('\0');
        const std::string_view e = text.substr(0, nul);
        text = nul == std::string_view::npos ? std::string_view{} : text.substr(nul + 1);
        const size_t eq = e.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;
        if (e.starts_with("PATH=")) path = e.find(':') != std::string_view::npos;
        out.emplace_back(e);
    }
    if (!path) out.clear();
    return out;
}

std::vector<std::string> read_kept(const std::string& file) {
    std::string out;
    if (FILE* f = std::fopen(file.c_str(), "rb")) {
        char buf[8192];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0 && out.size() < (1u << 20);) out.append(buf, n);
        std::fclose(f);
    }
    return entries(out);
}

std::string joined(const std::vector<std::string>& env) {
    std::string out;
    for (const std::string& e : env) out += e + '\0';
    return out;
}

// (Only the user may read it, nor the folders made for it: a login
// shell's environment can hold tokens and keys, GITHUB_TOKEN, AWS_*.)
void keep(const std::string& file, const std::string& text) {
    for (size_t slash = file.find('/', 1); slash != std::string::npos; slash = file.find('/', slash + 1))
        ::mkdir(file.substr(0, slash).c_str(), 0700);  // (each folder on the way that is not there yet)
    const std::string tmp = file + ".new";
    ::unlink(tmp.c_str());  // (one left from before, or put there: made afresh, as no link)
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return;
    bool ok = true;
    for (size_t at = 0; ok && at < text.size();) {
        const ssize_t n = ::write(fd, text.data() + at, text.size() - at);
        if (n <= 0 && errno != EINTR) ok = false;
        else if (n > 0) at += static_cast<size_t>(n);
    }
    ok = ::close(fd) == 0 && ok;
    if (!ok || ::rename(tmp.c_str(), file.c_str()) != 0) ::unlink(tmp.c_str());
}

std::string shell() {
    if (const char* s = std::getenv("SHELL"); s && *s == '/') return s;
    if (const passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_shell && *pw->pw_shell == '/') return pw->pw_shell;
#if defined(__APPLE__)
    return "/bin/zsh";
#else
    return "/bin/sh";
#endif
}

// The environment an interactive login shell ends up with (its startup
// files may print things of their own: what follows the mark is it):
// asked (the shell started, nothing waited for), then its answer taken,
// waiting for it until wait_ms after it was asked.
struct Asked {
    pid_t pid = -1;
    int fd = -1;
    u64 until = 0;
};

Asked ask_shell_start(int wait_ms) {
    int out[2];
    if (::pipe(out) != 0) return {};
    const std::string sh = shell();
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(out[0]);
        ::close(out[1]);
        return {};
    }
    if (pid == 0) {
        ::setsid();  // (no terminal: an interactive shell must not wait on one)
        const int null = ::open("/dev/null", O_RDWR);
        if (null >= 0) {
            ::dup2(null, 0);
            ::dup2(null, 2);
        }
        ::dup2(out[1], 1);
        ::close(out[0]);
        ::close(out[1]);
        const std::string cmd = std::string("printf '\\n") + kMark + "'; env -0";
        ::execl(sh.c_str(), sh.c_str(), "-l", "-i", "-c", cmd.c_str(), static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(out[1]);
    ::fcntl(out[0], F_SETFD, FD_CLOEXEC);  // (not handed to what blit starts meanwhile)
    return {pid, out[0], now_ns() + static_cast<u64>(wait_ms) * 1'000'000ull};
}

std::vector<std::string> ask_shell_end(Asked& a) {
    if (a.pid <= 0) return {};
    std::string text;
    char buf[4096];
    for (;;) {
        const u64 t = now_ns();
        if (t >= a.until) break;
        pollfd p{a.fd, POLLIN, 0};
        if (::poll(&p, 1, static_cast<int>((a.until - t) / 1'000'000) + 1) <= 0) break;
        const ssize_t n = ::read(a.fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        text.append(buf, static_cast<size_t>(n));
    }
    ::close(a.fd);
    ::kill(-a.pid, SIGKILL);  // (its whole group, if it is still going)
    int status = 0;
    ::waitpid(a.pid, &status, 0);
    a = {};
    const size_t at = text.rfind(kMark);
    if (at == std::string::npos) return {};
    return entries(std::string_view(text).substr(at + std::strlen(kMark)));
}

std::vector<std::string> ask_shell(int wait_ms) {
    Asked a = ask_shell_start(wait_ms);
    return ask_shell_end(a);
}

// The first launch's question, asked as blit starts and answered by
// adopt_login_path_finish.
Asked g_first;
std::string g_first_file;

// The login shell's PATH taken, and what else it sets that is not set
// already (not the shell's own bookkeeping, nor a terminal's).
void apply(const std::vector<std::string>& env) {
    static constexpr const char* kSkip[] = {"PWD", "OLDPWD", "SHLVL", "_", "TERM", "COLUMNS", "LINES", "PS1", "PS2", "PS3", "PS4", "PROMPT_COMMAND", "HISTFILE",
                                            "HISTSIZE", "HISTFILESIZE", "SHELL_SESSION_ID", "TERM_SESSION_ID", "ZDOTDIR", "BASH_EXECUTION_STRING", "LS_COLORS"};
    for (const std::string& e : env) {
        const size_t eq = e.find('=');
        const std::string name = e.substr(0, eq), value = e.substr(eq + 1);
        if (name == "PATH") {
            ::setenv("PATH", value.c_str(), 1);
            continue;
        }
        if (std::ranges::any_of(kSkip, [&](const char* s) { return name == s; }) || name.starts_with("BLIT_")) continue;
        ::setenv(name.c_str(), value.c_str(), 0);
    }
}

// Whether blit was started from somewhere with no shell's environment: on a
// Mac, launchd's PATH; elsewhere, a desktop's launcher: a display, no
// terminal of its own, and its input not a pipe (a program that drives blit,
// a script's, has one).
bool from_desktop() {
    if (const char* f = std::getenv("BLIT_LOGIN_ENV"); f && *f) return *f == '1';
#if defined(__APPLE__)
    const char* now = std::getenv("PATH");
    return !now || std::strcmp(now, kLaunchdPath) == 0;
#else
    (void)kLaunchdPath;
    const char* x = std::getenv("DISPLAY");
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    if ((!x || !*x) && (!wayland || !*wayland)) return false;
    if (struct stat in; ::fstat(0, &in) == 0 && (S_ISFIFO(in.st_mode) || S_ISSOCK(in.st_mode) || S_ISREG(in.st_mode))) return false;
    const int tty = ::open("/dev/tty", O_RDONLY | O_NOCTTY | O_CLOEXEC);
    if (tty >= 0) {
        ::close(tty);
        return false;
    }
    return true;
#endif
}

}  // namespace

void adopt_login_path() {
    if (!from_desktop()) return;  // (from a terminal: its environment stands)
    const std::string file = kept_file();
    if (file.empty()) return;
    if (const std::vector<std::string> kept = read_kept(file); !kept.empty()) {
        apply(kept);
        // The shell asked again for next time, by a grandchild nobody waits
        // for (its parent goes at once and is waited for here).
        const pid_t pid = ::fork();
        if (pid == 0) {
            if (::fork() == 0) {
                const std::vector<std::string> fresh = ask_shell(10'000);
                if (!fresh.empty() && fresh != kept) keep(file, joined(fresh));
            }
            ::_exit(0);
        }
        if (pid > 0) ::waitpid(pid, nullptr, 0);
        return;
    }
    // (None kept: the first launch. The shell is asked now and its answer
    // taken by adopt_login_path_finish, three seconds from now at most:
    // blit reads its settings and its plugins meanwhile, rather than after.)
    g_first = ask_shell_start(3'000);
    g_first_file = file;
}

void adopt_login_path_finish() {
    if (g_first.pid <= 0) return;
    if (const std::vector<std::string> fresh = ask_shell_end(g_first); !fresh.empty()) {
        apply(fresh);
        keep(g_first_file, joined(fresh));
    }
}

}  // namespace blit
