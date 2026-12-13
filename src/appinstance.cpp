// One blit takes the files (instance.hpp): those a later `blit` hands
// over, and folders dropped on the window or opened from the Finder.

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "scripthooks.hpp"
#include "notify.hpp"
#include "remote.hpp"
#include "wake.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif

namespace blit {

void App::instance_start() {
    if (!win_ && !std::getenv("BLIT_INSTANCE_SOCKET")) return;  // (a scripted run takes nothing from anyone, but for the tests' own socket)
    instance_ = std::make_unique<InstanceServer>();
    const bool listening = instance_->start([this](InstanceAsk ask) {
        {
            std::lock_guard lock(instance_mu_);
            instance_in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
    if (!listening) instance_.reset();  // (another blit of this program has the socket: this one is on its own)
}

// Its asker told that blit is done with its files.
static void instance_answer(InstanceAsk& ask) {
    if (ask.done) ask.done();
    else InstanceServer::answer(ask.fd, "done\n");
}

// EDITOR in a terminal on another machine (blit-agent --edit there): its
// files open here as `blit -w` would open them, and the agent is told when
// their tabs are closed. Taken in scripted runs too (instance_start is not).
void App::instance_remote_edits() {
    // (A notification of the system's that was clicked: its tab brought to the front, as a later `blit`'s ask is: notify.hpp.)
    system_notify_on_click([this](u64 doc) {
        InstanceAsk ask;
        ask.focus_doc = doc;
        {
            std::lock_guard lock(instance_mu_);
            instance_in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
    Remote::set_edit_notify([this](const std::string& host, u32 edit, std::vector<std::string> files) {
        InstanceAsk ask;
        for (const std::string& f : files)
            if (!f.empty() && f[0] == '/') ask.files.push_back({remote_path(host, f)});
        ask.wait = true;
        ask.done = [host, edit] {
            if (const std::shared_ptr<Remote> r = Remote::get(host)) r->edited(edit);
        };
        {
            std::lock_guard lock(instance_mu_);
            instance_in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
}

void App::instance_stop() {
    if (instance_) instance_->stop();
    std::lock_guard lock(instance_mu_);
    for (InstanceAsk& ask : instance_in_) instance_answer(ask);
    instance_in_.clear();
    for (InstanceAsk& ask : instance_waits_) instance_answer(ask);  // (blit going: their editor is done)
    instance_waits_.clear();
}

// A file at a line (and column), or a folder to work in. False when it could
// not be opened.
bool App::open_place(const OpenAsk& f) {
    if (f.path.empty()) return false;
    if (!is_remote(f.path)) {
        if (struct stat st; ::stat(f.path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            if (!project_open(full_path(f.path)) && !panel_px()) panel_toggle();  // (the folder, shown)
            dirty_ = true;
            return true;
        }
    }
    if (!open_path(f.path.c_str())) return false;
    if (f.line > 0) show_place(f.line - 1, f.col > 0 ? f.col - 1 : 0);
    return true;
}

void App::instance_take() {
    std::vector<InstanceAsk> asks;
    {
        std::lock_guard lock(instance_mu_);
        asks.swap(instance_in_);
    }
    const u64 term = pane_ && pane_->doc && pane_->doc->term ? pane_->doc->id : 0;  // (EDITOR run in it, most likely)
    for (InstanceAsk& ask : asks) {
        if (ask.remote) {  // a script's: answered with its JSON, the window left where it is
            InstanceServer::answer(ask.fd, (remote_answer(ask) + "\n").c_str());
            continue;
        }
        if (ask.focus_doc) {  // a notification clicked: its tab
            Pane* where = nullptr;
            size_t at = 0;
            if (find_doc(ask.focus_doc, &where, &at)) {
                focus_pane(where);
                tab_show(at);
            }
        }
        ask.term = term;
        if (!ask.compare.empty()) {  // (git's difftool or mergetool: the tab it makes, waited on)
            std::vector<std::string> paths;
            for (const OpenAsk& f : ask.files) paths.push_back(f.path);
            ask.wait_doc = compare_open(ask.compare, paths);
            if (ask.wait && ask.wait_doc) instance_waits_.push_back(std::move(ask));
            else instance_answer(ask);
            continue;
        }
        bool any = false;
        for (const OpenAsk& f : ask.files) any = open_place(f) || any;
        if (ask.has_text) text_new(ask.text), any = true;
        if (ask.wait && any) instance_waits_.push_back(std::move(ask));
        else instance_answer(ask);  // (one that did not wait has had its answer)
    }
    if (!asks.empty() && std::ranges::all_of(asks, [](const InstanceAsk& a) { return a.remote; })) return;
    if (win_) {
        if (SDL_GetWindowFlags(win_) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(win_);
        SDL_RaiseWindow(win_);
#if defined(__APPLE__)
        blit_mac_activate();
#endif
    }
    dirty_ = true;
}

// An asker waits until none of its files is open in a tab any more.
void App::instance_check_waits() {
    std::erase_if(instance_waits_, [&](InstanceAsk& ask) {
        if (ask.wait_doc && find_doc(ask.wait_doc)) return false;
        for (const OpenAsk& f : ask.wait_doc ? std::vector<OpenAsk>{} : ask.files) {
            Pane* where = nullptr;
            size_t at = 0;
            if (find_open(is_remote(f.path) ? f.path : full_path(f.path), &where, &at)) return false;
        }
        // (The terminal whose program asked: the keyboard back to it, its
        // program going on, as an editor in that terminal would have left it.)
        Pane* where = nullptr;
        size_t at = 0;
        if (ask.term && find_doc(ask.term, &where, &at)) {
            focus_pane(where);
            tab_show(at);
        }
        instance_answer(ask);
        return true;
    });
}

// `blit` in a terminal: a link to this program in a folder on the PATH,
// /usr/local/bin when it may be written to, ~/.local/bin otherwise.
void App::install_command() {
    const std::string self = program_path();
    const char* home = std::getenv("HOME");
    if (self.empty() || !home || !*home) {
        notify("blit cannot tell where it is: no command made", kError);
        return;
    }
    std::string dir = "/usr/local/bin";
    if (::access(dir.c_str(), W_OK) != 0) {
        dir = std::string(home) + "/.local";
        ::mkdir(dir.c_str(), 0755);
        dir += "/bin";
        ::mkdir(dir.c_str(), 0755);
    }
    const std::string dest = dir + "/blit";
    std::string shown = dest;
    if (shown.starts_with(home)) shown = "~" + shown.substr(std::strlen(home));
    if (struct stat st; ::lstat(dest.c_str(), &st) == 0) {
        if (!S_ISLNK(st.st_mode)) {
            notify("There is a file at " + shown + " already: it was left as it is", kWarn);
            return;
        }
        char was[4096];
        const ssize_t n = ::readlink(dest.c_str(), was, sizeof was - 1);
        if (n > 0 && std::string_view(was, static_cast<size_t>(n)) == self) {
            notify("The blit command is there already: " + shown);
            return;
        }
        ::unlink(dest.c_str());
    }
    if (::symlink(self.c_str(), dest.c_str()) != 0) {
        notify("No blit command: " + shown + ": " + std::strerror(errno), kError);
        return;
    }
    bool on_path = false;
    if (const char* path = std::getenv("PATH")) {
        std::string_view rest = path;
        while (!rest.empty() && !on_path) {
            const size_t colon = rest.find(':');
            on_path = rest.substr(0, colon) == dir;
            rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
        }
    }
    if (on_path) notify("blit in a terminal now opens files here (" + shown + ")");
    else notify("Made " + shown + "; its folder is not on the PATH blit was started with: add it in your shell's settings", kWarn);
}

}  // namespace blit
