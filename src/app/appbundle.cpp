// Debug bundles (bundle.hpp says what one is):
//
//   - "Save the debug state as a bundle to share": the steps asked for, the
//     stop read from the debugger (stoprecord.hpp), then on a worker the
//     program, the sources on the stack and the logs cleaned and packed
//     (bundlemake.hpp); what was written opened, to be looked over before it
//     is sent;
//   - "Open a debug bundle": taken out into blit's cache, its page in a tab
//     and its stop in the Debug tab, through blit's own debug adapter
//     (bundledap.hpp): no program, debugger or board needed.
#include "appbundle.hpp"

#include <SDL3/SDL_filesystem.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <functional>

#include "../archive/archive.hpp"
#include "appdebug.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "bundlemake.hpp"
#include "config.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "mainqueue.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"

extern char** environ;

namespace blit {

namespace {

constexpr size_t kLogLines = 2000;
constexpr u64 kBundleMost = 1u << 30;
constexpr auto kKept = std::chrono::hours(24 * 7);  // (what was taken out of one, in the cache)

std::string tail(const std::string& text, size_t lines) {
    size_t at = text.size(), n = 0;
    while (at > 0 && n <= lines)
        if (text[--at] == '\n') ++n;
    return n > lines ? text.substr(at + 1) : text;
}

std::string file_words(std::string_view title) {
    std::string out;
    for (const char c : title) out += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' ? c : '-';
    return out.empty() ? "log" : out.substr(0, 60);
}

// blit's record of the breakpoints and watches, with each breakpoint as a
// person reads it: the file and its line counted from 1.
std::string marks_text(const std::string& kept) {
    std::string marks;
    for (std::string_view rest = kept; !rest.empty();) {
        const size_t nl = rest.find('\n');
        const std::string_view line = rest.substr(0, nl);
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
        std::vector<std::string_view> f;
        for (size_t at = 0;;) {
            const size_t tab = line.find('\t', at);
            f.push_back(line.substr(at, tab == std::string_view::npos ? std::string_view::npos : tab - at));
            if (tab == std::string_view::npos) break;
            at = tab + 1;
        }
        if ((f[0] == "break" || f[0] == "breakoff") && f.size() >= 6) {
            marks += "breakpoint " + std::string(f[5]) + ":" + std::to_string(std::atoll(std::string(f[1]).c_str()) + 1) + (f[0] == "breakoff" ? " (off)" : "");
            if (!f[2].empty()) marks += " if " + std::string(f[2]);
            if (!f[3].empty()) marks += " hits " + std::string(f[3]);
            if (!f[4].empty()) marks += " logs " + std::string(f[4]);
            marks += "\n";
        } else {
            marks += std::string(line) + "\n";
        }
    }
    return marks;
}

struct Taken {
    std::string folder, why;
    Bundle bundle;
    std::shared_ptr<StopRecord> stop;
};

// A bundle taken out into the cache, its files made read-only; those taken
// out long ago removed.
Taken take_out(const std::string& path, std::stop_token stop) {
    Taken t;
    std::string bytes, text;
    if (!fs_read_whole(path, &bytes, &t.why, kBundleMost, stop)) return t;
    const std::string all = cache_dir() + "/bundles";
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(all, ec))
        if (std::filesystem::file_time_type::clock::now() - e.last_write_time(ec) > kKept && !ec) std::filesystem::remove_all(e.path(), ec);
    const std::string to = all + "/" + hex_u64(std::hash<std::string>()(bytes), 16);
    Archive a;
    if (!archive_read(std::move(bytes), "bundle.tar.gz", &a, &t.why)) return t;
    const auto manifest = std::ranges::find(a.entries, std::string(kBundleManifest), &ArchiveEntry::path);
    if (manifest == a.entries.end() || !archive_take(a, *manifest, &text, &t.why) || !bundle_parse(text, &t.bundle)) {
        t.why = "it is not a debug bundle of blit's";
        return t;
    }
    std::filesystem::remove_all(to, ec);  // (one opened again: as it was made)
    u32 n = 0;
    if (!fs_mkdirs(to, &t.why) || !archive_extract(a, "", to, &n, &t.why, {}, stop)) return t;
    for (const auto& e : std::filesystem::recursive_directory_iterator(to, ec))
        if (e.is_regular_file(ec)) ::chmod(e.path().c_str(), 0444);
    if (StopRecord r; fs_read(to + "/" + kBundleStop, &text, 256u << 20) && stop_parse(text, &r)) t.stop = std::make_shared<StopRecord>(std::move(r));
    t.folder = to;
    return t;
}

}  // namespace

