#include "notify.hpp"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <csignal>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>

#include "remote.hpp"
#include "spawn.hpp"

#if defined(__APPLE__)
#include "macapp.h"
#endif

extern char** environ;

namespace blit {

namespace {

std::atomic<int> g_handing{0};  // (notifications on their way)
std::mutex g_click_mu;
std::function<void(u64)> g_click;  // (who hears a click)

void clicked(u64 focus) {
    std::function<void(u64)> fn;
    {
        std::lock_guard l(g_click_mu);
        fn = g_click;
    }
    if (fn) fn(focus);
}

// A program's path, as a shell's PATH would find it ("": none).
std::string on_path(const char* name) {
    const char* path = std::getenv("PATH");
    std::string_view rest = path ? path : "";
    while (!rest.empty()) {
        const size_t colon = rest.find(':');
        const std::string_view dir = rest.substr(0, colon);
        rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
        if (dir.empty()) continue;
        std::string at = std::string(dir) + "/" + name;
        if (::access(at.c_str(), X_OK) == 0) return at;
    }
    return {};
}

#if !defined(__APPLE__)
// A string as GVariant's text has it (what gdbus reads its arguments as).
std::string gvariant(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'' || c == '\\') out += '\\';
        out += c;
    }
    return out + "'";
}
#endif

// The program run with its output thrown away, and waited for.
void run(const std::vector<std::string>& argv) {
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    for (const int fd : {0, 1, 2}) posix_spawn_file_actions_addopen(&fa, fd, "/dev/null", fd == 0 ? O_RDONLY : O_WRONLY, 0);
    posix_spawnattr_t attr;
    spawn_attr_init(&attr);
    pid_t pid = 0;
    if (posix_spawn(&pid, args[0], &fa, &attr, args.data(), environ) == 0) {
        int st = 0;
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
    }
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
}

#if !defined(__APPLE__)
// The program run, its output read (to its end, or until `line` says
// enough: true), and waited for; -1 if it could not be started.
int run_reading(const std::vector<std::string>& argv, const std::function<bool(std::string_view)>& line, pid_t* started = nullptr) {
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    int out[2];
    if (::pipe(out) != 0) return -1;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, out[0]);
    posix_spawn_file_actions_addclose(&fa, out[1]);
    posix_spawnattr_t attr;
    spawn_attr_init(&attr);
    pid_t pid = 0;
    const bool ok = posix_spawn(&pid, args[0], &fa, &attr, args.data(), environ) == 0;
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    ::close(out[1]);
    if (!ok) {
        ::close(out[0]);
        return -1;
    }
    if (started) *started = pid;
    std::string part;
    char buf[1024];
    bool enough = false;
    for (ssize_t n; !enough && (n = ::read(out[0], buf, sizeof buf)) != 0;) {
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        part.append(buf, static_cast<size_t>(n));
        for (size_t nl; !enough && (nl = part.find('\n')) != std::string::npos; part.erase(0, nl + 1)) enough = line(std::string_view(part).substr(0, nl));
    }
    if (!enough && !part.empty()) line(part);
    if (enough) ::kill(pid, SIGTERM);
    ::close(out[0]);
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

// Through gdbus: the notification with a default action, then the bus
// listened to (gdbus monitor) until it is clicked or closed, or an hour
// has gone by. True if it was shown.
bool notify_and_listen(const std::string& gdbus, const std::string& title, const std::string& body, u64 focus, const std::function<void()>& shown) {
    std::vector<std::string> argv = notify_command(title, body);
    if (argv.size() < 17 || argv[0] != gdbus) return false;
    if (focus) argv[14] = "['default', 'Show']";  // (actions: the default one, which a click on the notification is)
    u32 id = 0;
    const int rc = run_reading(argv, [&](std::string_view l) {
        // "(uint32 42,)"
        const size_t at = l.find("uint32 ");
        if (at != std::string_view::npos) id = static_cast<u32>(std::strtoul(std::string(l.substr(at + 7)).c_str(), nullptr, 10));
        return false;
    });
    shown();
    if (rc != 0 || !id || !focus) return true;
    const std::string want = "uint32 " + std::to_string(id) + ",";
    pid_t monitor = 0;
    std::atomic<bool> over{false};
    std::thread watchdog([&] {  // (an hour, at most: nobody clicks a notification that old)
        for (int s = 0; s < 3600 && !over.load(); ++s) std::this_thread::sleep_for(std::chrono::seconds(1));
        if (!over.load() && monitor > 0) ::kill(monitor, SIGTERM);
    });
    run_reading({gdbus, "monitor", "--session", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications"},
                [&](std::string_view l) {
                    if (l.find(want) == std::string_view::npos) return false;
                    if (l.find("ActionInvoked") != std::string_view::npos) {
                        clicked(focus);
                        return true;
                    }
                    return l.find("NotificationClosed") != std::string_view::npos;
                },
                &monitor);
    over = true;
    watchdog.join();
    return true;
}
#endif

}  // namespace

void system_notify_on_click(std::function<void(u64)> fn) {
    std::lock_guard l(g_click_mu);
    g_click = std::move(fn);
}

#if defined(__APPLE__)
// blit.app's notification centre heard a click on one of its notifications (macapp.m).
extern "C" void blit_mac_notification_clicked(unsigned long long focus) { clicked(focus); }
#endif

std::vector<std::string> notify_command(const std::string& title, const std::string& body) {
#if defined(__APPLE__)
    // (Its words are argv's, so nothing in them is AppleScript.)
    if (std::string osa = on_path("osascript"); !osa.empty())
        return {osa, "-e", "on run argv", "-e", "display notification (item 2 of argv) with title (item 1 of argv)", "-e", "end run", title, body};
#else
    if (std::string gdbus = on_path("gdbus"); !gdbus.empty())
        return {gdbus, "call", "--session", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications", "--method",
                "org.freedesktop.Notifications.Notify", "'blit'", "0", "'blit'", gvariant(title), gvariant(body), "[]", "{}", "int32 -1"};  // (typed: a bare -1 is read as an option, and nothing is sent)
    if (std::string send = on_path("notify-send"); !send.empty()) return {send, "--app-name=blit", "--icon=blit", "--", title, body};
#endif
    return {};
}

std::string notify_missing() {
    if (!notify_command({}, {}).empty()) return {};
#if defined(__APPLE__)
    if (program_path().find(".app/Contents/MacOS/") != std::string::npos) return {};  // (blit.app: the notification centre, no program)
    return "osascript";
#else
    return "notify-send";
#endif
}

void system_notify(const std::string& title, const std::string& body, u64 focus) {
    ++g_handing;
    std::thread([title, body, focus] {
#if defined(__APPLE__)
        if (blit_mac_notify_for(title.c_str(), body.c_str(), static_cast<unsigned long long>(focus))) {  // (blit.app: its own, under its name and icon)
            --g_handing;
            return;
        }
#else
        // (gdbus: shown, and a click on it listened for, on this thread.)
        if (const std::string gdbus = on_path("gdbus"); !gdbus.empty()) {
            // (Handed over once it is shown: the listening after is no one's wait.)
            if (notify_and_listen(gdbus, title, body, focus, [] { --g_handing; })) return;
        }
#endif
        if (const std::vector<std::string> argv = notify_command(title, body); !argv.empty()) run(argv);
        --g_handing;
    }).detach();
}

void system_notify_wait() {
    for (int waited = 0; g_handing.load() > 0 && waited < 5000; waited += 5) ::usleep(5000);
}

}  // namespace blit
