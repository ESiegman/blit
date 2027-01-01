// Living on a desktop (appdesktop.hpp): saving as root, the system's own
// dialogs, the desktop's settings and keys, an input method's text being
// composed. Through AppCore.
#include <unistd.h>
#include <sys/stat.h>

#include <cerrno>
#include <climits>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>

#include <SDL3/SDL.h>

#include "appdesktop.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "process.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif
#include "remote.hpp"
#include "render.hpp"
#include "safewrite.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "treehost.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {
// ---------------------------------------------------------------- saving as root

struct DesktopFeature::SavedAsRoot {
    u64 doc = 0;
    std::string path, how, why;  // (how: what it was saved with; why: what went wrong)
    u64 point = 0;
    // Of a file on another machine (host ""): its time there as blit last
    // knew it, then as it was written; whether another program has written it
    // since (stamp says when; nothing written then); one written over a
    // change there, with what was there and what was put in its place, for
    // the local history.
    std::string host;
    i64 stamp = 0;
    bool moved = false, gone = false, over = false;  // (gone: moved, and there is none there now)
    std::string was, now;
};

struct DesktopFeature::Ui {
    std::mutex mu;
    // The system's dialogs' answers (SDL calls back on a thread of its
    // own, or in the event loop): what was chosen, for which.
    struct Answer {
        int mode = 0;  // kOpen, kFolder, kSave
        u64 doc = 0;   // (kSave: the document)
        bool failed = false;  // (no dialog could be shown: blit's box instead)
        std::string why;      // (and why not, as SDL said on the thread that tried)
        std::vector<std::string> paths;
    };
    std::vector<Answer> answers;  // (mu)
    int dialogs = 0;              // shown, not answered yet
};

namespace {

// The command that puts what is in `from` in `to`'s place, as a shell's: a
// copy of `to` made beside it (cp -p: its owner, its mode, its attributes),
// filled, and renamed over it, so that a full disk or a kill part way leaves
// the file as it was. A file with other names (hard links) or one that cannot
// be renamed over (mounted there by itself, as a container's /etc/hosts is) is
// written where it is, as is what a symbolic link leads to; one not there
// yet is made as any is.
constexpr const char* kCopyOver =
    "f=$1 t=$2\n"
    "[ -e \"$t\" ] || { cat -- \"$f\" > \"$t\" && exit 0; rm -f -- \"$t\"; exit 1; }\n"
    "if [ -f \"$t\" ] && [ ! -L \"$t\" ] && [ -z \"$(find \"$t\" -prune -links +1)\" ]; then\n"
    "  n=$(mktemp \"${t%/*}/.${t##*/}.blit-XXXXXX\") || exit 1\n"
    "  trap 'rm -f -- \"$n\"' EXIT\n"
    "  trap 'exit 1' HUP INT TERM\n"
    "  { cp -p --preserve=all -- \"$t\" \"$n\" 2>/dev/null || cp -p -- \"$t\" \"$n\"; } && cat -- \"$f\" > \"$n\" || exit 1\n"
    "  mv -f -- \"$n\" \"$t\" 2>/dev/null && exit 0\n"
    "fi\n"
    "cat -- \"$f\" > \"$t\"";

struct Ran {
    int code = -1;
    std::string out;  // (and its errors)
};

// Run to its end on a machine ("": this one).
Ran run_on(const std::string& host, std::vector<std::string> argv, const std::string& input, const std::stop_token& stop) {
    EngineSpec spec;
    spec.host = host;
    spec.argv = std::move(argv);
    spec.input = input;
    EngineSaid said = engine_say(std::move(spec), stop, {.together = true, .heard = {}});
    if (!said.exit.started) said.out += said.exit.error;
    return {said.exit.started ? said.exit.code : -1, std::move(said.out)};
}

Ran run_local(std::vector<std::string> argv, const std::string& input, const std::stop_token& stop) { return run_on({}, std::move(argv), input, stop); }

std::string last_line(const std::string& out) {
    size_t end = out.size();
    while (end && (out[end - 1] == '\n' || out[end - 1] == ' ')) --end;
    const size_t start = out.rfind('\n', end ? end - 1 : 0);
    return out.substr(start == std::string::npos || end == 0 ? 0 : start + 1, end - (start == std::string::npos || end == 0 ? 0 : start + 1));
}

// Why a run that did not end well did not: the last it said, or how it ended.
std::string run_why(const Ran& r) {
    const std::string said = last_line(r.out);
    return said.empty() ? "it ended with " + std::to_string(r.code) + " and said nothing" : said;
}

std::string name_of(const std::string& path) { return std::string(path_base(path)); }

void wipe(std::string& s) {
    volatile char* w = s.data();
    for (size_t i = 0; i < s.size(); ++i) w[i] = 0;
}

}  // namespace