struct BundleFeature::Shown {
    int saving = 0, opening = 0;
    u64 doc = 0;
    Bundle bundle;
    std::string folder;
    bool stop = false;
    std::vector<BundlePage::Row> rows;
};

BundleFeature::BundleFeature(DebugFeature& debugging, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
                             SessionAccess& session, WriteAccess& writes)
    : debugging_(debugging), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), session_(session), writes_(writes),
      ui_(std::make_unique<Shown>()) {}
BundleFeature::~BundleFeature() = default;

bool BundleFeature::busy() const { return ui_->saving > 0 || ui_->opening > 0; }
std::string BundleFeature::dump() const {
    std::string out = ui_->doc ? panels_.tab_text(ui_->doc) : std::string();
    std::ranges::replace(out, '\n', '|');
    return out;
}

// ---------------------------------------------------------------- saving one

void BundleFeature::save() {
    if (debugging_.made() && debugging_.dbg().debug_stop_now().bundle && debugging_.stopped()) return status_.notify("This is a debug bundle's stop: its own file is what to share", 1);
    const std::string root = workspace_.build_root();
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    const std::string where = (is_remote(root) || root.empty() ? home_dir().empty() ? std::string("/tmp") : home_dir() : root) + "/blit-debug-" + stamp + kBundleEnd;
    status_.ask("What leads to it, step by step, ; between them (Enter for none)", {}, [this, where](const std::string& steps) {
        status_.ask("Save the debug state as", where, [this, steps](const std::string& typed) -> std::string {
            if (typed.empty()) return {};
            const std::string dest = typed.starts_with("~/") ? home_dir() + typed.substr(1) : full_path(typed);
            if (is_remote(dest)) return "The bundle is written on this machine: name a file here";
            const auto out = std::make_shared<FileWrite>(dest, "the debug bundle saved");
            if (std::string why; !writes_.write_ask(*out, &why)) return why;
            write(out, steps);
            return {};
        });
    });
}

void BundleFeature::write(const std::shared_ptr<FileWrite>& out, const std::string& steps) {
    ++ui_->saving;
    auto s = std::make_shared<BundleSource>();
    s->about.steps = bundle_steps(steps);
    if (!debugging_.made() || !debugging_.stopped()) {
        s->about.not_in.emplace_back("A stop: the program was not paused in the debugger");
        gather(s.get());
        return make(std::move(*s), out);
    }
    Debugger& dbg = debugging_.dbg();
    const Debugger::StopNow now = dbg.debug_stop_now();
    StopRecord start;
    start.reason = now.reason, start.exception = now.exception, start.details = now.details, start.debugger = now.debugger, start.thread = now.thread;
    status_.notify("Reading the stop\xE2\x80\xA6");
    // (Its last answer may come as the session is let go of: gone on with once that is done.)
    stop_record(dbg, std::move(start), [this, s, out](StopRecord r) {
        tasks_.main_queue().post([this, s, out, r = std::move(r)]() mutable {
            for (const StopThread& t : r.threads)
                for (const StopFrame& f : t.frames)
                    if (!f.path.empty() && !SDL_GetPathInfo(f.path.c_str(), nullptr))
                        if (const std::string here = debug_.path_mapped(f.path); !here.empty()) s->here[f.path] = here;
            s->stop = std::move(r);
            gather(s.get());
            make(std::move(*s), out);
        });
    });
}

