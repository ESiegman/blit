// Living on a desktop: saving a file blit's user cannot write (as root, with
// the system's own way of asking: pkexec, sudo, a Mac's administrator
// prompt), or one changed on disk under it or made read-only (asked first,
// "Compare with disk" showing the two); an input method's text being
// composed, drawn at the cursor; a file shown in the system's file manager;
// open files another program changed on disk (git checking out another
// branch, a formatter) read again under their tabs, their undo kept; a
// question asked in a dialog box; blit --diff and --merge's files shown.
#include <dirent.h>
#if defined(__linux__)
#include <dlfcn.h>
#endif
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appimage.hpp"
#include "appremote.hpp"
#include "apphistory.hpp"
#include "appcompare.hpp"
#include "appencoding.hpp"
#include "appgit.hpp"
#include "apphdl.hpp"
#include "apphexdiff.hpp"
#include "appmatlab.hpp"
#include "apppdf.hpp"
#include "appnotebook.hpp"
#include "engine.hpp"
#include "encoding.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "strutil.hpp"
#include "process.hpp"
#include "gitpanel.hpp"
#include "lsp.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif
#include "remote.hpp"
#include "render.hpp"
#include "scripthooks.hpp"
#include "termtabs.hpp"
#include "watch.hpp"
#include "textbox.hpp"
#include "wake.hpp"