std::string sudo_way() {
    if (const char* e = std::getenv("BLIT_SUDO"); e && *e) return e;
#if defined(__APPLE__)
    return "osascript";
#else
    const bool desktop = (std::getenv("WAYLAND_DISPLAY") && *std::getenv("WAYLAND_DISPLAY")) || (std::getenv("DISPLAY") && *std::getenv("DISPLAY"));
    return desktop && !Lsp::find_program("pkexec").empty() ? "pkexec" : "sudo";
#endif
}

namespace {

// Writes `from` over `to` with the sudo of the machine they are on; empty,
// or why not. Its password is asked in blit's box (none if it needs none).
std::string sudo_run(const std::string& host, const std::string& from, const std::string& to, const std::string& name, const std::stop_token& stop) {
    // Without a password first (sudo may need none, or remember one). In
    // English, whatever the system speaks: what it says is read here.
    Ran r = run_on(host, {"env", "LC_ALL=C", "sudo", "-n", "/bin/sh", "-c", kCopyOver, "sh", from, to}, {}, stop);
    if (r.code == 0) return {};
    if (r.code == 127 && r.out.find("sudo") != std::string::npos) return "sudo is not installed" + (host.empty() ? std::string() : " on " + hop_label(host));  // (env's: no such program)
    if (r.out.find("password") == std::string::npos && r.out.find("authentication is required") == std::string::npos) return run_why(r);
    std::optional<std::string> password = Remote::ask(host, "sudo's password" + (host.empty() ? std::string() : " on " + hop_label(host)) + ", to save " + name, true, stop);
    if (!password) return "called off";
    std::string input = *password + "\n";
    wipe(*password);
    r = run_on(host, {"env", "LC_ALL=C", "sudo", "-k", "-S", "-p", "", "/bin/sh", "-c", kCopyOver, "sh", from, to}, input, stop);
    wipe(input);
    if (r.code == 0) return {};
    if (r.out.find("incorrect password") != std::string::npos || r.out.find("Sorry, try again") != std::string::npos || r.out.find("incorrect authentication") != std::string::npos) return "the password was not right";
    return run_why(r);
}

// Writes `from` over `to`, both here, as root; empty, or why not. Which way: sudo_way().

std::string sudo_copy(const std::string& from, const std::string& to, const std::string& name, std::string* how, std::stop_token stop) {
    const std::string way = sudo_way();
    *how = way.substr(way.find_last_of('/') + 1);
    if (way == "osascript") {
        const Ran r = run_local({"osascript", "-e", "on run argv", "-e",
                                 "do shell script \"/bin/sh -c \" & quoted form of item 3 of argv & \" sh \" & quoted form of item 1 of argv & \" \" & quoted form of item 2 of argv with administrator privileges",
                                 "-e", "end run", from, to, kCopyOver},
                                {}, stop);
        if (r.code == 0) return {};
        return r.out.find("-128") != std::string::npos ? "called off" : run_why(r);
    }
    if (way != "sudo") {  // pkexec, or one given by path that is run as it is
        const Ran r = run_local({way, "/bin/sh", "-c", kCopyOver, "sh", from, to}, {}, stop);
        if (r.code == 0) return {};
        if (r.code == 126) return "called off";  // (pkexec: its prompt dismissed)
        if (r.code == 127 && r.out.find("uthoriz") != std::string::npos) return "not allowed";
        return r.code < 0 && r.out.empty() ? way + " could not be run" : run_why(r);
    }
    if (Lsp::find_program("sudo").empty()) return "neither pkexec nor sudo is installed";
    return sudo_run({}, from, to, name, stop);
}

}  // namespace

// "Save with sudo": the file in front written as root, for one blit's user
// cannot write. Its text goes to a file of blit's own (only its user can
// read it) and that is written over the file, where it is, on a thread, by
// the system's way of asking for the right to (sudo_copy); the document is
// saved as it was then once it has been. One on another machine is written
// by that machine's sudo, from a file only its user there can read
// (sudo_there).
DesktopFeature::DesktopFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                               SessionAccess& session)
    : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), frame_(frame), layout_(layout), input_(input), session_(session) {}

