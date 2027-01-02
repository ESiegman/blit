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

#include <algorithm>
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
#include "appcommands.hpp"
#include "applsp.hpp"
#include "appdesktop.hpp"
#include "appdoctor.hpp"
#include "apprecovery.hpp"
#include "appimage.hpp"
#include "appremote.hpp"
#include "apphistory.hpp"
#include "appcompare.hpp"
#include "appencoding.hpp"
#include "appscriptdocs.hpp"
#include "appgit.hpp"
#include "apphdl.hpp"
#include "apphexdiff.hpp"
#include "appmatlab.hpp"
#include "appmatlabcheck.hpp"
#include "apppdf.hpp"
#include "appnotebook.hpp"
#include "engine.hpp"
#include "encoding.hpp"
#include "hexrows.hpp"
#include "fsio.hpp"
#include "safewrite.hpp"
#include "gpu_pick.hpp"
#include "git.hpp"
#include "strutil.hpp"
#include "paths.hpp"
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
#include "threadstart.hpp"
#include "toolchains.hpp"
#include "treehost.hpp"
#include "uri.hpp"
#include "watch.hpp"
#include "textbox.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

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
        for (const char* n : names) found = found || comm == std::string_view(n).substr(0, 15);  // (Linux keeps a name's first 15 characters)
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
    if (const std::string clashes = desktop().key_clashes(); !clashes.empty()) {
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
    {
        // (gpu_pick.hpp's order: BLIT_GPU_PREFER, window.gpu, then DRI_PRIME
        // or MESA_VK_DEVICE_SELECT, then a GPU of its own.)
        const char* env = std::getenv("BLIT_GPU_PREFER");
        const gpupick::Prefer e = gpupick::parse(env), c = gpupick::parse(cfg_.window_gpu.c_str());
        auto set = [](const char* name) {
            const char* v = std::getenv(name);
            return v && *v;
        };
        std::string why = e == gpupick::Prefer::discrete     ? "the GPU of its own (BLIT_GPU_PREFER = discrete)"
                          : e == gpupick::Prefer::integrated ? "the GPU built in (BLIT_GPU_PREFER = integrated)"
                          : c == gpupick::Prefer::discrete   ? "the GPU of its own (window.gpu = \"discrete\")"
                          : c == gpupick::Prefer::integrated ? "the GPU built in, which uses less power (window.gpu = \"integrated\")"
                          : set("DRI_PRIME") || set("MESA_VK_DEVICE_SELECT")
                              ? "as DRI_PRIME or MESA_VK_DEVICE_SELECT chooses"
                              : "the GPU of its own, or the one built in on a machine with a battery (window.gpu = \"auto\")";
        std::printf("            on a machine with two GPUs: %s\n", why.c_str());
    }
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
        const std::string m = first_output_line({"fc-match", family});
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
    const std::string way = sudo_way();
    std::printf("as root     %s\n", way != "sudo" ? (way + " (Save with sudo)").c_str() : !Lsp::find_program("sudo").empty() ? "sudo, its password asked in blit (Save with sudo)" : "neither pkexec nor sudo");
    std::printf("dialogs     %s; files.native_dialogs %s\n", running({"xdg-desktop-portal"}) ? "xdg-desktop-portal running" : "no xdg-desktop-portal running (zenity, if installed)",
                cfg_.native_dialogs ? "on" : "off");
#endif
    std::printf("screen reader  none: SDL3 has no accessibility API, and blit draws its own text, so Orca and VoiceOver do not see it\n");
    // The toolchains on PATH, their versions and those that disagree, and
    // what PATH's and the library paths' folders hide (toolchains.hpp).
    std::string root;
    if (const std::string* r = panel_root()) root = *r;
    else if (char cwd[4096]; ::getcwd(cwd, sizeof cwd)) root = cwd;
    std::fputs(toolchain_text(doctor_report(root), 12).c_str(), stdout);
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
        const u32 tab = panel_tab();
        const std::string name = panel_tab_name(tab);
        f.kind = A11yFocus::kListItem;
        const std::string row = tab == 0 ? panel_selected() : std::string();
        f.name = (name.empty() ? std::string("Side panel") : name) + (row.empty() ? "" : ": " + row.substr(row.rfind('/') + 1));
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
// (Another machine's, found by a save of blit's own, may have gone.)
void App::disk_changed_under(Doc& d) {
    const std::string name = base_name(file_of(d));
    d.disk_moved = true;
    if (std::string host, there; d.gone && split_remote(d.ed.path, &host, &there))
        return notify(name + " is no longer on " + hop_label(host) + ": its changes here are kept, and saving asks first", 1);
    notify(name + " changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two)", 1);
}

// Saving a file that changed on disk under it: asked in the box (its footer
// says why), with what is on disk compared on the way if wanted. (wait: a
// box that is open is not taken; the question waits for it to close, as
// the second file of Save all waits for the first's answer.) Closing its
// tab, or quitting, that saved it goes on once it is saved over it, and is
// called off by anything else (Compare with disk, Revert to disk, Esc, or
// another box). One no longer on its machine is asked about the same way:
// there is nothing to compare, and it is not made again unasked. One made
// read-only there: save_ask_read_only, once the box is free.
void App::save_ask(u64 doc, bool wait, bool sudo) {
    const Doc* d = find_doc(doc);
    if (!d) return;
    if (wait && find_is_open()) {
        if (std::ranges::find(save_waiting_, doc) == save_waiting_.end()) save_waiting_.push_back(doc);
        return;
    }
    if (remote().read_only_there(doc)) {
        remote().read_only_asked(doc);
        return save_ask_read_only(doc);
    }
    const std::string name = base_name(file_of(*d));
    auto off = [this, doc] {
        if (close_after_ask_ == doc) close_after_ask_ = 0;
        quit_after_ask_ = false;
    };
    std::string host, there;
    const bool gone = d->gone && split_remote(d->ed.path, &host, &there);
    const std::vector<std::string> ways = gone ? std::vector<std::string>{"Make it again there", "Leave it unsaved"} : std::vector<std::string>{"Save over it", "Compare with disk", "Revert to disk"};
    find_preview_item("Save " + name, ways, 0, nullptr, [this, doc, off, sudo, gone](int i) {
        Pane* where = nullptr;
        size_t at = 0;
        Doc* const now = find_doc(doc, &where, &at);
        if (!now || i != 0) off();
        if (!now || i < 0 || (gone && i > 0)) return;
        focus_pane(where);
        tab_show(at);
        if (i == 1) return disk_compare();
        if (i == 2) return disk_revert();
        now->save_over = true;
        if (sudo) return desktop().save_sudo();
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
    find_ask_footer(name + (gone ? " is no longer on " + hop_label(host) : std::string(" changed on disk since it was read here")));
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
        if (!saved) {
            quit_after_ask_ = false;
        } else if (quit_after_ask_ && !save_asks_waiting()) {  // (another machine's, found as a quit waited for it)
            quit_after_ask_ = false;
            request_quit();
        }
    }, off);
    find_ask_footer(name + " is read-only");
}

// Whether a file is still waiting to be asked about.
bool App::save_asks_waiting() {
    return std::ranges::any_of(save_waiting_, [this](u64 doc) {
        const Doc* d = find_doc(doc);
        return d && (d->disk_moved || remote().read_only_there(doc)) && d->ed.modified();
    });
}

// The box is free: the next file waiting to be asked about (one closed,
// saved or no longer changed since is passed over; a quit waiting for the
// answers goes on when there is none left to ask about).
void App::save_ask_next() {
    while (!save_waiting_.empty() && !find_is_open()) {
        const u64 doc = save_waiting_.front();
        save_waiting_.erase(save_waiting_.begin());
        if (const Doc* d = find_doc(doc); d && (d->disk_moved || remote().read_only_there(doc)) && d->ed.modified()) save_ask(doc);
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
    if (!has_file(d) || !d.given.empty() || d.read_only || d.loading || (d.drawn_over() && !d.hex)) return notify("The tab in front is not a saved file: nothing on disk to compare it with");
    if (is_remote(d.ed.path)) return remote().compare(d);  // (shown when it has been read: disk_compare_show)
    std::string disk;
    if (const std::string& path = file_of(d); !fs_read(path, &disk, 1ull << 30)) return notify("Cannot read " + base_name(path));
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
    const std::string was = src->hex ? hex_rows(disk) : src->mlx ? MatlabFeature::code_of(disk, src->ed.path) : encoding_text(disk, static_cast<Encoding>(src->encoding));  // (as this tab shows it; a live script, an app: its text)
    diff_text(was, src->nb && !NotebookFeature::script(*src) ? notebooks().json_of(*src) : src->ed.buf.text(0, src->ed.buf.size()), &text, &off, &style, &first);  // (a notebook: as it would be saved)
    std::string host, there;
    const std::string title = (src->hex ? "Hex: " : "") + base_name(file_of(*src)) + (split_remote(src->ed.path, &host, &there) ? " (against disk, " + host + ")" : " (against disk)");  // (another machine's names it)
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
    view_tab_fill(*tab, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first), 0);
    tab_show(at);
    pane_ = keep;
    pick_theme();
    dirty_ = true;
}

bool App::save_would_ask(const Doc& d) const {
    if (d.disk_moved) return true;
    if (!find_is_open()) return false;
    const std::string full = d.ed.path.empty() || is_remote(d.ed.path) ? std::string() : full_path(d.ed.path);
    return !full.empty() && file_read_only(full) && read_only_writable(full);
}

namespace {
bool reread_lines(Editor& ed, std::string_view now);
constexpr u64 kRevertMost = 256u << 20;  // (a larger file is read again whole, with no undo)
}  // namespace

// "Revert to disk": the file in front as it is on disk now, whatever was
// changed here since it was read. One step, which undo takes back; a
// notebook, a live script, an app and a very large file are read again from
// the start, with nothing to undo, so that is asked first (Vim's :e! has
// said it already). Another machine's file is read on a thread.
void App::disk_revert(bool vim) {
    Doc& d = *pane_->doc;
    if (!d.given.empty()) return void(script_docs().refresh(d.id, true));  // (a script's document: as the script has it)
    auto say = [&](const std::string& text) {
        if (vim) vim_->say(text);
        else notify(text, 1);
    };
    if (!has_file(d) || d.read_only || d.loading || (d.drawn_over() && !d.hex)) return say(vim ? "E32: No file name" : "The tab in front is not a saved file: nothing on disk to go back to");
    const std::string path = file_of(d), name = std::string(base_name(path));
    if (remote().saving(d.id)) return say(name + " is being saved: not reverted");
    if (d.hex) {
        const i64 stamp = fs_stamp(path);
        if (!stamp) return say("No file " + path);
        const bool changed = d.ed.modified();
        hex_reread(d);
        if (d.ed.modified()) return;  // (it could not be read: said)
        d.disk_stamp = stamp, d.gone = false;
        if (!vim) notify(name + " is as it is on disk" + (changed ? " (undo brings back what it had here)" : ""));
        return;
    }
    std::string disk, why;
    i64 stamp = 0;
    if (!is_remote(path)) {
        if (SDL_PathInfo info; !SDL_GetPathInfo(path.c_str(), &info) || info.type != SDL_PATHTYPE_FILE) return say("No file " + path);
        stamp = file_stamp(path);
        if (!fs_read(path, &disk, 1ull << 30)) return say("Cannot read " + path);
    }
    if (const bool whole = d.nb || d.mlx || d.app || d.binary || disk.size() > kRevertMost || d.ed.buf.size() > kRevertMost;
        whole && !vim && d.ed.modified() && !confirm("Revert " + name + " to what is on disk?\n\nWhat was changed here since it was saved is lost: undo does not bring it back.", "Revert", "Cancel", false))
        return;
    if (is_remote(path)) return remote().revert(d);  // (disk_reverted, when it has been read)
    disk_reverted(d.id, disk, stamp);
}

void App::disk_reverted(u64 doc, std::string_view disk, i64 stamp) {
    Pane* where = nullptr;
    Doc* const d = find_doc(doc, &where);
    if (!d || !where) return;
    const bool changed = d->ed.modified();
    const bool whole = d->nb || d->mlx || d->app || d->binary || disk.size() > kRevertMost || d->ed.buf.size() > kRevertMost || d->ed.shows_file();
    if (whole) {
        const std::string bytes(disk);
        reread(*where, *d, &bytes);
    } else {
        // (In the encoding its bytes have now, as opening it would find.)
        Encoding e = encoding_of(disk);
        std::string text;
        if (e == Encoding::kUtf8 || !encoding_decode(disk, e, &text)) e = Encoding::kUtf8, text = disk;
        d->hist_disk = false;  // (as reread: another program's text may be)
        if (!reread_lines(d->ed, text)) {  // (lines that cannot be lined up: all of it)
            const u64 line = d->ed.buf.line_of(d->ed.cursor());
            const u32 col = d->ed.col_between(d->ed.buf.line_start(line), d->ed.cursor());
            d->ed.begin_group();
            d->ed.replace(0, d->ed.buf.size(), text);
            d->ed.end_group();
            d->ed.mark_saved();
            d->ed.move_to(d->ed.off_at(std::min(line, d->ed.buf.line_count() - 1), col), false);
        }
        d->encoding = static_cast<u8>(e);
        reread_took(*where, *d);
    }
    d->disk_stamp = stamp;
    d->gone = false;
    if (!is_remote(d->ed.path)) project_files_check(d->ed.path);  // (as when another program's change is read)
    if (changed) notify(std::string(base_name(d->ed.path)) + " is as it is on disk" + (whole ? "" : " (undo brings back what it had here)"));
    else notify(std::string(base_name(d->ed.path)) + " is as it is on disk");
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

}  // namespace

// The file chosen in the system's file manager: macOS's Finder (open -R);
// elsewhere the file manager's own D-Bus call that shows a file in its
// folder (FileManager1.ShowItems), else its folder opened (xdg-open).
void App::reveal_in_file_manager(const std::string& path) {
    if (path.empty()) return notify("No file to show", 1);
    if (is_remote(path)) return notify("That is on another machine: the file manager here cannot show it", 1);
    const std::string full = full_path(path);
    if (const char* e = std::getenv("BLIT_NO_OPEN"); !win_ || (e && *e && std::strcmp(e, "0") != 0)) {  // (no window, or the tests: said, not shown, so Finder never opens)
        std::fprintf(stderr, "reveal: %s\n", full.c_str());
        return;
    }
#if defined(__APPLE__)
    thread_start([full] { run_quiet({"open", "-R", full}); }).detach();
#else
    thread_start([full] {
        const std::string uri = "['" + file_uri(full) + "']";
        if (run_quiet({"gdbus", "call", "--session", "--dest", "org.freedesktop.FileManager1", "--object-path", "/org/freedesktop/FileManager1", "--method",
                       "org.freedesktop.FileManager1.ShowItems", uri, ""}) == 0)
            return;
        run_quiet({"xdg-open", fs_kind(full) == 2 ? full : parent_of(full)});
    }).detach();
#endif
}

namespace {

// Whether opening a file runs it: a program (its rights and its first bytes
// say so), or a kind of file that starts one or installs one.
bool opens_as_program(const std::string& path) {
    const std::string name = str_lower(base_name(path));
    for (const std::string_view end : {".app", ".appimage", ".bat", ".cmd", ".com", ".command", ".deb", ".desktop", ".dmg", ".exe", ".flatpakref", ".jar", ".jnlp", ".lnk", ".mpkg", ".msi", ".pkg",
                                       ".ps1", ".rpm", ".run", ".scpt", ".scr", ".terminal", ".tool", ".vbs", ".webloc", ".workflow"})
        if (name.ends_with(end)) return true;
    if (!is_program(path)) return false;
    std::string head;
    if (!fs_read(path, &head, 4)) return false;
    return head.starts_with("#!") || head.starts_with("MZ") || head == "\x7f" "ELF" || head == "\xCA\xFE\xBA\xBE" || head == "\xCF\xFA\xED\xFE" || head == "\xCE\xFA\xED\xFE";
}

}  // namespace

// "Open with the system's app": a document, a video or a picture that blit
// has no view for, in the program the desktop opens its kind with (macOS's
// open, elsewhere xdg-open), as it is on disk.
void App::open_with_system(const std::string& path) {
    if (path.empty()) return notify("The tab in front has no file to open with the system's app", 1);
    if (tree_address(path)) return notify("That file is inside an image or a commit: save a copy on this machine first, and open that with the system's app", 1);
    if (is_remote(path)) return notify("That is on another machine: save a copy on this machine first, and open that with the system's app", 1);
    const std::string full = full_path(path), name(base_name(full));
    if (!fs_kind(full)) return notify("No file " + full, 1);
    if (opens_as_program(full) && !confirm("Open " + name + " with the system's app?\n\nIt is a program, or a file that starts one: opening it may run it.", "Open it", "Cancel", false)) return;
    if (const char* e = std::getenv("BLIT_NO_OPEN"); !win_ || (e && *e && std::strcmp(e, "0") != 0)) {  // (as reveal_in_file_manager: no program is started)
        std::fprintf(stderr, "opens with the system's app: %s\n", full.c_str());
        return;
    }
    // (A session of its own: some openers stay as long as the program they started, which outlives blit.)
    thread_start([full, name, main = main_.handle(), this] {
        ProcessSpec spec;
#if defined(__APPLE__)
        spec.argv = {"open", full};
#else
        spec.argv = {"xdg-open", full};
#endif
        spec.out = Stdio::kNull, spec.session = true;
        const int status = process_run(spec, nullptr, 0);
        if (status == 0) return;
        main.post([this, name, status, opener = spec.argv[0]] {
            notify(status == kProcessFailed ? name + " was not opened: " + opener + " could not be started" : "The system has no app that opens " + name + " (\"Reveal in the file manager\" shows it there)", 1);
        });
    }).detach();
}

// ---------------------------------------------------------------- asking, and files changed on disk

// Whether saying yes loses something that cannot be had back (a change
// thrown away, a branch, a stash, a file written over, a program ended) or
// lets a folder's own code run: by the word on its button. Then Return is
// Cancel's, not yes's: Enter pressed by habit never does it.
bool App::confirm_destructive(std::string_view yes) {
    for (const std::string_view w : {"Discard", "Delete", "Drop", "Remove", "Write over", "Overwrite", "Reset", "Force", "Trust", "Quit", "Close", "Stop", "Undo",
                                     "Throw", "Clear", "Run again", "Cancel it", "Rebase", "Amend", "End", "Kill"})
        if (yes.starts_with(w)) return true;
    return false;
}

// (enter_yes false: Return is `no`'s whatever the word, as for trusting a folder.)
bool App::confirm(const std::string& what, const char* yes, const char* no, bool enter_yes) {
    const bool careful = !enter_yes || confirm_destructive(yes);
    command_is_careful();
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
    if (!win_) return asked_ = what, asked_default_ = careful ? no : yes, !answer_no_;  // scripted runs have nobody to ask (the tests read what was asked, and what Return would do)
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
            const i64 stamp = file_stamp(d->ed.path);
            if (!stamp && d->disk_stamp && !d->gone) {  // (moved or deleted by another program: the tab says so, and what was said of the file goes)
                d->gone = true;
                d->disk_stamp = 0;
                hdl().file_gone(d->ed.path);
                matlab_checks().gone(d->ed.path);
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
    d.disk_stamp = file_stamp(d.ed.path);
}

namespace {

// The lines of `now` that differ from the editor's text put in their place,
// as one step that undo takes back, the text then marked saved: its undo
// history, marks, folds and carets kept, and the cursor on the same text
// (Vim's 'undoreload'). False, with nothing done, where the lines cannot be
// lined up to make `now` exactly (a last line that lost its line break), or
// are not where the editor has them.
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
    // (A large file written over where it is, between its opening and its
    // first edit here (Editor::kOwnMost): its lines are not where the
    // editor has them.)
    if (a.size() != ed.buf.line_count()) return false;
    for (size_t l = 0; l < a.size(); ++l)
        if (ed.buf.line_start(l) != a[l]) return false;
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
void App::reread(Pane& p, Doc& d, const std::string* bytes, bool raw) {
    constexpr u64 kInPlaceMost = 8u << 20;
    d.hist_disk = false;  // (another program's text: kept in the local history before a save here takes its place)
    if (!d.nb && !d.mlx && d.encoding == 0 && !d.binary && !d.loading && d.ed.buf.size() <= kInPlaceMost && (bytes || !is_remote(d.ed.path))) {
        std::string read;
        const std::string* now = bytes;
        if (!now && fs_read(d.ed.path, &read, kInPlaceMost + 1) && read.size() <= kInPlaceMost) now = &read;
        if (now && now->size() <= kInPlaceMost && encoding_guess(std::string_view(*now).substr(0, 64u << 10), now->size() <= (64u << 10)) == Encoding::kUtf8 &&
            reread_lines(d.ed, *now)) {
            return reread_took(p, d);
        }
    }
    Pane* const focused = pane_;
    Doc* const front = p.doc;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const u32 col = d.ed.col_between(d.ed.buf.line_start(line), d.ed.cursor());
    pane_ = &p;
    p.doc = &d;
    if (lsp().followed() == &d) {
        lsp().stop_lsp(true);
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
    if (read && (!bytes || raw) && !d.nb && !d.mlx) d.encoding = 0, encodings().detect(d);  // (its encoding, as its bytes are now)
    if (read && d.nb && !NotebookFeature::script(d)) notebooks().load(d);  // (a notebook: the script of its cells again)
    if (read && d.mlx) matlab().mlx_load(d);  // (a live script: its text again)
    if (read) text_note(d);  // (large or not, as it is now)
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

void App::reread_took(Pane& p, Doc& d) {
    d.ed.crlf_from_text();  // (another program may have made its line ends the other kind)
    const bool large = d.large;
    text_note(d);  // (large or not, as it is now)
    if (d.large != large && !d.large_allowed) {  // (its language server let go of, or asked for)
        if (lsp().followed() == &d) lsp().stop_lsp(true);
        lsp_pending_ = true;
    }
    git_->forget(d.id);
    d.disk_moved = false;  // (what is on disk is what it has now)
    d.hunks_asked = d.hunks_rev = d.blame_asked = d.blame_rev = d.widest_rev = d.indent_rev = ~0ull;
    d.blame.reset();
    ++d.blame_gen;
    p.cache_rev = ~0ull;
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

void App::open_url(const std::string& url) {
    // (No window, or the tests' BLIT_NO_OPEN: said, not opened in the browser.)
    const char* e = std::getenv("BLIT_NO_OPEN");
    if (win_ && !(e && *e && std::strcmp(e, "0") != 0)) SDL_OpenURL(url.c_str());
    else std::fprintf(stderr, "blit: opens %s\n", url.c_str());
}

// A scheme other than the web's and mail's is asked about first, the whole
// address shown: a link in what others wrote (another machine's output, a
// PDF, a file cat'ed) can hide one that starts an app (smb:, vscode:,
// x-apple.systempreferences:) behind harmless text.
void App::open_link_outside(const std::string& url) {
    std::string scheme = url.substr(0, url.find(':'));
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (scheme == "http" || scheme == "https" || scheme == "mailto") return open_url(url);
    // (In rows of its own, as many as it takes: the box's first line has room for the start of one.)
    constexpr size_t kRow = 60, kRows = 8;
    std::vector<std::string> rows;
    size_t at = 0;
    while (at < url.size() && rows.size() < kRows) {
        size_t end = std::min(at + kRow, url.size());
        while (end < url.size() && end > at + 1 && (static_cast<unsigned char>(url[end]) & 0xC0) == 0x80) --end;
        std::string& row = rows.emplace_back(url.substr(at, end - at));
        for (char& c : row)
            if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
        at = end;
    }
    if (at < url.size()) rows.push_back("\xE2\x80\xA6 and " + std::to_string(url.size() - at) + " bytes more");
    const int heads = static_cast<int>(rows.size());
    rows.insert(rows.end(), {"Open it", "Cancel"});
    std::vector<bool> is_head(rows.size(), false);
    std::fill_n(is_head.begin(), heads, true);
    find_choose_item("Not a web page: open it?", std::move(rows), [this, url, heads](int i) {
        if (i == heads) open_url(url);
    });
    find_headings(std::move(is_head));
}

// ---------------------------------------------------------------- drawing

BLIT_COMMANDS(Desktop, 550) {
    cmds.own("Reveal in the file manager", {}, [this] { reveal_in_file_manager(pane_->doc->file()); });
    cmds.own("Open with the system's app", {}, [this] { open_with_system(pane_->doc->hex ? file_of(*pane_->doc) : pane_->doc->file()); });
    cmds.own("Compare with disk", {}, [this] { disk_compare(); });
    cmds.own("Revert to disk", {}, [this] { disk_revert(); });
    cmds.own("Review the recovered text", {}, [this] { recovery().review(); });
    cmds.own("Accept this recovered change", {}, [this] { recovery().decide_here(true); });
    cmds.own("Discard this recovered change", {}, [this] { recovery().decide_here(false); });
    cmds.own("Accept every recovered change", {}, [this] { recovery().decide(-1, -1, true); });
    cmds.own("Discard every recovered change", {}, [this] { recovery().decide(-1, -1, false); });
    cmds.own("Undo the last recovered change", {}, [this] { recovery().undo(); });
    cmds.own("Bring back discarded text\xE2\x80\xA6", {}, [this] { recovery().bring_back(); });
    cmds.own("Compare two folders\xE2\x80\xA6", {}, [this] { folder_cmp().ask(); });
}

}  // namespace blit
