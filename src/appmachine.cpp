// The Machine tab (docs/research/blit/native-general.md 8; milestone 24's
// part: CPU, memory and processes, the GPU section being milestone 20's):
// "Show the machine" opens a tab of this machine, or of a host blit is
// connected to (asked which when there is one), looked at once a second
// while the tab is on show and the window is (the rule for live views:
// nothing is asked while it is not): its CPU in all and each core, the
// load, memory, swap, the free space where the project is, the last ten
// minutes of CPU and memory as a strip, and the processes using most CPU
// and most memory. Here through the system's own calls (sample.hpp), on a
// host through its agent (kSample).
//
// K on a process's line ends it (SIGTERM), 9K kills it (SIGKILL), each
// asked first with the process named.
#include <SDL3/SDL.h>
#include <signal.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include "app.hpp"
#include "datafile.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "sample.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr size_t kHistory = 600;  // (ten minutes of looks, a second apart)
constexpr u32 kMost = 12;         // (processes of each kind)

std::string bytes_text(u64 n) {
    char b[32];
    if (n >= (1ull << 30)) std::snprintf(b, sizeof b, "%.1f GB", static_cast<double>(n) / (1ull << 30));
    else if (n >= (1ull << 20)) std::snprintf(b, sizeof b, "%.0f MB", static_cast<double>(n) / (1ull << 20));
    else std::snprintf(b, sizeof b, "%.0f KB", static_cast<double>(n) / 1024);
    return b;
}

// A bar of `cells` cells, `pct` of it full (eighths at its end).
std::string bar(double pct, u32 cells) {
    static const char* const part[] = {"", "\xE2\x96\x8F", "\xE2\x96\x8E", "\xE2\x96\x8D", "\xE2\x96\x8C", "\xE2\x96\x8B", "\xE2\x96\x8A", "\xE2\x96\x89"};
    const double f = std::clamp(pct, 0.0, 100.0) / 100.0 * cells;
    const u32 whole = static_cast<u32>(f);
    const u32 eighths = static_cast<u32>((f - whole) * 8);
    std::string out;
    for (u32 i = 0; i < whole; ++i) out += "\xE2\x96\x88";
    u32 used = whole;
    if (whole < cells && eighths) out += part[eighths], ++used;
    for (; used < cells; ++used) out += "\xC2\xB7";
    return out;
}

// A strip of values (0 to 100) as block heights, the newest at its end, `cells` wide.
std::string strip(const std::deque<float>& v, u32 cells) {
    static const char* const h[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
    std::string out;
    if (v.empty()) return out;
    // (each cell the most of its share of the looks)
    const size_t n = v.size();
    const size_t per = std::max<size_t>(1, (n + cells - 1) / cells);
    for (size_t at = 0; at < n; at += per) {
        float m = 0;
        for (size_t k = at; k < std::min(n, at + per); ++k) m = std::max(m, v[k]);
        out += h[std::clamp(static_cast<int>(m / 100.0f * 7.999f), 0, 7)];
    }
    return out;
}

std::string pct_text(double p) {
    char b[16];
    std::snprintf(b, sizeof b, "%3.0f%%", p);
    return b;
}

}  // namespace