DesktopFeature::Ui& DesktopFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

void DesktopFeature::save_sudo() {
    Doc* front = docs_.front_doc();
    if (!front) return;
    Doc& d = *front;
    if (d.read_only || d.term || d.ed.path.empty()) return status_.notify("Save with sudo: the tab in front has no file to save");
    if (tree_address(d.ed.path)) return status_.notify("Save with sudo: what is in a commit or an image is not a file to write");
    const bool over = std::exchange(d.save_over, false);
    if (!session_.sudo_goes_on(d, over)) return;  // (its file changed on disk: asked about first, as any save does)
    if (is_remote(d.ed.path)) return sudo_there(d, over);
    char real[PATH_MAX];
    const std::string path = ::realpath(d.ed.path.c_str(), real) ? std::string(real) : full_path(d.ed.path);
    std::string err, text;
    if (!session_.text_to_save(d, &text, &err)) return status_.notify(err, 1);
    const std::string dir = cache_dir() + "/sudo";
    if (cache_dir().empty() || !fs_mkdirs(dir, &err)) return status_.notify("Save with sudo: no folder for the copy (" + err + ")");
    std::string tmp = dir + "/save-XXXXXX";
    const int fd = ::mkstemp(tmp.data());
    if (fd < 0) return status_.notify(std::string("Save with sudo: ") + std::strerror(errno));
    ::fchmod(fd, 0600);
    bool ok = true;
    for (size_t at = 0; ok && at < text.size();) {
        const ssize_t k = ::write(fd, text.data() + at, text.size() - at);
        if (k < 0 && errno == EINTR) continue;
        ok = k > 0;
        if (ok) at += static_cast<size_t>(k);
    }
    ok = ::close(fd) == 0 && ok;
    if (!ok) {
        ::unlink(tmp.c_str());
        return status_.notify("Save with sudo: the copy could not be written to " + dir);
    }
    session_.history_before_save(d, over);
    SavedAsRoot job;
    job.doc = d.id;
    job.path = d.ed.path;
    job.point = d.ed.save_point();
    ++sudo_pending_;
    status_.notify("Saving " + name_of(path) + " as root\xE2\x80\xA6");
    tasks_.job([this, job, tmp, path](const std::stop_token& stop) -> std::function<void()> {
        SavedAsRoot x = job;
        x.why = sudo_copy(tmp, path, name_of(path), &x.how, stop);
        ::unlink(tmp.c_str());
        return [this, x = std::move(x)] { sudo_done(x); };
    });
    status_.redraw();
}

// The same of a file on another machine.
void DesktopFeature::sudo_there(Doc& d, bool over) {
    std::string err, text, there;
    SavedAsRoot job;
    if (!split_remote(d.ed.path, &job.host, &there)) return;
    if (!session_.text_to_save(d, &text, &err)) return status_.notify(err, 1);
    session_.history_before_save(d, over);
    job.doc = d.id;
    job.path = d.ed.path;
    job.point = d.ed.save_point();
    job.stamp = d.disk_stamp;
    job.over = over;
    ++sudo_pending_;
    status_.notify("Saving " + name_of(there) + " as root on " + hop_label(job.host) + "\xE2\x80\xA6");
    tasks_.job([this, job, text = std::move(text)](const std::stop_token& stop) mutable -> std::function<void()> {
        SavedAsRoot x = std::move(job);
        write_there(&x, std::move(text), stop);
        return [this, x = std::move(x)] { sudo_done(x); };
    });
    status_.redraw();
}