// What only the main thread can say: the session, the tabs, the settings.
void BundleFeature::gather(BundleSource* s) {
    const std::string root = workspace_.build_root();
    s->root = root;
    if (!root.empty()) s->git_env = git_guard_sh(root);
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    std::strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
    Bundle& b = s->about;
    b.when = when;
    b.versions.emplace_back("blit", workspace_.version());
    utsname os{};
    if (::uname(&os) == 0) b.versions.emplace_back("system", std::string(os.sysname) + " " + os.release + " " + os.machine);
    if (debugging_.made()) {
        Debugger& dbg = debugging_.dbg();
        const Debugger::StopNow at = dbg.debug_stop_now();
        s->program = at.program, b.name = at.name;
        if (!at.debugger.empty()) b.versions.emplace_back("debugger", at.debugger);
        if (const std::string marks = marks_text(dbg.debug_session_text()); !marks.empty()) s->texts.push_back({"breakpoints-and-watches.txt", "the breakpoints and watches", marks});
        if (const std::string regs = dbg.debug_periph_text(); !regs.empty()) s->texts.push_back({"peripherals.txt", "the board's peripheral registers, as read last", regs});
    }
    if (b.name.empty()) b.name = root.empty() ? "a program" : base_name(root);
    if (const BuildTask* board = build_.debug_board_config()) b.versions.emplace_back("board", board->name + (board->board.chip.empty() ? "" : ", " + board->board.chip));
    if (const std::string task = build_.build_chosen(); !task.empty()) b.versions.emplace_back("run", task);

    // The logs: what a board, a task or the debugger said. A shell's tab may
    // have anything in it, and is not one.
    size_t shells = 0;
    std::map<std::string, int> names;
    for (Doc* d : docs_.open_docs()) {
        if (debugging_.console_doc(*d)) s->texts.push_back({"logs/debug-console.txt", "the debug console", tail(d->ed.buf.text(0, d->ed.buf.size()), kLogLines)});
        if (!d->term) continue;
        const bool stream = TermTabs::stream(*d->term) != nullptr;
        if (!stream && build_.task_command(d->id).empty() && !TermTabs::keep(*d->term)) {
            ++shells;
            continue;
        }
        TermLines lines;
        if (!panels_.term_lines(*d, &lines) || str_trim(lines.text).empty()) continue;
        const std::string name = file_words(d->title);
        const int n = names[name]++;
        s->texts.push_back({"logs/" + name + (n ? "-" + std::to_string(n + 1) : std::string()) + ".txt", (stream ? "what the board said: " : "the output of: ") + d->title, tail(lines.text, kLogLines)});
    }
    if (shells) b.not_in.push_back(shells == 1 ? "The shell's tab: it may hold anything" : "The " + std::to_string(shells) + " shells' tabs: they may hold anything");
    if (const std::vector<std::string>* all = session_.messages_kept()) {
        std::string m;
        for (size_t i = all->size() > 200 ? all->size() - 200 : 0; i < all->size(); ++i) m += (*all)[i] + "\n";
        if (!m.empty()) s->texts.push_back({"logs/messages.txt", "blit's messages", m});
    }

    // What must not be in it.
    BundleCleaner& c = s->clean;
    c.home = home_dir();
    c.also = workspace_.config().debug_bundle_leave_out;
    for (const char* name : {"USER", "LOGNAME"})
        if (const char* v = std::getenv(name); v && *v) c.users.emplace_back(v);
    if (const size_t slash = c.home.rfind('/'); slash != std::string::npos) c.users.push_back(c.home.substr(slash + 1));
    std::string host = os.nodename;
    if (!host.empty()) c.machines.push_back(host);
    if (const size_t dot = host.find('.'); dot != std::string::npos) c.machines.push_back(host.substr(0, dot));
    for (const std::string& path : {root, s->program}) {
        std::string there;
        if (split_remote(path, &host, &there)) {
            const size_t at = host.find('@');
            if (at != std::string::npos) c.users.push_back(host.substr(0, at));
            c.machines.push_back(at == std::string::npos ? host : host.substr(at + 1));
        }
    }
    for (const std::string& m : workspace_.config().devices_machines) c.machines.push_back(m);
    for (char** e = environ; e && *e; ++e) {
        const std::string_view one = *e;
        const size_t eq = one.find('=');
        if (eq != std::string_view::npos && one.size() - eq > 6 && secret_name(one.substr(0, eq)) && one[eq + 1] != '/') c.values.emplace(one.substr(eq + 1));
    }
}