struct MachineTab {
    std::string host, title, root;  // (root: the project's folder, for its free space: here only)
    MachineSample last;
    bool have = false;
    std::string why;
    std::deque<float> cpu_hist, mem_hist;
    u64 looks = 0;
    struct Row {
        i32 pid = 0;
        std::string command;
    };
    std::vector<Row> lines;
    u32 count = 0;  // (a count typed before K: 9 is SIGKILL)
    std::atomic<bool> on_show{false};
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
    std::thread th;
    ~MachineTab() {
        {
            std::lock_guard lock(mu);
            stop = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
};

struct App::MachineUi {
    struct Came {
        u64 doc = 0;
        MachineSample s;
        std::string why;
        bool killed = false;  // (a K's answer)
    };
    std::mutex mu;
    std::vector<Came> came;
    std::unordered_map<std::string, u64> tabs;
    std::set<u64> first;  // (tabs whose first look has not come)
    void post(Came c) {
        std::lock_guard lock(mu);
        came.push_back(std::move(c));
        post_wake(Wake::kWorkbench);
    }
};

// "Show the machine": this one, or a host blit is connected to (asked, when there is one).
void App::machine_choose() {
    std::vector<std::string> hosts;
    auto add = [&](const std::string& path) {
        std::string h, there;
        if (is_remote(path) && split_remote(path, &h, &there) && !h.starts_with("docker:") && !std::ranges::contains(hosts, h)) hosts.push_back(h);
    };
    if (const std::string* root = panel_root()) add(*root);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) add(d->ed.path);
    if (hosts.empty()) return machine_open({});
    std::string front;
    if (pane_->doc && is_remote(pane_->doc->ed.path)) {
        std::string there;
        split_remote(pane_->doc->ed.path, &front, &there);
    }
    std::vector<std::string> items = {machine_name({})};
    for (const std::string& h : hosts) items.push_back(h);
    find_choose_item("Which machine", items, [this, hosts](int k) {
        if (k == 0) machine_open({});
        else if (k > 0 && static_cast<size_t>(k) <= hosts.size()) machine_open(hosts[static_cast<size_t>(k) - 1]);
    }, front);
}

void App::machine_open(const std::string& host) {
    if (!machine_ui_) machine_ui_ = std::make_shared<MachineUi>();
    std::shared_ptr<MachineUi> ui = machine_ui_;
    u64& id = ui->tabs[host];
    const bool had = id && find_doc(id);
    Doc* d = debug_tab(id, ("Machine: " + machine_name(host)).c_str());
    if (had && d->machine) return;
    auto t = std::make_shared<MachineTab>();
    t->host = host, t->title = "Machine: " + machine_name(host);
    if (const std::string* root = panel_root(); root && host.empty() && !is_remote(*root)) t->root = *root;
    d->machine = t;
    ui->first.insert(d->id);
    machine_fill(*d);
    const u64 doc = d->id;
    MachineTab* raw = t.get();
    t->on_show = true;  // (it is in front now: its first look at once)
    t->th = std::thread([ui, doc, host, raw] {
        bool first = true;
        for (;;) {
            if (!first) {
                std::unique_lock lock(raw->mu);
                raw->cv.wait_for(lock, std::chrono::seconds(1), [&] { return raw->stop; });
                if (raw->stop) return;
            } else {
                std::lock_guard lock(raw->mu);
                if (raw->stop) return;
            }
            first = false;
            if (!raw->on_show.load()) continue;
            MachineUi::Came c;
            c.doc = doc;
            if (host.empty()) {
                if (!machine_sample(kMost, &c.s, &c.why) && c.why.empty()) c.why = "it could not be looked at";
            } else {
                std::string there;
                const std::shared_ptr<Remote> r = remote_for(remote_prefix(host) + "/", &there, kRemoteWaitMs);
                if (!r) c.why = remote_error(remote_prefix(host) + "/");
                else if (!r->sample(kMost, &c.s, &c.why) && c.why.empty()) c.why = "it could not be looked at";
            }
            ui->post(std::move(c));
        }
    });
}

bool App::machine_busy() const {
    if (!machine_ui_) return false;
    std::erase_if(machine_ui_->first, [this](u64 doc) { return !const_cast<App*>(this)->find_doc(doc); });
    return !machine_ui_->first.empty();
}

void App::machine_done() {
    if (!machine_ui_) return;
    MachineUi& ui = *machine_ui_;
    std::vector<MachineUi::Came> came;
    {
        std::lock_guard lock(ui.mu);
        came.swap(ui.came);
    }
    for (MachineUi::Came& c : came) {
        if (c.killed) {
            if (!c.why.empty()) notify(c.why, 1);
            continue;
        }
        ui.first.erase(c.doc);
        Doc* d = find_doc(c.doc);
        if (!d || !d->machine) continue;
        MachineTab& t = *d->machine;
        t.why = c.why;
        if (c.why.empty()) {
            t.last = std::move(c.s);
            t.have = true;
            ++t.looks;
            const double mem = t.last.mem_total ? 100.0 * static_cast<double>(t.last.mem_used) / static_cast<double>(t.last.mem_total) : 0;
            t.cpu_hist.push_back(static_cast<float>(t.last.cpu));
            t.mem_hist.push_back(static_cast<float>(mem));
            if (t.cpu_hist.size() > kHistory) t.cpu_hist.pop_front(), t.mem_hist.pop_front();
        }
        machine_fill(*d);
    }
}

void App::machine_fill(Doc& d) {
    MachineTab& t = *d.machine;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    t.lines.clear();
    auto put = [&](const std::string& line, u8 st, MachineTab::Row row = {}) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += line + "\n";
        t.lines.push_back(std::move(row));
    };
    const MachineSample& s = t.last;
    if (!t.have) {
        put(t.title + "  \xC2\xB7 " + (t.why.empty() ? std::string("looking\xE2\x80\xA6") : t.why), t.why.empty() ? 4 : 3);
        debug_tab_fill(d, std::move(text), std::move(off), std::move(style), 0, 0);
        return;
    }
    char load[64];
    std::snprintf(load, sizeof load, "load %.2f %.2f %.2f", s.load[0], s.load[1], s.load[2]);
    put(t.title + "  \xC2\xB7 " + std::to_string(s.cores.size()) + (s.cores.size() == 1 ? " core" : " cores") + "  \xC2\xB7 " + load + "  \xC2\xB7 " + std::to_string(s.procs) + " processes" +
            (t.why.empty() ? std::string() : "  \xC2\xB7 " + t.why),
        4);
    put("", 0);
    put("CPU      " + bar(s.cpu, 24) + " " + pct_text(s.cpu) + "   " + strip(t.cpu_hist, 60), 0);
    std::string cores = "cores    ";
    static const char* const h[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
    for (const double c : s.cores) cores += h[std::clamp(static_cast<int>(c / 100.0 * 7.999), 0, 7)];
    put(cores, 4);
    const double mem = s.mem_total ? 100.0 * static_cast<double>(s.mem_used) / static_cast<double>(s.mem_total) : 0;
    put("Memory   " + bar(mem, 24) + " " + pct_text(mem) + "   " + strip(t.mem_hist, 60), 0);
    put("         " + bytes_text(s.mem_used) + " of " + bytes_text(s.mem_total) + " used, " + bytes_text(s.mem_cached) + " cached", 4);
    if (s.swap_total) {
        const double sw = 100.0 * static_cast<double>(s.swap_used) / static_cast<double>(s.swap_total);
        put("Swap     " + bar(sw, 24) + " " + pct_text(sw) + "   " + bytes_text(s.swap_used) + " of " + bytes_text(s.swap_total), 0);
    }
    if (!t.root.empty()) {
        struct statvfs v{};
        if (::statvfs(t.root.c_str(), &v) == 0 && v.f_blocks) {
            const u64 total = static_cast<u64>(v.f_blocks) * v.f_frsize, free = static_cast<u64>(v.f_bavail) * v.f_frsize;
            const double used = 100.0 * static_cast<double>(total - free) / static_cast<double>(total);
            put("Disk     " + bar(used, 24) + " " + pct_text(used) + "   " + bytes_text(free) + " free of " + bytes_text(total) + " where the project is", 0);
        }
    }
    auto procs = [&](const char* head, const std::vector<MachineProc>& ps) {
        put("", 0);
        put(head, 3);
        put("     PID  USER        %CPU       RSS  COMMAND", 4);
        for (const MachineProc& p : ps) {
            char b[96];
            std::string user = p.user.size() > 10 ? p.user.substr(0, 10) : p.user;
            std::snprintf(b, sizeof b, "%8d  %-10s %5.1f  %8s  ", p.pid, user.c_str(), p.cpu, bytes_text(p.rss).c_str());
            std::string cmd = p.command;
            if (cmd.size() > 160) cmd.resize(160);
            put(b + cmd, 0, {p.pid, p.command});
        }
    };
    procs("By CPU", s.by_cpu);
    procs("By memory", s.by_mem);
    put("", 0);
    put("K ends the process on the line (SIGTERM), 9K kills it (SIGKILL), each asked first", 4);
    debug_tab_fill(d, std::move(text), std::move(off), std::move(style), -1, 0);
}

bool App::machine_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->machine || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    MachineTab& t = *d->machine;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (!shift && k.key >= SDLK_0 && k.key <= SDLK_9) {
        t.count = t.count * 10 + static_cast<u32>(k.key - SDLK_0);
        term_drop_text_ = true;
        return true;
    }
    if (!(shift && k.key == SDLK_K)) {
        t.count = 0;
        return false;
    }
    const int sig = t.count == 9 ? SIGKILL : SIGTERM;
    t.count = 0;
    term_drop_text_ = true;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    if (line >= t.lines.size() || !t.lines[line].pid) return notify("No process on this line"), true;
    const MachineTab::Row row = t.lines[line];
    std::string name = row.command.substr(0, 60);
    if (!confirm(std::string(sig == SIGKILL ? "Kill" : "End") + " process " + std::to_string(row.pid) + " (" + name + ") on " + machine_name(t.host) + (sig == SIGKILL ? " with SIGKILL?" : "?"),
                 sig == SIGKILL ? "Kill" : "End"))
        return true;
    machine_killed_ = std::to_string(row.pid) + (sig == SIGKILL ? " KILL" : " TERM");
    if (t.host.empty()) {
        if (::kill(row.pid, sig) != 0) notify("Process " + std::to_string(row.pid) + ": " + std::strerror(errno), 1);
        else notify((sig == SIGKILL ? "Killed " : "Ended ") + std::to_string(row.pid));
        return true;
    }
    std::shared_ptr<MachineUi> ui = machine_ui_;
    const std::string host = t.host;
    std::thread([ui, host, pid = row.pid, sig] {
        std::string out, err, why;
        int code = 0;
        std::stop_source never;
        MachineUi::Came c;
        c.killed = true;
        if (!engine_capture(host, {"kill", sig == SIGKILL ? "-KILL" : "-TERM", std::to_string(pid)}, {}, 15'000, never.get_token(), &out, &err, &code, &why)) c.why = why;
        else if (code != 0) c.why = "kill: " + err.substr(0, err.find('\n'));
        ui->post(std::move(c));
    }).detach();
    return true;
}

// (each frame: whether each Machine tab is on show, the window too)
void App::machine_shown() {
    if (!machine_ui_) return;
    const bool window = !win_ || !(SDL_GetWindowFlags(win_) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED));
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->machine) {
                const bool on = window && p->doc == d.get();
                if (on && !d->machine->on_show.exchange(on)) d->machine->cv.notify_all();
                d->machine->on_show = on;
            }
}