// (On a worker.) What a save there does (remotefiles.cpp), but for how the
// file is written: one changed there since it was read is not written over
// (x->moved, x->stamp), what a change there is written over with is kept.
void DesktopFeature::write_there(SavedAsRoot* x, std::string text, const std::stop_token& stop) {
    constexpr u64 kKeepMost = 16u << 20;
    x->how = "sudo on " + hop_label(x->host);
    std::string there;
    const std::shared_ptr<Remote> r = remote_for(x->path, &there, kRemoteWaitMs, stop);
    if (!r) return void(x->why = remote_error(x->path));
    if (r->windows()) return void(x->why = "a Windows machine has no sudo blit can use");
    if (!x->over) {
        // (One that this user may not look at is for root to write: kFailed goes on.)
        std::string why;
        i64 now = 0;
        const int got = r->look(there, x->stamp ? FileWant{FileWant::kVersion, x->stamp} : FileWant{FileWant::kNone, 0}, true, &why, &now);
        if (got == Remote::kNoAnswer) return void(x->why = why);
        x->gone = got == SafeWrite::kGone;
        if (x->gone || got == SafeWrite::kChanged || got == SafeWrite::kExists) return x->moved = true, void(x->stamp = now);
    }
    if (x->over && text.size() <= kKeepMost) {
        if (r->fetch(there, 0, ~0ull, kKeepMost, &x->was, stop) != 0) x->was.clear();
        x->now = text;
    }
    const Ran made = run_on(x->host, {"/bin/sh", "-c", "umask 077; mktemp \"${TMPDIR:-/tmp}/blit-save-XXXXXX\""}, {}, stop);
    const std::string tmp = made.code == 0 ? last_line(made.out) : std::string();
    if (!tmp.starts_with('/')) return void(x->why = "no file for the copy could be made there (" + run_why(made) + ")");
    if (std::string err; !r->write(tmp, std::move(text), &err)) x->why = "the copy could not be written there (" + err + ")";
    else x->why = sudo_run(x->host, tmp, r->realpath(there), name_of(there), stop);
    (void)run_on(x->host, {"rm", "-f", tmp}, {}, {});  // (stopped too: the copy goes)
    if (RemoteStat st; x->why.empty() && r->stat(there, &st)) x->stamp = st.modified_ns;
}

void DesktopFeature::sudo_done(const SavedAsRoot& x) {
    --sudo_pending_;
    status_.redraw();
    if (x.moved) {  // (changed there since it was read: asked about, as any save there does)
        Doc* const d = docs_.find_doc(x.doc);
        if (!d || d->ed.path != x.path) return;
        d->disk_stamp = x.stamp;
        d->disk_moved = true;
        d->gone = x.gone;
        return void(session_.sudo_goes_on(*d, false));
    }
    if (!x.why.empty()) return status_.notify("Not saved as root (" + x.how + "): " + x.why, 1);
    status_.notify("Saved " + name_of(x.path) + " as root (" + x.how + ")");
    Doc* const d = docs_.find_doc(x.doc);
    if (!d || d->ed.path != x.path) return;
    d->ed.mark_saved_at(x.point);
    d->disk_stamp = x.host.empty() ? file_stamp(d->ed.path) : x.stamp;
    d->disk_moved = d->gone = false;
    if (!x.now.empty()) session_.history_saved_over(*d, x.was, x.now);
    session_.saved_as_root(*d);
}

bool DesktopFeature::sudo_busy() const { return sudo_pending_ > 0; }

// A save refused for want of permission (the file's, or its folder's):
// saving as root offered. (On another machine: it said so, with `why`.)
bool DesktopFeature::save_denied(const Doc& d, bool over, const std::string& why) {
    if (d.ed.path.empty()) return false;
    const u64 id = d.id;
    if (std::string host, there; split_remote(d.ed.path, &host, &there)) {
        // (safewrite's words: errno's, at the end. A box being typed in is not taken away.)
        if ((why.find("Permission denied") == std::string::npos && why.find("Operation not permitted") == std::string::npos) || status_.find_open()) return false;
        const std::string path = d.ed.path;
        const i64 stamp = d.disk_stamp;
        status_.choose("Save " + name_of(there), {"Save with sudo", "Leave it unsaved"}, [this, id, path, over, stamp](int i) {
            Doc* const now = i == 0 ? docs_.find_doc(id) : nullptr;
            if (!now || now->ed.path != path) return;
            now->save_over = over && now->disk_stamp == stamp;  // (what is there was asked about already)
            layout_.tab_focus(id);
            save_sudo();
        });
        status_.find_ask_footer(name_of(there) + " cannot be written by this user on " + hop_label(host));
        return true;
    }
    const std::string path = full_path(d.ed.path);
    const bool there = fs_kind(path) == 1;
    if (::access(there ? path.c_str() : parent_of(path).c_str(), W_OK) == 0 || (errno != EACCES && errno != EPERM)) return false;
    const i64 stamp = over ? file_stamp(path) : 0;
    status_.choose(name_of(path) + " cannot be written by " + (std::getenv("USER") ? std::string(std::getenv("USER")) : std::string("this user")),
                     {"Save with sudo", "Leave it unsaved"}, [this, id, path, over, stamp](int i) {
                         if (i != 0) return;
                         Doc* const now = docs_.find_doc(id);
                         if (!now) return;
                         now->save_over = over && file_stamp(path) == stamp;  // (what is on disk was asked about already)
                         layout_.tab_focus(id);
                         save_sudo();
                     });
    return true;
}

