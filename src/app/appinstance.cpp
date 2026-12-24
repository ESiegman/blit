// One blit takes the files (instance.hpp): those a later `blit` hands
// over, and folders dropped on the window or opened from the Finder.

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <sys/stat.h>
#include <unistd.h>

#include "appinstance.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "notify.hpp"
#include "package.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

bool InstanceFeature::start(const std::string& socket) {
    if (server_) return true;
    if (socket.empty() && !workspace_.windowed() && !std::getenv("BLIT_INSTANCE_SOCKET")) return false;  // (a scripted run takes nothing from anyone, but for the tests' own socket)
    server_ = std::make_unique<InstanceServer>();
    const bool listening = server_->start([this](InstanceAsk ask) {
        {
            std::lock_guard lock(mu_);
            in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    }, socket.empty() ? instance_socket() : socket);
    if (!listening) server_.reset();  // (another blit of this program has the socket: this one is on its own)
    return listening;
}

// Its asker told that blit is done with its files.
static void instance_answer(InstanceAsk& ask) {
    if (ask.done) ask.done();
    else InstanceServer::answer(ask.fd, "done\n");
}

// EDITOR in a terminal on another machine (blit-agent --edit there): its
// files open here as `blit -w` would open them, and the agent is told when
// their tabs are closed. Taken in scripted runs too (instance_start is not).
void InstanceFeature::remote_edits() {
    // (A notification of the system's that was clicked: its tab brought to the front, as a later `blit`'s ask is: notify.hpp.)
    system_notify_on_click([this](u64 doc) {
        InstanceAsk ask;
        ask.focus_doc = doc;
        {
            std::lock_guard lock(mu_);
            in_.push_back(std::move(ask));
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
            std::lock_guard lock(mu_);
            in_.push_back(std::move(ask));
        }
        post_wake(Wake::kInstance);
    });
}

void InstanceFeature::stop() {
    if (server_) server_->stop();
    std::lock_guard lock(mu_);
    for (InstanceAsk& ask : in_) instance_answer(ask);
    in_.clear();
    for (InstanceAsk& ask : waits_) instance_answer(ask);  // (blit going: their editor is done)
    waits_.clear();
}

bool InstanceFeature::edits_opened() {
    std::lock_guard lock(mu_);
    return in_.empty() && !waits_.empty();
}

void InstanceFeature::take() {
    std::vector<InstanceAsk> asks;
    {
        std::lock_guard lock(mu_);
        asks.swap(in_);
    }
    if (asks.empty()) return;
    const Doc* front = docs_.front_doc();
    const u64 term = front && front->term ? front->id : 0;  // (EDITOR run in it, most likely)
    for (InstanceAsk& ask : asks) {
        if (ask.remote) {  // a script's: answered with its JSON, the window left where it is
            InstanceServer::answer(ask.fd, (session_.script_answer(ask) + "\n").c_str());
            continue;
        }
        if (!ask.capture.empty()) {  // a code window's note, for Inbox.md or another: the window left where it is too
            const std::string why = on_capture ? on_capture(ask.capture, ask.capture_in) : "it takes no notes";
            InstanceServer::answer(ask.fd, why.empty() ? "ok\n" : ("failed " + why + "\n").c_str());
            continue;
        }
        if (ask.focus_doc) {  // a notification clicked: its tab
            Pane* where = nullptr;
            size_t at = 0;
            if (layout_.tab_find(ask.focus_doc, &where, &at)) layout_.tab_focus_at(where, at);
        }
        ask.term = term;
        if (!ask.compare.empty()) {  // (git's difftool or mergetool: the tab it makes, waited on)
            std::vector<std::string> paths;
            for (const OpenAsk& f : ask.files) paths.push_back(f.path);
            ask.wait_doc = views_.compare_open(ask.compare, paths);
            if (ask.wait && ask.wait_doc) waits_.push_back(std::move(ask));
            else instance_answer(ask);
            continue;
        }
        bool any = false;
        for (const OpenAsk& f : ask.files) any = docs_.open_place(f.path, f.line, f.col) || any;
        if (ask.has_text) layout_.text_new(ask.text), any = true;
        if (ask.wait && any) waits_.push_back(std::move(ask));
        else instance_answer(ask);  // (one that did not wait has had its answer)
    }
    if (std::ranges::all_of(asks, [](const InstanceAsk& a) { return a.remote || !a.capture.empty(); })) return;
    session_.window_raise();
    status_.redraw();
}

// An asker waits until none of its files is open in a tab any more.
void InstanceFeature::check_waits() {
    std::erase_if(waits_, [&](InstanceAsk& ask) {
        if (ask.wait_doc && docs_.find_doc(ask.wait_doc)) return false;
        for (const OpenAsk& f : ask.wait_doc ? std::vector<OpenAsk>{} : ask.files)
            if (docs_.is_open(is_remote(f.path) ? f.path : full_path(f.path))) return false;
        // (The terminal whose program asked: the keyboard back to it, its
        // program going on, as an editor in that terminal would have left it.)
        Pane* where = nullptr;
        size_t at = 0;
        if (ask.term && layout_.tab_find(ask.term, &where, &at)) layout_.tab_focus_at(where, at);
        instance_answer(ask);
        return true;
    });
}

// `blit` in a terminal: a link to this program in a folder on the PATH,
// /usr/local/bin when it may be written to, ~/.local/bin otherwise.
void InstanceFeature::install_command() {
    const std::string self = program_path();
    const char* home = std::getenv("HOME");
    if (self.empty() || !home || !*home) {
        status_.notify("blit cannot tell where it is: no command made", 2);
        return;
    }
    if (const PackageInfo& p = package_info()) {  // (its package made one, and takes it out; a link into Flatpak's sandbox would lead nowhere)
        status_.notify("This blit came in a package (" + p.kind + "), with its command: " + p.command);
        return;
    }
    std::string dir = "/usr/local/bin";
    if (const char* own = std::getenv("BLIT_COMMAND_DIR"); own && *own) {  // (the tests': tests/drive/drive.py)
        dir = own;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    } else if (::access(dir.c_str(), W_OK) != 0) {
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
            status_.notify("There is a file at " + shown + " already: it was left as it is", 1);
            return;
        }
        char was[4096];
        const ssize_t n = ::readlink(dest.c_str(), was, sizeof was - 1);
        if (n > 0 && std::string_view(was, static_cast<size_t>(n)) == self) {
            status_.notify("The blit command is there already: " + shown);
            return;
        }
        ::unlink(dest.c_str());
    }
    if (::symlink(self.c_str(), dest.c_str()) != 0) {
        status_.notify("No blit command: " + shown + ": " + std::strerror(errno), 2);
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
    if (on_path) status_.notify("blit in a terminal now opens files here (" + shown + ")");
    else status_.notify("Made " + shown + "; its folder is not on the PATH blit was started with: add it in your shell's settings", 1);
}

}  // namespace blit