namespace blit {

// ---------------------------------------------------------------- saving as root

struct App::DesktopUi {
    struct Done {
        u64 doc = 0;
        std::string path, how, why;  // (how: what it was saved with; why: what went wrong)
        u64 point = 0;
        bool ok = false;
    };
    std::mutex mu;
    std::vector<Done> done;  // (mu)
    std::vector<std::jthread> threads;
    int pending = 0;
    // The system's dialogs' answers (SDL calls back on a thread of its
    // own, or in the event loop): what was chosen, for which.
    struct Answer {
        int mode = 0;  // kFindOpen, kFindFolder, kFindSave
        u64 doc = 0;   // (kFindSave: the document)
        bool failed = false;  // (no dialog could be shown: blit's box instead)
        std::string why;      // (and why not, as SDL said on the thread that tried)
        std::vector<std::string> paths;
    };
    std::vector<Answer> answers;  // (mu)
    int dialogs = 0;              // shown, not answered yet
};

namespace {

// The command that writes `from` over `to` where it is (cat, not cp or mv:
// the file keeps its owner, its mode and its other names), as a shell's.
constexpr const char* kCopyOver = "cat -- \"$1\" > \"$2\"";

struct Ran {
    int code = -1;
    std::string out;
};

Ran run_local(std::vector<std::string> argv, const std::string& input, std::stop_token stop) {
    Ran r;
    std::mutex mu;
    EngineSpec spec;
    spec.argv = std::move(argv);
    spec.input = input;
    auto engine = Engine::run(
        std::move(spec),
        [&](std::string_view line, Engine::Stream) {
            std::lock_guard lock(mu);
            r.out.append(line);
            r.out += '\n';
        },
        [&](const EngineExit& e) {
            std::lock_guard lock(mu);
            r.code = e.started ? e.code : -1;
            if (!e.started && !e.error.empty()) r.out += e.error;
        });
    while (!engine->wait(100))
        if (stop.stop_requested()) engine->cancel();
    return r;
}

std::string last_line(const std::string& out) {
    size_t end = out.size();
    while (end && (out[end - 1] == '\n' || out[end - 1] == ' ')) --end;
    const size_t start = out.rfind('\n', end ? end - 1 : 0);
    return out.substr(start == std::string::npos || end == 0 ? 0 : start + 1, end - (start == std::string::npos || end == 0 ? 0 : start + 1));
}

std::string name_of(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

i64 file_stamp(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

void wipe(std::string& s) {
    volatile char* w = s.data();
    for (size_t i = 0; i < s.size(); ++i) w[i] = 0;
}

}  // namespace

// Writes `from` over `to` as root; empty, or why not. Which way: $BLIT_SUDO
// if set ("pkexec", "sudo", or a program run as pkexec is, with the command
// after it), else on a Mac the system's administrator prompt (osascript),
// elsewhere pkexec where there is a desktop to show its prompt on and sudo
// otherwise, its password asked in blit's box (none if it needs none).
namespace {

std::string sudo_copy(const std::string& from, const std::string& to, const std::string& name, std::string* how, std::stop_token stop) {
    std::string way;
    if (const char* e = std::getenv("BLIT_SUDO"); e && *e) way = e;
#if defined(__APPLE__)
    if (way.empty()) way = "osascript";
#else
    const bool desktop = (std::getenv("WAYLAND_DISPLAY") && *std::getenv("WAYLAND_DISPLAY")) || (std::getenv("DISPLAY") && *std::getenv("DISPLAY"));
    if (way.empty()) way = desktop && !Lsp::find_program("pkexec").empty() ? "pkexec" : "sudo";
#endif
    *how = way.substr(way.find_last_of('/') + 1);
    if (way == "osascript") {
        const Ran r = run_local({"osascript", "-e", "on run argv", "-e",
                                 "do shell script \"cat -- \" & quoted form of item 1 of argv & \" > \" & quoted form of item 2 of argv with administrator privileges",
                                 "-e", "end run", from, to},
                                {}, stop);
        if (r.code == 0) return {};
        return r.out.find("-128") != std::string::npos ? "called off" : last_line(r.out);
    }
    if (way != "sudo") {  // pkexec, or one given by path that is run as it is
        const Ran r = run_local({way, "/bin/sh", "-c", kCopyOver, "sh", from, to}, {}, stop);
        if (r.code == 0) return {};
        if (r.code == 126) return "called off";  // (pkexec: its prompt dismissed)
        if (r.code == 127 && r.out.find("uthoriz") != std::string::npos) return "not allowed";
        return r.code < 0 && r.out.empty() ? way + " could not be run" : last_line(r.out);
    }
    if (Lsp::find_program("sudo").empty()) return "neither pkexec nor sudo is installed";
    // Without a password first (sudo may need none, or remember one).
    Ran r = run_local({"sudo", "-n", "/bin/sh", "-c", kCopyOver, "sh", from, to}, {}, stop);
    if (r.code == 0) return {};
    if (r.out.find("password") == std::string::npos) return last_line(r.out);
    std::optional<std::string> password = Remote::ask("", "sudo's password, to save " + name, true, stop);
    if (!password) return "called off";
    std::string input = *password + "\n";
    wipe(*password);
    r = run_local({"sudo", "-k", "-S", "-p", "", "/bin/sh", "-c", kCopyOver, "sh", from, to}, input, stop);
    wipe(input);
    if (r.code == 0) return {};
    if (r.out.find("incorrect password") != std::string::npos || r.out.find("Sorry, try again") != std::string::npos) return "the password was not right";
    return last_line(r.out);
}

}  // namespace

// "Save with sudo": the file in front written as root, for one blit's user
// cannot write. Its text goes to a file of blit's own (only its user can
// read it) and that is written over the file, where it is, on a thread, by
// the system's way of asking for the right to (sudo_copy); the document is
// saved as it was then once it has been.
void App::save_sudo() {
    Doc& d = *pane_->doc;
    if (d.read_only || d.term || d.ed.path.empty()) return notify("Save with sudo: the tab in front has no file to save");
    if (is_remote(d.ed.path)) return notify("Save with sudo is for a file on this machine");
    if (!desktop_) desktop_ = std::make_shared<DesktopUi>();
    char real[PATH_MAX];
    const std::string path = ::realpath(d.ed.path.c_str(), real) ? std::string(real) : full_path(d.ed.path);
    std::string err;
    const std::string dir = cache_dir() + "/sudo";
    if (cache_dir().empty() || !fs_mkdirs(dir, &err)) return notify("Save with sudo: no folder for the copy (" + err + ")");
    std::string tmp = dir + "/save-XXXXXX";
    const int fd = ::mkstemp(tmp.data());
    if (fd < 0) return notify(std::string("Save with sudo: ") + std::strerror(errno));
    ::fchmod(fd, 0600);
    const std::string text = d.nb && !NotebookFeature::script(d) ? notebooks().json_of(d) : d.ed.buf.text(0, d.ed.buf.size());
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
        return notify("Save with sudo: the copy could not be written to " + dir);
    }
    history().before_save(d);
    DesktopUi::Done job;
    job.doc = d.id;
    job.path = d.ed.path;
    job.point = d.ed.save_point();
    ++desktop_->pending;
    notify("Saving " + name_of(path) + " as root\xE2\x80\xA6");
    std::shared_ptr<DesktopUi> keep = desktop_;
    desktop_->threads.emplace_back([keep, job, tmp, path](std::stop_token stop) mutable {
        job.why = sudo_copy(tmp, path, name_of(path), &job.how, stop);
        job.ok = job.why.empty();
        ::unlink(tmp.c_str());
        {
            std::lock_guard lock(keep->mu);
            keep->done.push_back(std::move(job));
        }
        post_wake(Wake::kDesktop);
    });
    dirty_ = true;
}

void App::sudo_done() {
    if (!desktop_) return;
    std::vector<DesktopUi::Done> done;
    {
        std::lock_guard lock(desktop_->mu);
        done.swap(desktop_->done);
    }
    for (DesktopUi::Done& x : done) {
        --desktop_->pending;
        Doc* d = find_doc(x.doc);
        if (!x.ok) {
            notify("Not saved as root (" + x.how + "): " + x.why, 1);
            continue;
        }
        notify("Saved " + name_of(x.path) + " as root (" + x.how + ")");
        if (!d || d->ed.path != x.path) continue;
        d->ed.mark_saved_at(x.point);
        d->disk_stamp = file_stamp(d->ed.path);
        d->disk_moved = d->gone = false;
        history().saved(*d);
        if (cfg_.git) git_->refresh();
        if (lsp_doc_ == d && lsp_->attached()) lsp_->did_save();
        if (script_) script_write(true, x.doc);
    }
    if (desktop_->pending == 0) desktop_->threads.clear();  // (each has ended)
    dirty_ = true;
}

bool App::sudo_busy() const { return desktop_ && desktop_->pending > 0; }

// A save refused for want of permission (the file's, or its folder's, on
// this machine): saving as root offered.
bool App::save_denied(const Doc& d) {
    if (is_remote(d.ed.path) || d.ed.path.empty()) return false;
    const std::string path = full_path(d.ed.path);
    const bool there = fs_kind(path) == 1;
    if (::access(there ? path.c_str() : parent_of(path).c_str(), W_OK) == 0 || (errno != EACCES && errno != EPERM)) return false;
    const u64 id = d.id;
    find_choose_item(name_of(path) + " cannot be written by " + (std::getenv("USER") ? std::string(std::getenv("USER")) : std::string("this user")),
                     {"Save with sudo", "Leave it unsaved"}, [this, id](int i) {
                         if (i != 0) return;
                         Pane* where = nullptr;
                         size_t at = 0;
                         if (!find_doc(id, &where, &at)) return;
                         focus_pane(where);
                         tab_show(at);
                         save_sudo();
                     });
    return true;
}

// ---------------------------------------------------------------- the system's dialogs

namespace {

// What a dialog's answer is for, handed to SDL and back.
struct Asked {
    std::shared_ptr<App::DesktopUi> ui;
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
bool App::native_dialog(int mode) {
    if (!cfg_.native_dialogs) return false;
#if defined(__APPLE__)
    if (!win_) return false;  // (SDL_FILE_DIALOG_DRIVER names a Unix desktop's way: the Mac has only its own panel)
#else
    if (!win_ && !SDL_GetHint(SDL_HINT_FILE_DIALOG_DRIVER)) return false;
#endif
    if (!desktop_) desktop_ = std::make_shared<DesktopUi>();
    // (Where it starts: the file in front's folder, else the folder worked in.)
    std::string start;
    if (pane_->doc && !pane_->doc->ed.path.empty() && !is_remote(pane_->doc->ed.path)) start = mode == kFindSave ? full_path(pane_->doc->ed.path) : parent_of(full_path(pane_->doc->ed.path));
    else if (const std::string* root = panel_root(); root && !is_remote(*root)) start = *root;
    Asked* asked = new Asked{desktop_, mode, mode == kFindSave && pane_->doc ? pane_->doc->id : 0};
    auto answered = [](void* data, const char* const* list, int) {
        Asked* a = static_cast<Asked*>(data);
        DesktopUi::Answer ans;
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
    ++desktop_->dialogs;
    const char* at = start.empty() ? nullptr : start.c_str();
    if (mode == kFindFolder) SDL_ShowOpenFolderDialog(answered, asked, win_, at, false);
    else if (mode == kFindSave) SDL_ShowSaveFileDialog(answered, asked, win_, nullptr, 0, at);
    else SDL_ShowOpenFileDialog(answered, asked, win_, nullptr, 0, at, true);
    return true;
}

void App::dialogs_done() {
    if (!desktop_) return;
    std::vector<DesktopUi::Answer> answers;
    {
        std::lock_guard lock(desktop_->mu);
        answers.swap(desktop_->answers);
    }
    for (DesktopUi::Answer& a : answers) {
        --desktop_->dialogs;
        if (a.failed) {  // (no portal, no zenity: blit's box, and why not the system's)
            notify("The system's file dialog could not be shown" + (a.why.empty() ? std::string() : " (" + a.why + ")") + ": blit's own instead", 1);
            if (a.mode == kFindSave) save_as_box();
            else find_open(a.mode);
            continue;
        }
        if (a.paths.empty()) continue;  // (called off)
        if (a.mode == kFindFolder) {
            project_open(a.paths[0]);
        } else if (a.mode == kFindSave) {
            if (find_doc(a.doc)) save_named(a.paths[0], a.doc);
        } else {
            remember_place();
            for (const std::string& p : a.paths) open_path(p.c_str());
        }
    }
    dirty_ = true;
}

// ---------------------------------------------------------------- the desktop's settings

namespace {

// A short command's first line of output ("" if it could not run).
std::string first_line(std::vector<std::string> argv) {
    ProcessSpec spec;
    spec.argv = std::move(argv);
    std::string out;
    if (process_run(spec, &out, 5000) < 0) out.clear();
    if (const size_t nl = out.find('\n'); nl != std::string::npos) out.resize(nl);
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\'')) out.pop_back();
    while (!out.empty() && out.front() == '\'') out.erase(0, 1);
    return out;
}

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
        const std::string g = first_line({"gsettings", "get", "org.gnome.desktop.interface", "enable-animations"});
        if (g == "false") return 1;
        if (g == "true") return 0;
    }
    std::string k = first_line({"kreadconfig6", "--group", "KDE", "--key", "AnimationDurationFactor"});
    if (k.empty()) k = first_line({"kreadconfig5", "--group", "KDE", "--key", "AnimationDurationFactor"});
    return !k.empty() && std::strtod(k.c_str(), nullptr) == 0.0 ? 1 : 0;
#endif
}

}  // namespace

// The desktop's keys (GNOME's workspaces and input sources, as gsettings
// has them) and IBus's (its emoji and Unicode boxes) that are a command's
// keys too: the desktop takes them first, so blit never sees them. A line
// each. $BLIT_DESKTOP_KEYS ("what=<Control><Alt>Left;...") stands in for
// gsettings (the tests). Off Linux, nothing.
std::string App::desktop_key_clashes() const {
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
            if (first_line({"/bin/sh", "-c", "command -v gsettings"}).empty()) return out;
            static constexpr std::pair<const char*, const char*> kKeys[] = {
                {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-left"}, {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-right"},
                {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-up"},   {"org.gnome.desktop.wm.keybindings", "switch-to-workspace-down"},
                {"org.gnome.desktop.wm.keybindings", "move-to-workspace-left"},   {"org.gnome.desktop.wm.keybindings", "move-to-workspace-right"},
                {"org.gnome.desktop.wm.keybindings", "move-to-workspace-up"},     {"org.gnome.desktop.wm.keybindings", "move-to-workspace-down"},
                {"org.gnome.desktop.wm.keybindings", "switch-input-source"},      {"org.freedesktop.ibus.panel.emoji", "hotkey"},
                {"org.freedesktop.ibus.panel.emoji", "unicode-hotkey"},
            };
            for (const auto& [schema, key] : kKeys) {
                const std::string got = first_line({"gsettings", "get", schema, key});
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
        const std::vector<std::string> cmds = commands_with_key(k);
        if (cmds.empty()) continue;
        std::string also;
        for (const std::string& c : cmds) also += (also.empty() ? "\"" : ", \"") + c + "\"";
        out += chord_text(k.key, k.mod) + ": " + what + " has it, before " + also + "\n";
    }
    return out;
#else
    return {};
#endif
}


// The desktop asked again (as blit starts, and each time it comes to the
// front: the setting may have been changed meanwhile), on a thread, as it
// runs a program on Linux.
void App::desktop_probe() {
    if (motion_probing_.exchange(true)) return;
    if (motion_probe_.joinable()) motion_probe_.join();
    motion_probe_ = std::jthread([this] {
        const int now = system_reduces_motion();
        if (system_motion_.exchange(now) != now) post_wake(Wake::kDesktop);
        motion_probing_ = false;
    });
}

void App::desktop_sync() { set_state_in_repo(cfg_.state_in_repo); }

// ---------------------------------------------------------------- blit --doctor

namespace {

std::string env_or(const char* name, const char* none = "(not set)") {
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : std::string(none);
}

#if defined(__linux__)
// Whether a program of this name is running (its /proc/PID/comm), for the
// input method's daemons.
bool running(std::initializer_list<const char*> names) {
    DIR* d = ::opendir("/proc");
    if (!d) return false;
    bool found = false;
    while (const dirent* e = ::readdir(d)) {
        if (found || e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        std::string comm;
        if (FILE* f = std::fopen((std::string("/proc/") + e->d_name + "/comm").c_str(), "r")) {
            char buf[64];
            if (std::fgets(buf, sizeof buf, f)) comm = buf;
            std::fclose(f);
        }
        while (!comm.empty() && comm.back() == '\n') comm.pop_back();
        for (const char* n : names) found = found || comm == n;
    }
    ::closedir(d);
    return found;
}

std::string proc_line(const char* file) {
    std::string s;
    if (FILE* f = std::fopen(file, "r")) {
        char buf[64];
        if (std::fgets(buf, sizeof buf, f)) s = buf;
        std::fclose(f);
    }
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s.empty() ? std::string("?") : s;
}
#endif

}  // namespace

// What blit finds of the desktop it runs on, for a bug report or for
// finding out why something looks or behaves as it does: the display
// server and the compositor, each display's scale, the input method, the
// GPU, the font as fontconfig matches it, inotify's limits, the folders
// blit keeps things in, and what a login shell's environment would add.
#if defined(__linux__)
namespace {
// libdecor, which SDL loads to draw a window's frame on Wayland where the
// compositor draws none.
bool libdecor_here() {
    for (const char* lib : {"libdecor-0.so.0", "libdecor-0.so"})
        if (void* h = dlopen(lib, RTLD_LAZY | RTLD_LOCAL)) {
            dlclose(h);
            return true;
        }
    return false;
}
// A compositor that draws no frames for other programs (GNOME's Mutter has
// no xdg-decoration): SDL draws them with libdecor, or there are none.
bool frameless_compositor() {
    const char* d = std::getenv("XDG_CURRENT_DESKTOP");
    if (!d) return false;
    std::string s(d);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s.find("gnome") != std::string::npos;
}
}  // namespace

void App::wayland_frames_check() {
    const char* wl = std::getenv("WAYLAND_DISPLAY");
    const char* x = std::getenv("DISPLAY");
    const char* asked = std::getenv("SDL_VIDEO_DRIVER");
    if (!wl || !*wl || !x || !*x || (asked && *asked) || !frameless_compositor() || libdecor_here()) return;
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
    std::fprintf(stderr, "blit: GNOME draws no title bar for Wayland programs and libdecor is not installed (libdecor-0-0 on Debian and Ubuntu, libdecor on Fedora and Arch): "
                         "drawing through XWayland instead, which has one (SDL_VIDEO_DRIVER=wayland keeps Wayland)\n");
}
#else
void App::wayland_frames_check() {}
#endif

void App::doctor() {
    std::printf("\n");
    const char* driver = SDL_GetCurrentVideoDriver();
    std::printf("display     %s%s\n", driver ? driver : "none", doctor_display_.empty() ? "" : ("  (no display could be reached: " + doctor_display_ + ")").c_str());
#if defined(__linux__)
    std::printf("            session %s, desktop %s, WAYLAND_DISPLAY %s, DISPLAY %s\n", env_or("XDG_SESSION_TYPE").c_str(), env_or("XDG_CURRENT_DESKTOP").c_str(),
                env_or("WAYLAND_DISPLAY").c_str(), env_or("DISPLAY").c_str());
    if (const char* sdl = std::getenv("SDL_VIDEO_DRIVER"); sdl && *sdl) std::printf("            SDL_VIDEO_DRIVER=%s\n", sdl);
#endif
    int n = 0;
    if (SDL_DisplayID* ids = SDL_GetDisplays(&n)) {
        for (int i = 0; i < n; ++i) {
            const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(ids[i]);
            const char* name = SDL_GetDisplayName(ids[i]);
            std::printf("            %s: %dx%d, scale %g, pixel density %g, %g Hz\n", name ? name : "a display", m ? m->w : 0, m ? m->h : 0,
                        static_cast<double>(SDL_GetDisplayContentScale(ids[i])), static_cast<double>(m ? m->pixel_density : 0.0f),
                        static_cast<double>(m ? m->refresh_rate : 0.0f));
        }
        SDL_free(ids);
    }
#if defined(__linux__)
    // The input method: what the toolkits are told to use, and what runs.
    const bool fcitx = running({"fcitx5", "fcitx"}), ibus = running({"ibus-daemon"});
    std::printf("input       XMODIFIERS %s, GTK_IM_MODULE %s, QT_IM_MODULE %s, SDL_IM_MODULE %s\n", env_or("XMODIFIERS").c_str(), env_or("GTK_IM_MODULE").c_str(),
                env_or("QT_IM_MODULE").c_str(), env_or("SDL_IM_MODULE").c_str());
    std::printf("            running: %s%s\n", fcitx ? "fcitx5" : ibus ? "ibus" : "no fcitx5 nor ibus",
                fcitx || ibus ? " (blit shows what it composes at the cursor, and its candidates open there)" : " (dead keys and Compose still work)");
    if (!commands_) commands_create();  // (--doctor stops before they are made: their keys, to compare)
    if (const std::string clashes = desktop_key_clashes(); !clashes.empty()) {
        std::printf("keys        the desktop's that blit never sees (blit.keys in init.lua gives a command others):\n");
        for (size_t at = 0; at < clashes.size();) {
            const size_t nl = std::min(clashes.find('\n', at), clashes.size());
            std::printf("          %s\n", clashes.substr(at, nl - at).c_str());
            at = nl + 1;
        }
    }
#endif
    std::printf("drawing     %s\n", !gpu_->software()          ? "the GPU's driver (--software or BLIT_SOFTWARE=1: with the CPU, lavapipe)"
                                     : gpu_->gpu_failed().empty() ? "with the CPU (lavapipe), as asked"
                                                                 : ("with the CPU (lavapipe): the GPU failed: " + gpu_->gpu_failed()).c_str());
    if (*gpu_->driver()) std::printf("            %s; %s\n", gpu_->driver(), gpu_->draw_info());
#if defined(__linux__)
    std::printf("            on a machine with two GPUs: %s\n",
                std::getenv("DRI_PRIME") || std::getenv("MESA_VK_DEVICE_SELECT") ? "as DRI_PRIME or MESA_VK_DEVICE_SELECT chooses"
                : cfg_.window_gpu == "discrete"                              ? "the GPU of its own (window.gpu = \"discrete\")"
                                                                              : "the GPU built in, which uses less power (window.gpu = \"discrete\": the other)");
    if (driver && std::strcmp(driver, "wayland") == 0) {
        const bool frameless = frameless_compositor(), decor = libdecor_here();
        std::printf("frames      %s\n", !frameless ? "the compositor's own (xdg-decoration)"
                                         : decor    ? "drawn by SDL with libdecor (GNOME draws none for Wayland programs)"
                                                    : "none: GNOME draws none for Wayland programs and libdecor is not installed (libdecor-0-0 on Debian and Ubuntu, libdecor on Fedora and Arch)");
    } else if (driver && std::strcmp(driver, "x11") == 0 && std::getenv("WAYLAND_DISPLAY") && frameless_compositor() && !libdecor_here()) {
        std::printf("frames      the window manager's, through XWayland (on Wayland GNOME would draw none: libdecor is not installed)\n");
    }
#endif
    for (const char* v : {"BLIT_SOFTWARE", "VK_DRIVER_FILES", "VK_ICD_FILENAMES"})
        if (const char* e = std::getenv(v); e && *e) std::printf("            %s=%s\n", v, e);
    // The font as fontconfig would choose it for the family asked for.
    {
        const std::string family = cfg_.font_family.empty() ? std::string("monospace") : cfg_.font_family;
        const std::string m = first_line({"fc-match", family});
        std::printf("fontconfig  %s -> %s\n", family.c_str(), m.empty() ? "(no fc-match here)" : m.c_str());
    }
#if defined(__linux__)
    std::printf("inotify     %s watches, %s instances a user (fs.inotify.max_user_watches, max_user_instances)\n", proc_line("/proc/sys/fs/inotify/max_user_watches").c_str(),
                proc_line("/proc/sys/fs/inotify/max_user_instances").c_str());
    if (watch_) std::printf("            folders looked at every 2 s rather than watched: %zu (panel.watch_poll \"%s\")\n", watch_->polled(), cfg_.watch_poll.c_str());
    else std::printf("            panel.watch_poll \"%s\"\n", cfg_.watch_poll.c_str());
#endif
    std::printf("folders     config %s\n            state  %s\n            data   %s\n            cache  %s\n", parent_of(init_path_).c_str(), blit_state_dir().c_str(),
                blit_data_dir().c_str(), cache_dir().c_str());
    if (const std::string* root = panel_root()) std::printf("            this project's  %s\n", parent_of(project_state(*root, "x")).c_str());
    // What a login shell would have that this environment has not (blit
    // started from a desktop's menu has its session's environment).
    std::string login_path;
    const bool asked = fs_run({}, "printf %s \"$PATH\"", &login_path, 5000);
    const std::string path = env_or("PATH", "");
    std::string missing;
    for (size_t at = 0; asked && at <= login_path.size();) {
        size_t end = login_path.find(':', at);
        if (end == std::string::npos) end = login_path.size();
        const std::string dir = login_path.substr(at, end - at);
        at = end + 1;
        if (!dir.empty() && (":" + path + ":").find(":" + dir + ":") == std::string::npos) missing += (missing.empty() ? "" : ":") + dir;
    }
    std::printf("login env   SHELL %s; %s\n", env_or("SHELL").c_str(),
                !asked ? "its login shell could not be asked" : missing.empty() ? "PATH has all a login shell's" : ("a login shell's PATH has more: " + missing).c_str());
    const int motion = system_reduces_motion();
    std::printf("motion      the desktop %s less motion; look.reduce_motion \"%s\": animations %s\n", motion ? "asks for" : "does not ask for", cfg_.reduce_motion.c_str(),
                cfg_.reduce_motion == "on" || (cfg_.reduce_motion == "system" && motion) ? "off" : cfg_.look_animations ? "on" : "off (look.animations)");
#if defined(__linux__)
    std::printf("as root     %s\n", !Lsp::find_program("pkexec").empty() ? "pkexec (Save with sudo)" : !Lsp::find_program("sudo").empty() ? "sudo, its password asked in blit (Save with sudo)" : "neither pkexec nor sudo");
    std::printf("dialogs     %s; files.native_dialogs %s\n", running({"xdg-desktop-portal"}) ? "xdg-desktop-portal running" : "no xdg-desktop-portal running (zenity, if installed)",
                cfg_.native_dialogs ? "on" : "off");
#endif
    std::printf("screen reader  none: SDL3 has no accessibility API, and blit draws its own text, so Orca and VoiceOver do not see it\n");
}

// ---------------------------------------------------------------- keyboard layouts

// A chord typed on a layout without Latin letters (Russian, Greek, Hebrew,
// Arabic). SDL gives such a layout's letter keys the keycodes a US
// keyboard's would have (SDL_HINT_KEYCODE_OPTIONS's "latin_letters", on by
// default), so Ctrl+С is Ctrl+C already; where it has not (that turned off,
// or a key it leaves out), a key held with Ctrl, Alt or Cmd whose keycode
// is no ASCII character is taken as the key in its place on a US keyboard.
// A Latin layout's own keys (AZERTY's, Dvorak's) stay as they are: Ctrl+Z
// is where the Z is.
SDL_KeyboardEvent App::latin_key(const SDL_KeyboardEvent& k) {
    if (!(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) || (k.key & SDLK_SCANCODE_MASK) || k.key < 0x80) return k;
    SDL_KeyboardEvent out = k;
    const SDL_Scancode s = k.scancode;
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) out.key = SDLK_A + static_cast<SDL_Keycode>(s - SDL_SCANCODE_A);
    else if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) out.key = SDLK_1 + static_cast<SDL_Keycode>(s - SDL_SCANCODE_1);
    else if (s == SDL_SCANCODE_0) out.key = SDLK_0;
    else {
        static constexpr std::pair<SDL_Scancode, SDL_Keycode> kRest[] = {
            {SDL_SCANCODE_MINUS, SDLK_MINUS}, {SDL_SCANCODE_EQUALS, SDLK_EQUALS}, {SDL_SCANCODE_LEFTBRACKET, SDLK_LEFTBRACKET},
            {SDL_SCANCODE_RIGHTBRACKET, SDLK_RIGHTBRACKET}, {SDL_SCANCODE_BACKSLASH, SDLK_BACKSLASH}, {SDL_SCANCODE_SEMICOLON, SDLK_SEMICOLON},
            {SDL_SCANCODE_APOSTROPHE, SDLK_APOSTROPHE}, {SDL_SCANCODE_GRAVE, SDLK_GRAVE}, {SDL_SCANCODE_COMMA, SDLK_COMMA},
            {SDL_SCANCODE_PERIOD, SDLK_PERIOD}, {SDL_SCANCODE_SLASH, SDLK_SLASH}};
        for (const auto& [sc, key] : kRest)
            if (s == sc) out.key = key;
    }
    return out;
}

// ---------------------------------------------------------------- input methods

// What an input method is composing (Chinese, Japanese, Korean through
// fcitx5 or IBus; Compose and dead keys need none of this, the character
// comes whole as text): shown where it will go until it is committed (as
// text, SDL_EVENT_TEXT_INPUT) or given up (an empty one).
void App::ime_edit(const SDL_TextEditingEvent& e) {
    ime_text_ = e.text ? e.text : "";
    ime_start_ = e.start;
    ime_len_ = e.length;
    dirty_ = true;
}

// Each frame: the system told where the cursor is (in the window's points)
// when that has changed, for its list of candidates to open by it; and what
// is being composed drawn there, over the text, underlined, the part the
// method has chosen as the selection is.
void App::ime_layout(FrameDesc& fd) {
    const int cw = text_cw(), ch = text_ch();
    int x = ime_px_[0], y = ime_px_[1], h = ime_px_[2] > 0 ? ime_px_[2] : ch;
    if (pane_->doc && pane_->doc->term && !find_open_ && !panel_has_keyboard()) {
        if (!TermTabs::cursor_px(*pane_->doc->term, cw, ch, &x, &y)) x = y = -1;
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
    const float d = density_ > 0 ? density_ : 1.0f;
    const SDL_Rect area{static_cast<int>(static_cast<float>(x) / d), static_cast<int>(static_cast<float>(y) / d),
                        static_cast<int>(static_cast<float>(std::max<u32>(cols, 1) * static_cast<u32>(cw)) / d), static_cast<int>(static_cast<float>(h) / d)};
    if (area.x != ime_area_.x || area.y != ime_area_.y || area.w != ime_area_.w || area.h != ime_area_.h) {
        ime_area_ = area;
        if (win_) SDL_SetTextInputArea(win_, &area, static_cast<int>(static_cast<float>(caret * static_cast<u32>(cw)) / d));
    }
    if (!cols || fd.popup_count + 2 > std::size(fd.popups)) return;
    TextBox box;
    box.resize(cols, 1);
    box.put(*font_, 0, 0, ime_text_, 0);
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
    q.bg = theme_.bg;
    q.sel = theme_.sel;
    // The underline: a line of the text's colour along its foot.
    static constexpr u32 kNoCell = 0;
    Popup& u = fd.popups[fd.popup_count++];
    u = Popup{};
    const int line = std::max(1, static_cast<int>(std::lround(scale_)));
    u.x = q.x, u.y = q.y + ch - line, u.w = q.w, u.h = line;
    u.cols = u.rows = 1;
    u.pad_x = u.w;  // (no cell shows: all margin, in its colour)
    u.cells = &kNoCell;
    u.border_px = 0;
    u.bg = theme_.fg;
}

std::string App::ime_dump() const {
    return "ime \"" + ime_text_ + "\" start " + std::to_string(ime_start_) + " length " + std::to_string(ime_len_) + " area " + std::to_string(ime_area_.x) + "," +
           std::to_string(ime_area_.y) + " " + std::to_string(ime_area_.w) + "x" + std::to_string(ime_area_.h);
}

}  // namespace blit

#include "a11y.hpp"

namespace blit {

// ---------------------------------------------------------------- screen readers

// What has the keyboard, told to the screen reader (a11y.hpp), if one
// listens: the box that finds things (what it is for and what is typed;
// the row chosen, read out as it changes), the side panel's row, else the
// tab in front (a file's text, its caret and selection). Started at the
// first turn with a window (or with the tests' bus).
void App::a11y_sync() {
    if (!a11y_tried_) {
        if (!win_ && !std::getenv("AT_SPI_BUS_ADDRESS")) return;
        a11y_tried_ = true;
        a11y_ = A11y::start("blit");
    }
    if (!a11y_ || !pane_ || !pane_->doc) return;
    A11yFocus f;
    std::string key;
    std::string chosen;
    if (find_open_) {
        std::string heading, typed;
        find_a11y(&heading, &typed, &chosen);
        f.kind = A11yFocus::kEntry;
        f.name = heading;
        f.description = chosen;
        f.rev = std::hash<std::string>{}(typed);
        f.text = [typed] { return typed; };
        f.caret = typed.size();
        f.editable = true;
        key = "find " + heading;
    } else if (panel_has_keyboard()) {
        static const char* const kTabs[] = {"Files", "Problems", "Git", "Profile", "Debug", "Build", "Tests", "Targets"};
        const u32 tab = panel_tab();
        f.kind = A11yFocus::kListItem;
        const std::string row = tab == 0 ? panel_selected() : std::string();
        f.name = std::string(tab < std::size(kTabs) ? kTabs[tab] : "Side panel") + (row.empty() ? "" : ": " + row.substr(row.rfind('/') + 1));
        key = "panel " + std::to_string(tab) + " " + row;
    } else {
        Doc& d = *pane_->doc;
        f.kind = d.term ? A11yFocus::kTerminal : A11yFocus::kText;
        f.name = d.title.empty() ? (d.ed.path.empty() ? std::string("Untitled") : d.ed.path.substr(d.ed.path.rfind('/') + 1)) : d.title;
        f.description = d.read_only ? "read only" : "";
        f.editable = !d.read_only && !d.term;
        if (!d.term) {
            const Editor& ed = d.ed;
            static constexpr u64 kMost = 1u << 20;  // (a file's first megabyte: past it, the caret's place is the end)
            f.rev = ed.revision();
            f.text = [&ed] { return ed.buf.text(0, std::min<u64>(ed.buf.size(), kMost)); };
            f.caret = std::min<u64>(ed.cursor(), kMost);
            u64 lo = ed.sel_min(), hi = ed.sel_max();
            if (vim_selection(&lo, &hi) || hi > lo) f.sel0 = std::min<u64>(lo, kMost), f.sel1 = std::min<u64>(hi, kMost);
        }
        key = "doc " + std::to_string(d.id);
    }
    if (key != a11y_key_) a11y_key_ = key, ++a11y_id_;
    f.id = a11y_id_;
    a11y_->update(f);
    if (chosen != a11y_chosen_) {
        a11y_chosen_ = chosen;
        if (!chosen.empty()) a11y_->announce(chosen, false);
    }
}

void App::a11y_say(const std::string& text, bool urgent) {
    if (a11y_) a11y_->announce(text, urgent);
}

// ---------------------------------------------------------------- a file changed on disk, or read-only, saved

// A file changed on disk (or on its machine) under a tab with changes of
// its own: the tab keeps them, a notice says so, and the next save asks
// first whether to write over what is there now.
void App::disk_changed_under(Doc& d) {
    d.disk_moved = true;
    notify(base_name(d.ed.path) + " changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two)", 1);
}

// Saving a file that changed on disk under it: asked in the box (its footer
// says why), with what is on disk compared on the way if wanted. (wait: a
// box that is open is not taken; the question waits for it to close, as
// the second file of Save all waits for the first's answer.) Closing its
// tab, or quitting, that saved it goes on once it is saved over it, and is
// called off by anything else (Compare with disk, Esc, or another box).
void App::save_ask(u64 doc, bool wait) {
    const Doc* d = find_doc(doc);
    if (!d) return;
    if (wait && find_is_open()) {
        if (std::ranges::find(save_waiting_, doc) == save_waiting_.end()) save_waiting_.push_back(doc);
        return;
    }
    const std::string name = base_name(d->ed.path);
    auto off = [this, doc] {
        if (close_after_ask_ == doc) close_after_ask_ = 0;
        quit_after_ask_ = false;
    };
    find_preview_item("Save " + name, {"Save over it", "Compare with disk"}, 0, nullptr, [this, doc, off](int i) {
        Pane* where = nullptr;
        size_t at = 0;
        Doc* const now = find_doc(doc, &where, &at);
        if (!now || i != 0) off();
        if (!now || i < 0) return;
        focus_pane(where);
        tab_show(at);
        if (i == 1) return disk_compare();
        now->save_over = true;
        const bool saved = save();
        const bool closing = close_after_ask_ == doc;
        if (closing) close_after_ask_ = 0;
        if (saved && closing && find_doc(doc, &where, &at)) {  // (a script's handler may have closed it meanwhile)
            focus_pane(where);
            tab_close(at);  // (another machine's: once it has been written there)
        }
        if (!saved) quit_after_ask_ = false;
        else if (quit_after_ask_ && !save_asks_waiting()) {  // (the last one asked about: on to what is left, or out)
            quit_after_ask_ = false;
            request_quit();
        }
    }, off);
    find_ask_footer(name + " changed on disk since it was read here");
}

// Saving a file made read-only (no write permission for its owner, or for
// anyone): asked in the box first. "Save anyway" writes it, keeping its
// mode; anything else leaves it unsaved (and calls off the close or quit
// that saved it). Saving all files, or with another box open, it is left
// unsaved and said.
void App::save_ask_read_only(u64 doc) {
    const Doc* d = find_doc(doc);
    if (!d) return;
    const std::string name = base_name(d->ed.path);
    if (saving_all_ || find_is_open()) return notify(name + " is read-only: not saved (:w!, or saving it by itself and choosing Save anyway, writes it)", 1);
    auto off = [this, doc] {
        if (close_after_ask_ == doc) close_after_ask_ = 0;
        quit_after_ask_ = false;
    };
    find_preview_item("Save " + name, {"Save anyway", "Leave it unsaved"}, 0, nullptr, [this, doc, off](int i) {
        Pane* where = nullptr;
        size_t at = 0;
        Doc* const now = find_doc(doc, &where, &at);
        if (!now || i != 0) return off();
        focus_pane(where);
        tab_show(at);
        now->save_read_only = true;
        const bool saved = save();
        const bool closing = close_after_ask_ == doc;
        if (closing) close_after_ask_ = 0;
        if (saved && closing && find_doc(doc, &where, &at)) {
            focus_pane(where);
            tab_close(at);
        }
        if (!saved) quit_after_ask_ = false;
    }, off);
    find_ask_footer(name + " is read-only");
}

// Whether a file is still waiting to be asked about.
bool App::save_asks_waiting() {
    return std::ranges::any_of(save_waiting_, [this](u64 doc) {
        const Doc* d = find_doc(doc);
        return d && d->disk_moved && d->ed.modified();
    });
}

// The box is free: the next file waiting to be asked about (one closed,
// saved or no longer changed since is passed over; a quit waiting for the
// answers goes on when there is none left to ask about).
void App::save_ask_next() {
    while (!save_waiting_.empty() && !find_is_open()) {
        const u64 doc = save_waiting_.front();
        save_waiting_.erase(save_waiting_.begin());
        if (const Doc* d = find_doc(doc); d && d->disk_moved && d->ed.modified()) save_ask(doc);
    }
    if (quit_after_ask_ && save_waiting_.empty() && !find_is_open()) {
        quit_after_ask_ = false;
        request_quit();
    }
}

// "Compare with disk": what the file in front has here against what its
// file has on disk now (another machine's is read there first, on a thread).
void App::disk_compare() {
    const Doc& d = *pane_->doc;
    if (d.ed.path.empty() || d.read_only || d.loading || d.drawn_over()) return notify("The tab in front is not a saved file: nothing on disk to compare it with");
    if (is_remote(d.ed.path)) return remote().compare(d);  // (shown when it has been read: disk_compare_show)
    std::string disk;
    if (!fs_read(d.ed.path, &disk, 1ull << 30)) return notify("Cannot read " + base_name(d.ed.path));
    disk_compare_show(d.id, disk);
}

// The comparison, in a tab beside the file (the same one again, if it is still there).
void App::disk_compare_show(u64 doc, std::string_view disk) {
    Pane* where = nullptr;
    size_t at = 0;
    Doc* src = find_doc(doc, &where, &at);
    if (!src) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    diff_text(disk, src->nb && !NotebookFeature::script(*src) ? notebooks().json_of(*src) : src->ed.buf.text(0, src->ed.buf.size()), &text, &off, &style, &first);  // (a notebook: as it would be saved)
    std::string host, there;
    const std::string title = base_name(src->ed.path) + (split_remote(src->ed.path, &host, &there) ? " (against disk, " + host + ")" : " (against disk)");  // (another machine's names it)
    Pane* const keep = pane_;
    pane_ = where;
    Doc* tab = nullptr;
    for (size_t i = 0; i < where->docs.size() && !tab; ++i)
        if (where->docs[i]->read_only && where->docs[i]->title == title) tab = where->docs[i].get(), at = i;
    if (!tab) {
        tab = add_doc(++at);
        tab->title = title;
        tab->read_only = true;
    }
    debug_tab_fill(*tab, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first), 0);
    tab_show(at);
    pane_ = keep;
    pick_theme();
    dirty_ = true;
}

std::string App::a11y_dump() const { return a11y_ ? "on: " + a11y_key_ : "off"; }

// ---------------------------------------------------------------- the file manager

namespace {

// A program run, its output thrown away, waited for; its exit status (-1: not started; 128 + the signal that ended it).
int run_quiet(const std::vector<std::string>& argv) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.out = Stdio::kNull;
    return process_run(spec, nullptr, 0);
}

#if !defined(__APPLE__)  // (a Mac's Finder is told the path itself)
std::string file_uri(const std::string& path) {
    std::string out = "file://";
    for (const unsigned char c : path) {
        if (std::isalnum(c) || std::strchr("/-_.~", c)) out += static_cast<char>(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            out += b;
        }
    }
    return out;
}
#endif

}  // namespace