// ---------------------------------------------------------------- the system's dialogs

namespace {

// What a dialog's answer is for, handed to SDL and back.
struct Asked {
    std::shared_ptr<DesktopFeature::Ui> ui;
    int mode = 0;
    u64 doc = 0;
};

}  // namespace

// With files.native_dialogs on (and a window): Open a file, Open a folder
// and Save as ask in the system's own dialog, which on Linux is the desktop
// portal's (xdg-desktop-portal, through SDL: GNOME's, KDE's, the
// compositor's), else zenity's; the answer comes back on a thread and is
// acted on in the event loop (dialogs_done). Where none can be shown, blit's
// own box asks, as it does with the setting off. With no window (a scripted
// run) none is shown, unless SDL_FILE_DIALOG_DRIVER names the way to show
// one (the tests: zenity, a stand-in on PATH).
bool DesktopFeature::native_dialog(int mode) {
    if (!workspace_.config().native_dialogs) return false;
#if defined(__APPLE__)
    if (!frame_.sdl_window()) return false;  // (SDL_FILE_DIALOG_DRIVER names a Unix desktop's way: the Mac has only its own panel)
#else
    if (!frame_.sdl_window() && !SDL_GetHint(SDL_HINT_FILE_DIALOG_DRIVER)) return false;
#endif
    ui();
    // (Where it starts: the file in front's folder, else the folder worked in.)
    std::string start;
    const Doc* front = docs_.front_doc();
    if (front && !front->ed.path.empty() && !is_remote(front->ed.path)) start = mode == kSave ? full_path(front->ed.path) : parent_of(full_path(front->ed.path));
    else if (const std::string* root = workspace_.open_folder(); root && !is_remote(*root)) start = *root;
    Asked* asked = new Asked{ui_, mode, mode == kSave && front ? front->id : 0};
    auto answered = [](void* data, const char* const* list, int) {
        Asked* a = static_cast<Asked*>(data);
        Ui::Answer ans;
        ans.mode = a->mode;
        ans.doc = a->doc;
        ans.failed = list == nullptr;
        if (ans.failed) ans.why = SDL_GetError();  // (SDL's error is the thread's own: read here, not in the event loop)
        for (const char* const* p = list; p && *p; ++p) ans.paths.emplace_back(*p);
        {
            std::lock_guard lock(a->ui->mu);
            a->ui->answers.push_back(std::move(ans));
        }
        delete a;
        post_wake(Wake::kDesktop);
    };
    ++ui_->dialogs;
    const char* at = start.empty() ? nullptr : start.c_str();
    if (mode == kFolder) SDL_ShowOpenFolderDialog(answered, asked, frame_.sdl_window(), at, false);
    else if (mode == kSave) SDL_ShowSaveFileDialog(answered, asked, frame_.sdl_window(), nullptr, 0, at);
    else SDL_ShowOpenFileDialog(answered, asked, frame_.sdl_window(), nullptr, 0, at, true);
    return true;
}

bool DesktopFeature::dialogs_busy() const {
    if (!ui_) return false;
    std::lock_guard lock(ui_->mu);
    return ui_->dialogs > 0 || !ui_->answers.empty();
}

void DesktopFeature::dialogs_done() {
    if (!ui_) return;
    std::vector<Ui::Answer> answers;
    {
        std::lock_guard lock(ui_->mu);
        answers.swap(ui_->answers);
    }
    for (Ui::Answer& a : answers) {
        --ui_->dialogs;
        if (a.failed) {  // (no portal, no zenity: blit's box, and why not the system's)
            status_.notify("The system's file dialog could not be shown" + (a.why.empty() ? std::string() : " (" + a.why + ")") + ": blit's own instead", 1);
            if (a.mode == kSave) input_.save_as_box();
            else input_.find_box(a.mode);
            continue;
        }
        if (a.paths.empty()) continue;  // (called off)
        if (a.mode == kFolder) {
            session_.open_project(a.paths[0]);
        } else if (a.mode == kSave) {
            if (docs_.find_doc(a.doc)) session_.save_named(a.paths[0], a.doc);
        } else {
            input_.remember_place();
            for (const std::string& p : a.paths) docs_.open_file(p);
        }
    }
    status_.redraw();
}

