#include "notify.hpp"

#include <fcntl.h>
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

#include "paths.hpp"
#include "remote.hpp"
#include "process.hpp"
#include "threadstart.hpp"

#if defined(__APPLE__)
#include "macapp.h"
#endif

extern char** environ;

namespace blit {

namespace {

std::atomic<int> g_handing{0};  // (notifications on their way)
// (Never destroyed: a thread nobody waits for may still be at it as blit ends.)
std::mutex& g_click_mu = *new std::mutex;
std::function<void(u64)>& g_click = *new std::function<void(u64)>;  // (who hears a click)

void clicked(u64 focus) {
    std::lock_guard l(g_click_mu);  // (held while it is told: once system_notify_on_click(nullptr) is back, it hears no more)
    if (g_click) g_click(focus);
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
    ProcessSpec spec;
    spec.argv = argv;
    spec.out = Stdio::kNull;
    (void)process_run(spec, nullptr, 0);  // (said or not: a notice is best effort)
}

#if !defined(__APPLE__)
// The program run, its output read (to its end, or until `line` says
// enough: true), and waited for: its exit status; -1 if it could not be started.
int run_reading(const std::vector<std::string>& argv, const std::function<bool(std::string_view)>& line, pid_t* started = nullptr) {
    ProcessSpec spec;
    spec.argv = argv;
    Process p;
    if (!process_start(spec, &p)) return -1;
    const pid_t pid = p.pid;
    if (started) *started = pid;
    std::string part;
    char buf[1024];
    bool enough = false;
    for (ssize_t n; !enough && (n = ::read(p.out, buf, sizeof buf)) != 0;) {
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        part.append(buf, static_cast<size_t>(n));
        for (size_t nl; !enough && (nl = part.find('\n')) != std::string::npos; part.erase(0, nl + 1)) enough = line(std::string_view(part).substr(0, nl));
    }
    if (!enough && !part.empty()) line(part);
    if (enough) ::kill(pid, SIGTERM);
    ::close(p.out);
    return process_wait(pid);
}

// The notification through notify-send; none where it is not installed.
std::vector<std::string> notify_send(const std::string& title, const std::string& body) {
    if (std::string send = program_on_path("notify-send"); !send.empty()) return {send, "--app-name=blit", "--icon=blit", "--", title, body};
    return {};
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
    if (rc != 0) return false;  // (no session bus, nothing there that shows notifications: not shown)
    shown();
    if (!id || !focus) return true;
    const std::string want = "uint32 " + std::to_string(id) + ",";
    pid_t monitor = 0;
    std::atomic<bool> over{false};
    std::thread watchdog = thread_start([&] {  // (an hour, at most: nobody clicks a notification that old)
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
    if (std::string osa = program_on_path("osascript"); !osa.empty())
        return {osa, "-e", "on run argv", "-e", "display notification (item 2 of argv) with title (item 1 of argv)", "-e", "end run", title, body};
#else
    if (std::string gdbus = program_on_path("gdbus"); !gdbus.empty())
        return {gdbus, "call", "--session", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications", "--method",
                "org.freedesktop.Notifications.Notify", "'blit'", "0", "'blit'", gvariant(title), gvariant(body), "[]", "{}", "int32 -1"};  // (typed: a bare -1 is read as an option, and nothing is sent)
    return notify_send(title, body);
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
    thread_start([title, body, focus] {
#if defined(__APPLE__)
        if (blit_mac_notify_for(title.c_str(), body.c_str(), static_cast<unsigned long long>(focus))) {  // (blit.app: its own, under its name and icon)
            --g_handing;
            return;
        }
#else
        // (gdbus: shown, and a click on it listened for, on this thread.)
        if (const std::string gdbus = program_on_path("gdbus"); !gdbus.empty()) {
            // (Handed over once it is shown: the listening after is no one's wait.)
            if (notify_and_listen(gdbus, title, body, focus, [] { --g_handing; })) return;
            if (const std::vector<std::string> argv = notify_send(title, body); !argv.empty()) run(argv);  // (gdbus could not: the other way)
            --g_handing;
            return;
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