void BundleFeature::make(BundleSource s, const std::shared_ptr<FileWrite>& out) {
    tasks_.job([this, s = std::move(s), out](std::stop_token) mutable -> std::function<void()> {
        std::string why;
        std::vector<BundleLook> look;
        const std::string bytes = bundle_make(std::move(s), &why, &look);
        const bool ok = !bytes.empty() && out->put(bytes, &why);
        return [this, ok, why, out, dest = out->path, look = std::move(look)] {
            --ui_->saving;
            status_.unnotify("Reading the stop\xE2\x80\xA6");
            if (!ok) return status_.notify("Cannot write the bundle: " + why, 2);
            writes_.write_kept(std::move(*out));
            status_.notify("Saved the debug state in " + dest + ". Look it over before you share it: " + (look.empty() ? "this is what is in it" : "the page lists what still seems private"), look.empty() ? 0 : 1);
            take(dest, false, look);
        };
    });
}

// ---------------------------------------------------------------- opening one

void BundleFeature::choose() {
    const std::string root = workspace_.build_root();
    status_.ask_file("Debug bundle", (root.empty() ? home_dir() : root) + "/", [this](const std::string& typed) {
        if (!typed.empty()) open(typed);
    });
}

bool BundleFeature::open(const std::string& path) {
    take(path, true);
    return true;
}

// (session: its stop shown in the Debug tab too, not only its page.)
void BundleFeature::take(const std::string& path, bool session, std::vector<BundleLook> look) {
    ++ui_->opening;
    tasks_.job([this, path, session, look = std::move(look)](std::stop_token stop) -> std::function<void()> {
        return [this, path, session, look, t = take_out(path, stop)] {
            --ui_->opening;
            if (t.folder.empty()) return status_.notify("Cannot open " + base_name(path) + ": " + t.why, 2);
            BundlePage page = bundle_page(t.bundle, t.stop.get(), look);
            ui_->bundle = t.bundle, ui_->folder = t.folder, ui_->stop = t.stop != nullptr, ui_->rows = std::move(page.rows);
            panels_.view_open(&ui_->doc, "Debug bundle");
            panels_.view_fill(ui_->doc, std::move(page.text), std::move(page.off), std::move(page.style), 0, 0);
            if (session && t.stop) debugging_.dbg().debug_bundle(t.folder, t.bundle.name);
            status_.redraw();
        };
    });
}

bool BundleFeature::key(const SDL_KeyboardEvent& k) {
    Shown& ui = *ui_;
    if (!ui.doc || docs_.front_id() != ui.doc || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (k.key == SDLK_D && ui.stop) {
        panels_.key_taken();
        debugging_.dbg().debug_bundle(ui.folder, ui.bundle.name);
        return true;
    }
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    const i64 line = panels_.tab_cursor_line(ui.doc);
    if (line < 0 || line >= static_cast<i64>(ui.rows.size())) return false;
    const BundlePage::Row& r = ui.rows[static_cast<size_t>(line)];
    panels_.key_taken();
    if (r.file.empty() || !bundle_path_ok(r.file)) return true;
    const std::string path = ui.folder + "/" + r.file;
    if (r.line) docs_.open_at(path, r.line - 1, 0);
    else docs_.open_file(path, true);
    return true;
}

}  // namespace blit