// The file chosen in the system's file manager: macOS's Finder (open -R);
// elsewhere the file manager's own D-Bus call that shows a file in its
// folder (FileManager1.ShowItems), else its folder opened (xdg-open).
void App::reveal_in_file_manager(const std::string& path) {
    if (path.empty()) return notify("No file to show", 1);
    if (is_remote(path)) return notify("That is on another machine: the file manager here cannot show it", 1);
    const std::string full = full_path(path);
    if (const char* e = std::getenv("BLIT_NO_OPEN"); e && *e && std::strcmp(e, "0") != 0) {  // (the tests: said, not shown, so Finder never opens)
        std::fprintf(stderr, "reveal: %s\n", full.c_str());
        return;
    }
#if defined(__APPLE__)
    std::thread([full] { run_quiet({"open", "-R", full}); }).detach();
#else
    std::thread([full] {
        const std::string uri = "['" + file_uri(full) + "']";
        if (run_quiet({"gdbus", "call", "--session", "--dest", "org.freedesktop.FileManager1", "--object-path", "/org/freedesktop/FileManager1", "--method",
                       "org.freedesktop.FileManager1.ShowItems", uri, ""}) == 0)
            return;
        run_quiet({"xdg-open", fs_kind(full) == 2 ? full : parent_of(full)});
    }).detach();
#endif
}

