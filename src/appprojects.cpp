// Several projects in one session: other folders beside the first (VS
// Code's multi-root workspace), each a top folder of its own in the Files
// tab, its files in Go to file and Search in files, its repository in the
// Git tab while a file of it is in front; kept in the first folder's
// session. And a folder opened in a new window: another blit, its own
// session, beside this one.
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>

#include "app.hpp"
#include "git.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"

namespace blit {

namespace {

// A path as it is shown: "~" for the home folder.
std::string tilde(const std::string& path) {
    const char* h = std::getenv("HOME");
    std::string home = h ? h : "";
    while (home.size() > 1 && home.back() == '/') home.pop_back();
    if (!home.empty() && (path == home || path.starts_with(home + "/"))) return "~" + path.substr(home.size());
    return path;
}

// blit itself, by its full path.
std::string own_program() {
#if defined(__APPLE__)
    char buf[4096];
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return {};
    char real[PATH_MAX];
    return ::realpath(buf, real) ? real : buf;
#else
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
#endif
}

// A program started on its own (its own session, not blit's child once
// started: it outlives blit); false if it could not be.
bool start_apart(const std::vector<std::string>& argv) {
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    const pid_t first = ::fork();
    if (first < 0) return false;
    if (first == 0) {
        ::setsid();
        if (::fork() != 0) ::_exit(0);
        ::execv(args[0], args.data());
        ::_exit(127);
    }
    int st = 0;
    while (::waitpid(first, &st, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

}  // namespace

// "Add a folder beside the project…": another folder beside the first, a top
// folder of its own in the Files tab.
void App::session_folder_add() {
    const std::string* root = panel_root();
    if (!root) return notify("Open a folder first: the folders added go beside it", 1);
    find_choose(kFindFolder, "Folder to add beside " + base_name(*root), tilde(parent_of(*root)) + "/", [this](const std::string& chosen) {
        if (chosen.empty()) return;
        std::string path = full_path(chosen);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        const std::string* first = panel_root();
        if (!first) return;
        if (path == *first || path.starts_with(*first + "/")) return notify(tilde(path) + " is in the session's folder already", 1);
        if (fs_kind(path) != 2 && !is_remote(path)) return notify(tilde(path) + " is not a folder", 1);
        std::vector<std::string> extras = panel_extras();
        if (std::ranges::find(extras, path) != extras.end()) return notify(tilde(path) + " is in the session already");
        extras.push_back(path);
        panel_extras_set(extras);
        if (!panel_is_open()) panel_toggle();
        panel_show_tab(0);
        notify("Added " + tilde(path) + " to the session: Go to file, Search in files and the Git tab take it in");
    });
}

// "Remove a folder added beside the project…": one of those added (its tabs stay).
void App::session_folder_remove() {
    std::vector<std::string> extras = panel_extras();
    if (extras.empty()) return notify("The session has one folder: Add a folder beside the project… puts another beside it", 1);
    std::vector<std::string> items;
    for (const std::string& e : extras) items.push_back(base_name(e) + " \xC2\xB7 " + tilde(e));
    find_choose_item("Folder to take out of the session", std::move(items), [this, extras](int i) {
        if (i < 0 || static_cast<size_t>(i) >= extras.size()) return;
        std::vector<std::string> left = extras;
        left.erase(left.begin() + i);
        panel_extras_set(left);
        notify("Took " + tilde(extras[static_cast<size_t>(i)]) + " out of the session");
    });
}

// "Open a folder in a new window…": another blit on it, with its own
// session, beside this one (this window keeps its folder).
void App::session_folder_window() {
    const std::string* root = panel_root();
    const std::string here = root ? *root : default_workdir();
    find_choose(kFindFolder, "Folder to open in a new window", here.empty() ? std::string() : tilde(parent_of(here)) + "/", [this](const std::string& chosen) {
        if (chosen.empty()) return;
        const std::string path = full_path(chosen);
        if (!win_) return (void)std::fprintf(stderr, "blit: opens %s in a new window\n", path.c_str());  // (a test run's: said, not started)
        const std::string self = own_program();
        if (self.empty() || !start_apart({self, path})) return notify("Could not start another blit for " + tilde(path), 1);
        notify("Opening " + tilde(path) + " in a new window");
    });
}

// The session's folder a file is in (the first's, or one added), or "".
std::string App::session_folder_of(const std::string& path) const { return panel_root() ? panel_extras_top(path) : std::string(); }

}  // namespace blit