// (The tests: the Machine tab in front, in figures they can check.)
std::string App::machine_dump(const std::string& arg) {
    Doc* d = pane_->doc;
    if (arg.starts_with("go:")) {  // (the cursor on the first line of that process)
        if (!d || !d->machine) return "no machine tab";
        const i32 pid = std::atoi(arg.c_str() + 3);
        for (size_t i = 0; i < d->machine->lines.size(); ++i)
            if (d->machine->lines[i].pid == pid) {
                d->ed.move_to(d->ed.buf.line_start(i), false);
                return "on " + std::to_string(pid);
            }
        return "no line for " + std::to_string(pid);
    }
    if (arg == "killed") return "killed: " + machine_killed_;
    if (arg == "top") {  // (the cursor on its first line, which names no process)
        if (!d || !d->machine) return "no machine tab";
        d->ed.move_to(0, false);
        return "on the first line";
    }
    if (!d || !d->machine) return "no machine tab";
    const MachineTab& t = *d->machine;
    if (!t.have) return t.title + " | " + (t.why.empty() ? "looking" : t.why);
    const MachineSample& s = t.last;
    std::string out = t.title + " | " + std::to_string(t.looks) + (t.looks == 1 ? " look" : " looks") + " | cores " + (s.cores.empty() ? "none" : "some") +
                      " | memory " + (s.mem_total > s.mem_used && s.mem_used ? "some of it used" : "?") + " | by cpu " + (s.by_cpu.empty() ? "none" : "some") + " | by memory " +
                      (s.by_mem.empty() ? "none" : "some");
    return out;
}

// (The tests: until the Machine tab in front has looked `n` times, or failed; 15 s at most.)
void App::machine_wait(u64 n) {
    settle_until([&] {
        Doc* d = pane_->doc;
        return !d || !d->machine || d->machine->looks >= n || !d->machine->why.empty();
    }, 15'000);
}

}  // namespace blit