// ---------------------------------------------------------------- asking, and files changed on disk

namespace {

// When a file was last written (0: it is not there).
i64 disk_stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

}  // namespace

// Whether saying yes loses something that cannot be had back (a change
// thrown away, a branch, a stash, a file written over, a program ended) or
// lets a folder's own code run: by the word on its button. Then Return is
// Cancel's, not yes's: Enter pressed by habit never does it.
bool App::confirm_destructive(std::string_view yes) {
    for (const std::string_view w : {"Discard", "Delete", "Drop", "Remove", "Write over", "Overwrite", "Reset", "Force", "Trust", "Quit", "Close", "Stop", "Undo",
                                     "Throw", "Clear", "Run again", "Cancel it", "Rebase", "Amend"})
        if (yes.starts_with(w)) return true;
    return false;
}

// (enter_yes false: Return is `no`'s whatever the word, as for trusting a folder.)
bool App::confirm(const std::string& what, const char* yes, const char* no, bool enter_yes) {
    const bool careful = !enter_yes || confirm_destructive(yes);
    const SDL_MessageBoxButtonData buttons[] = {
        {careful ? 0u : SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, yes},
        {careful ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, no},
    };
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.window = win_;
    box.title = "blit";
    box.message = what.c_str();
    box.numbuttons = 2;
    box.buttons = buttons;
    int hit = 0;
#if BLIT_DEV
    if (!win_) return asked_ = what, asked_default_ = careful ? no : yes, true;  // scripted runs have nobody to ask (the tests read what was asked, and what Return would do)
#endif
    SDL_ShowMessageBox(&box, &hit);
    return hit == 1;
}