// ---------------------------------------------------------------- the desktop's settings

// A short command's first line of output ("" if it could not run).

std::string first_output_line(std::vector<std::string> argv) {
    ProcessSpec spec;
    spec.argv = std::move(argv);
    std::string out;
    if (process_run(spec, &out, 5000) < 0) out.clear();
    if (const size_t nl = out.find('\n'); nl != std::string::npos) out.resize(nl);
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\'')) out.pop_back();
    while (!out.empty() && out.front() == '\'') out.erase(0, 1);
    return out;
}

namespace {

#if defined(__linux__)
// A key as GTK writes it ("<Control><Alt>Left", "<Primary>period"), as
// SDL's key and mods; false for one this cannot say.
bool gtk_chord(std::string_view s, SDL_Keycode* key, SDL_Keymod* mod) {
    int m = 0;
    while (s.starts_with("<")) {
        const size_t close = s.find('>');
        if (close == std::string_view::npos) return false;
        const std::string_view name = s.substr(1, close - 1);
        if (name == "Control" || name == "Ctrl" || name == "Primary") m |= SDL_KMOD_CTRL;
        else if (name == "Alt" || name == "Mod1") m |= SDL_KMOD_ALT;
        else if (name == "Shift") m |= SDL_KMOD_SHIFT;
        else if (name == "Super" || name == "Meta" || name == "Mod4") m |= SDL_KMOD_GUI;
        else return false;
        s.remove_prefix(close + 1);
    }
    static constexpr std::pair<std::string_view, SDL_Keycode> kNames[] = {
        {"Left", SDLK_LEFT}, {"Right", SDLK_RIGHT}, {"Up", SDLK_UP}, {"Down", SDLK_DOWN}, {"Page_Up", SDLK_PAGEUP}, {"Page_Down", SDLK_PAGEDOWN},
        {"Home", SDLK_HOME}, {"End", SDLK_END}, {"space", SDLK_SPACE}, {"Tab", SDLK_TAB}, {"period", SDLK_PERIOD}, {"semicolon", SDLK_SEMICOLON},
        {"comma", SDLK_COMMA}, {"slash", SDLK_SLASH}, {"minus", SDLK_MINUS}, {"equal", SDLK_EQUALS}, {"grave", SDLK_GRAVE}, {"Return", SDLK_RETURN}};
    *key = 0;
    for (const auto& [n, k] : kNames)
        if (s == n) *key = k;
    if (!*key && s.size() == 1 && std::isalnum(static_cast<unsigned char>(s[0]))) *key = static_cast<SDL_Keycode>(std::tolower(static_cast<unsigned char>(s[0])));
    *mod = static_cast<SDL_Keymod>(m);
    return *key != 0;
}
#endif

}  // namespace

// Whether the desktop asks for less motion: 1 yes, 0 no. $BLIT_REDUCE_MOTION
// (1 or 0) says so in its place (the tests).
int system_reduces_motion() {
    if (const char* e = std::getenv("BLIT_REDUCE_MOTION"); e && *e) return std::strcmp(e, "0") != 0 ? 1 : 0;
#if defined(__APPLE__)
    return blit_mac_reduce_motion();
#else
    // GNOME's setting (Cinnamon, Budgie and Pantheon keep theirs in it too), else KDE's animation speed.
    const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
    const bool kde = desktop && std::strstr(desktop, "KDE");
    if (!kde) {
        const std::string g = first_output_line({"gsettings", "get", "org.gnome.desktop.interface", "enable-animations"});
        if (g == "false") return 1;
        if (g == "true") return 0;
    }
    std::string k = first_output_line({"kreadconfig6", "--group", "KDE", "--key", "AnimationDurationFactor"});
    if (k.empty()) k = first_output_line({"kreadconfig5", "--group", "KDE", "--key", "AnimationDurationFactor"});
    return !k.empty() && std::strtod(k.c_str(), nullptr) == 0.0 ? 1 : 0;
#endif
}