// Files that changed on disk under an open tab (git checked out another
// branch, pulled, merged; or another program wrote them) are read again,
// unless the tab has changes of its own that reading would lose.
void App::reload_changed() {
    for (const std::unique_ptr<Pane>& p : panes_) {
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (d->ed.path.empty() || d->read_only) continue;
            if (is_remote(d->ed.path)) {  // (another machine's: looked at on a thread, read again there if it changed)
                remote().load(*d, true);
                continue;
            }
            const i64 stamp = disk_stamp_of(d->ed.path);
            if (!stamp && d->disk_stamp && !d->gone) {  // (moved or deleted by another program: the tab says so, and what was said of the file goes)
                d->gone = true;
                d->disk_stamp = 0;
                hdl().file_gone(d->ed.path);
                const size_t slash = d->ed.path.rfind('/');
                notify(d->ed.path.substr(slash + 1) + " is no longer on disk: its tab keeps the text, and saving writes it back", 1);
                continue;
            }
            if (!stamp || stamp == d->disk_stamp) continue;
            d->disk_stamp = stamp;
            d->gone = false;
            if (d->ed.modified()) {  // (left alone, but not without a word: saving it asks first)
                disk_changed_under(*d);
                continue;
            }
            reread(*p, *d, nullptr);
            project_files_check(d->ed.path);  // (a task file, the run configurations, a build file: read again, as saving them here would)
        }
    }
    images().recheck();  // (and pictures, for their tabs and the Markdown preview)
    pdfs().recheck();      // (and PDFs)
    wave_recheck();     // (and dumps: a rerun, or a simulation still writing one)
    watch_files();      // (one replaced by another program's save: the new file watched)
    pick_theme();
    dirty_ = true;
}

void App::reread_written(const std::string& path, const std::string& text) {
    Pane* where = nullptr;
    size_t have = 0;
    if (!find_open(full_path(path), &where, &have) || !where || have >= where->docs.size()) return;
    Doc& d = *where->docs[have];
    if (d.ed.modified()) return;
    reread(*where, d, &text);
    d.disk_stamp = disk_stamp_of(d.ed.path);
}

namespace {

// The lines of `now` that differ from the editor's text put in their place,
// as one step that undo takes back, the text then marked saved: its undo
// history, marks, folds and carets kept, and the cursor on the same text
// (Vim's 'undoreload'). False, with nothing done, where the lines cannot be
// lined up to make `now` exactly (a last line that lost its line break).
bool reread_lines(Editor& ed, std::string_view now) {
    const std::string was = ed.buf.text(0, ed.buf.size());
    const std::vector<GitHunk> hunks = diff_lines(line_hashes(was), line_hashes(now));
    auto starts = [](std::string_view t) {
        std::vector<u64> s{0};
        for (size_t i = 0; i < t.size(); ++i)
            if (t[i] == '\n') s.push_back(i + 1);
        return s;
    };
    const std::vector<u64> a = starts(was), b = starts(now);
    auto at = [](const std::vector<u64>& s, u64 size, i64 l) { return l >= 0 && static_cast<size_t>(l) < s.size() ? s[static_cast<size_t>(l)] : size; };
    struct Cut {
        u64 a0, a1, b0, b1;
        i64 line_a0, line_b0, line_b1;  // (the lines they start and end on)
    };
    std::vector<Cut> cuts;
    i64 shift = 0;  // (a line of `now`, less this, is that line of the editor's)
    for (const GitHunk& h : hunks) {
        const i64 b0 = h.line, b1 = b0 + h.count, a0 = b0 - shift, a1 = a0 + h.removed;
        cuts.push_back({at(a, was.size(), a0), at(a, was.size(), a1), at(b, now.size(), b0), at(b, now.size(), b1), a0, b0, b1});
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
    }
    std::string made;
    u64 from = 0;
    for (const Cut& c : cuts) {
        if (c.a0 < from || c.a1 < c.a0 || c.b1 < c.b0) return false;
        made.append(was, from, c.a0 - from);
        made.append(now.substr(c.b0, c.b1 - c.b0));
        from = c.a1;
    }
    if (from > was.size()) return false;
    made.append(was, from);
    if (made != now) return false;
    // (The cursor stays by its text: after lines put in before it, or at
    // its line's start. One in lines that changed stays on the same line
    // of them, and column, as a whole read keeps it; on the last line of an
    // empty file, or past a last line break, it stays where the new lines
    // start. Each replace below would leave it at the end of what it put
    // in, as typing does.)
    const u64 cur = ed.cursor();
    i64 cur_line = -1, delta = 0;
    u32 cur_col = 0;
    for (const Cut& c : cuts) {
        if ((cur >= c.a0 && cur < c.a1) || (c.a0 == c.a1 && cur == c.a0 && cur == was.size())) {
            const i64 line = static_cast<i64>(ed.buf.line_of(cur));
            cur_col = ed.col_between(ed.buf.line_start(static_cast<u64>(line)), cur);
            cur_line = c.line_b1 > c.line_b0 ? std::min(c.line_b0 + (line - c.line_a0), c.line_b1 - 1) : c.line_b0;
            break;
        }
        if (c.a1 > cur) break;
        delta += static_cast<i64>(c.b1 - c.b0) - static_cast<i64>(c.a1 - c.a0);
    }
    ed.begin_group();
    for (size_t k = cuts.size(); k-- > 0;) ed.replace(cuts[k].a0, cuts[k].a1, now.substr(cuts[k].b0, cuts[k].b1 - cuts[k].b0));
    ed.end_group();
    ed.mark_saved();
    if (cur_line >= 0) ed.move_to(ed.off_at(std::min(static_cast<u64>(cur_line), ed.buf.line_count() - 1), cur_col), false);
    else ed.move_to(std::min(static_cast<u64>(static_cast<i64>(cur) + delta), ed.buf.size()), false);
    return true;
}

}  // namespace