// The desktop's keys (GNOME's workspaces and input sources, as gsettings
// has them) and IBus's (its emoji and Unicode boxes) that are a command's
// keys too: the desktop takes them first, so blit never sees them. A line
// each. $BLIT_DESKTOP_KEYS ("what=<Control><Alt>Left;...") stands in for
// gsettings (the tests). Off Linux, nothing.
std::string DesktopFeature::key_clashes() {
#if defined(__linux__)
    std::vector<std::pair<std::string, std::string>> taken;  // (what has it, the key as GTK writes it)
    if (const char* e = std::getenv("BLIT_DESKTOP_KEYS"); e) {
        const std::string all = e;
        for (size_t at = 0; at < all.size();) {
            const size_t semi = std::min(all.find(';', at), all.size());
            const std::string one = all.substr(at, semi - at);
            if (const size_t eq = one.find('='); eq != std::string::npos) taken.emplace_back(one.substr(0, eq), one.substr(eq + 1));
            at = semi + 1;
        }
    } else {
        static const std::vector<std::pair<std::string, std::string>> asked = [] {
            std::vector<std::pair<std::string, std::string>> out;
            if (first_output_line({"/bin/sh", "-c", "command -v gsettings"}).empty()) return out;
            static constexpr std::pair<const char*, const char*> kKeys[] = {
                {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-left"}, {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-right"},
                {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-up"},   {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-down"},
                {"org.gnome.desktop.wm.keybindings", "move-to-workspace-left"},   {"org.gnome.desktop.wm.keybindings", "move-to-workspace-right"},
                {"org.gnome.desktop.wm.keybindings", "move-to-workspace-up"},     {"org.gnome.desktop.wm.keybindings", "move-to-workspace-down"},
                {"org.gnome.desktop.wm.keybindings", "switch-input-source"},      {"org.freedesktop.ibus.panel.emoji", "hotkey"},
                {"org.freedesktop.ibus.panel.emoji", "unicode-hotkey"},
            };
            for (const auto& [schema, key] : kKeys) {
                const std::string got = first_output_line({"gsettings", "get", schema, key});
                const std::string what = std::string(std::string_view(schema).ends_with("emoji") ? "IBus's " : "the desktop's ") + key;
                for (size_t at = 0; (at = got.find('<', at)) != std::string::npos;) {  // (['<Control><Alt>Left', '<Super>Page_Up'])
                    const size_t end = got.find_first_of("',]", at);
                    out.emplace_back(what, got.substr(at, end == std::string::npos ? std::string::npos : end - at));
                    if (end == std::string::npos) break;
                    at = end;
                }
            }
            return out;
        }();
        taken = asked;
    }
    std::string out;
    for (const auto& [what, chord] : taken) {
        SDL_KeyboardEvent k{};
        if (!gtk_chord(chord, &k.key, &k.mod)) continue;
        const std::vector<std::string> cmds = input_.commands_with_key(k);
        if (cmds.empty()) continue;
        std::string also;
        for (const std::string& c : cmds) also += (also.empty() ? "\"" : ", \"") + c + "\"";
        out += input_.chord_text(static_cast<u32>(k.key), static_cast<u16>(k.mod)) + ": " + what + " has it, before " + also + "\n";
    }
    return out;
#else
    return {};
#endif
}


// The desktop asked again (as blit starts, and each time it comes to the
// front: the setting may have been changed meanwhile), on a thread, as it
// runs a program on Linux.
void DesktopFeature::probe() {
    if (std::exchange(motion_probing_, true)) return;
    tasks_.job([this](const std::stop_token&) -> std::function<void()> {
        return [this, now = system_reduces_motion()] {
            motion_probing_ = false;
            if (std::exchange(system_motion_, now) != now) status_.redraw();
        };
    });
}

// ---------------------------------------------------------------- input methods

// What an input method is composing (Chinese, Japanese, Korean through
// fcitx5 or IBus; Compose and dead keys need none of this, the character
// comes whole as text): shown where it will go until it is committed (as
// text, SDL_EVENT_TEXT_INPUT) or given up (an empty one).
void DesktopFeature::ime_edit(const SDL_TextEditingEvent& e) {
    ime_text_ = e.text ? e.text : "";
    ime_start_ = e.start;
    ime_len_ = e.length;
    status_.redraw();
}

// Each frame: the system told where the cursor is (in the window's points)
// when that has changed, for its list of candidates to open by it; and what
// is being composed drawn there, over the text, underlined, the part the
// method has chosen as the selection is.
void DesktopFeature::ime_layout(FrameDesc& fd) {
    int cw = 0, ch = 0;
    frame_.text_cell(&cw, &ch);
    int x = ime_px_[0], y = ime_px_[1], h = ime_px_[2] > 0 ? ime_px_[2] : ch;
    if (Doc* front = docs_.front_doc(); front && front->term && input_.keys_in_view()) {
        if (!TermTabs::cursor_px(*front->term, cw, ch, &x, &y)) x = y = -1;
        h = ch;
    }
    if (x < 0 || y < 0) return;
    const u32 cols = ime_text_.empty() ? 0 : width_of(ime_text_);
    // (The cursor's offset in what is composed: its start, in characters, as cells.)
    u32 caret = 0;
    if (!ime_text_.empty() && ime_start_ > 0) {
        size_t at = 0;
        for (i32 n = 0; n < ime_start_ && at < ime_text_.size(); ++n) at += static_cast<size_t>(decode_utf8(reinterpret_cast<const u8*>(ime_text_.data()) + at, ime_text_.size() - at).len);
        caret = width_of(std::string_view(ime_text_).substr(0, at));
    }
    const float d = frame_.density() > 0 ? frame_.density() : 1.0f;
    const SDL_Rect area{static_cast<int>(static_cast<float>(x) / d), static_cast<int>(static_cast<float>(y) / d),
                        static_cast<int>(static_cast<float>(std::max<u32>(cols, 1) * static_cast<u32>(cw)) / d), static_cast<int>(static_cast<float>(h) / d)};
    if (area.x != ime_area_.x || area.y != ime_area_.y || area.w != ime_area_.w || area.h != ime_area_.h) {
        ime_area_ = area;
        if (frame_.sdl_window()) SDL_SetTextInputArea(frame_.sdl_window(), &area, static_cast<int>(static_cast<float>(caret * static_cast<u32>(cw)) / d));
    }
    if (!cols || fd.popup_count + 2 > std::size(fd.popups)) return;
    TextBox box;
    box.resize(cols, 1);
    box.put(frame_.font(), 0, 0, ime_text_, 0);
    if (ime_len_ > 0) {  // (the chosen part: cells from its start to its end)
        size_t a = 0, b = 0;
        const u8* p = reinterpret_cast<const u8*>(ime_text_.data());
        for (i32 n = 0; n < ime_start_ + ime_len_ && b < ime_text_.size(); ++n) {
            if (n == ime_start_) a = b;
            b += static_cast<size_t>(decode_utf8(p + b, ime_text_.size() - b).len);
        }
        const u32 c0 = width_of(std::string_view(ime_text_).substr(0, a)), c1 = width_of(std::string_view(ime_text_).substr(0, b));
        for (u32 c = c0; c < c1 && c < cols; ++c) box.cells[c] |= kCellSelected;
    }
    ime_cells_ = std::move(box.cells);
    Popup& q = fd.popups[fd.popup_count++];
    q = Popup{};
    q.x = x, q.y = y + (h - ch) / 2, q.w = static_cast<int>(cols) * cw, q.h = ch;
    q.cols = cols, q.rows = 1;
    q.cells = ime_cells_.data();
    q.border_px = 0;
    q.bg = frame_.frame_theme().bg;
    q.sel = frame_.frame_theme().sel;
    // The underline: a line of the text's colour along its foot.
    static constexpr u32 kNoCell = 0;
    Popup& u = fd.popups[fd.popup_count++];
    u = Popup{};
    const int line = std::max(1, static_cast<int>(std::lround(frame_.text_scale())));
    u.x = q.x, u.y = q.y + ch - line, u.w = q.w, u.h = line;
    u.cols = u.rows = 1;
    u.pad_x = u.w;  // (no cell shows: all margin, in its colour)
    u.cells = &kNoCell;
    u.border_px = 0;
    u.bg = frame_.frame_theme().fg;
}

std::string DesktopFeature::ime_dump() const {
    return "ime \"" + ime_text_ + "\" start " + std::to_string(ime_start_) + " length " + std::to_string(ime_len_) + " area " + std::to_string(ime_area_.x) + "," +
           std::to_string(ime_area_.y) + " " + std::to_string(ime_area_.w) + "x" + std::to_string(ime_area_.h);
}

}  // namespace blit