// Reads a file again (or takes these bytes for it), keeping the cursor's
// line and the view. A plain UTF-8 file of up to 8 MB keeps more: only its
// lines that changed are put in their place, as one step that undo takes
// back (reread_lines), so its undo history, marks, folds and carets
// outlive another program's change (a formatter's, git checkout's, an
// agent's), and the language server and the syntax hear of the lines that
// changed, as they would of typing.
void App::reread(Pane& p, Doc& d, const std::string* bytes) {
    constexpr u64 kInPlaceMost = 8u << 20;
    if (!d.nb && !d.mlx && d.encoding == 0 && !d.binary && !d.loading && d.ed.buf.size() <= kInPlaceMost && (bytes || !is_remote(d.ed.path))) {
        std::string read;
        const std::string* now = bytes;
        if (!now && fs_read(d.ed.path, &read, kInPlaceMost + 1) && read.size() <= kInPlaceMost) now = &read;
        if (now && now->size() <= kInPlaceMost && encoding_guess(std::string_view(*now).substr(0, 64u << 10), now->size() <= (64u << 10)) == Encoding::kUtf8 &&
            reread_lines(d.ed, *now)) {
            git_->forget(d.id);
            d.disk_moved = false;  // (what is on disk is what it has now)
            d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = d.widest_rev = d.indent_rev = ~0ull;
            d.blame.reset();
            ++d.blame_gen;
            p.cache_rev = ~0ull;
            dirty_ = true;
            return;
        }
    }
    Pane* const focused = pane_;
    Doc* const front = p.doc;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const u32 col = d.ed.col_between(d.ed.buf.line_start(line), d.ed.cursor());
    pane_ = &p;
    p.doc = &d;
    if (lsp_doc_ == &d) {
        stop_lsp(true);
        lsp_pending_ = true;
    }
    stop_syntax();
    git_->forget(d.id);
    remote().forget(d.id);
    d.measurer = {};
    d.disk_moved = false;  // (what is on disk is what it has now)
    std::string err;
    bool read = true;
    if (bytes) d.ed.open_bytes(d.ed.path, *bytes);
    else read = d.ed.open(d.ed.path.c_str(), &err);
    if (read && !bytes && !d.nb && !d.mlx) d.encoding = 0, encodings().detect(d);  // (its encoding, as its bytes are now)
    if (read && d.nb && !NotebookFeature::script(d)) notebooks().load(d);  // (a notebook: the script of its cells again)
    if (read && d.mlx) matlab().mlx_load(d);  // (a live script: its script again)
    if (read) {
        const u64 last = d.ed.buf.line_count() - 1;
        d.ed.move_to(d.ed.off_at(std::min(line, last), col), false);
    }
    start_syntax(static_cast<u64>(std::max(0.0, &d == front ? p.target_y : d.scroll_y)) / static_cast<u64>(text_ch()));
    d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = d.widest_rev = d.indent_rev = ~0ull;
    d.blame.reset();
    ++d.blame_gen;
    p.cache_rev = ~0ull;
    p.doc = front;
    pane_ = focused;
    dirty_ = true;
}

// blit --diff A B and blit --merge LOCAL REMOTE BASE MERGED (and git
// difftool -d's two folders): the tab made, whose closing ends the wait
// (0: none made).
u64 App::compare_open(const std::string& how, const std::vector<std::string>& files) {
    auto local_dir = [](const std::string& p) { return !is_remote(p) && fs_kind(p) == 2; };
    if (how == "diff" && (files.size() == 2 || files.size() == 3)) {
        if (local_dir(files[0]) && local_dir(files[1])) return folder_cmp().compare(files[0], files[1]);
        // (git difftool's temporary files: the file's own name for both sides, where git gives it: blit --diff "$LOCAL" "$REMOTE" "$MERGED")
        const std::string name = files.size() == 3 ? std::string(path_base(files[2])) : std::string();
        return hexdiffs().files(files[0], files[1], name.empty() ? std::string() : name + " (A)", name.empty() ? std::string() : name + " (B)");
    }
    if (how == "merge" && files.size() == 4) return git().merge_files(files[0], files[1], files[2], files[3]);
    notify("blit --diff takes two files or folders; blit --merge takes LOCAL REMOTE BASE MERGED", 1);
    return 0;
}

}  // namespace blit
