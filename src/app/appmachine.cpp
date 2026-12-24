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
// Its GPU section (milestone 20): each AMD GPU's busy, memory busy, VRAM,
// power, temperature and clock, busy over the last ten minutes as a strip,
// and the processes using each (VRAM, CU occupancy), from `amd-smi metric
// --json` and `amd-smi process --json` every other look, or, where amd-smi
// is not, the driver's own files (busy and VRAM). None where neither has a
// GPU (a Mac).
//
// K on a process's line ends it (SIGTERM), 9K kills it (SIGKILL), each
// asked first with the process named.
//
// Who holds a device or a port ("Who holds a port or device…", or H in
// the tab): a serial port's device or a probe's gdb port asked about, the
// processes that have it open listed at the top (holders.hpp reads lsof's,
// else Linux's own files, on the tab's machine), K ending one and R
// restarting it (ended, then its command line run again in its folder, in
// a terminal tab), and it asked again after either.
#include <SDL3/SDL.h>
#include <memory>
#include <signal.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include "appmachine.hpp"
#include "datafile.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "gpusample.hpp"
#include "holders.hpp"
#include "missing.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "sample.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"
#include "wake.hpp"
#include "windowshost.hpp"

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

// The GPUs' figures, on the machine: amd-smi's metric and process JSON
// ("blit-process" between), else the driver's files after "blit-sysfs".
std::string gpu_look_script() {
    std::string sysfs = gpu_sysfs_script();
    if (const char* drm = SDL_getenv("BLIT_GPU_SYSFS"); drm && *drm)  // (the tests': a folder in /sys/class/drm's place)
        for (size_t at; (at = sysfs.find("/sys/class/drm")) != std::string::npos;) sysfs.replace(at, 14, drm);
    return "if command -v amd-smi >/dev/null 2>&1; then amd-smi metric --json 2>/dev/null; echo; echo blit-process; amd-smi process --json 2>/dev/null; "
           "else echo blit-sysfs; " + sysfs + "fi; true";
}

// What that printed: the GPUs, their processes, and where they came from.
// (A line between the two: a form feed would not come through.)
void gpu_look_read(const std::string& out, std::vector<GpuStat>* gpus, std::vector<GpuProc>* procs, std::string* from) {
    if (out.starts_with("blit-sysfs")) {
        *gpus = read_gpu_sysfs(out);
        if (!gpus->empty()) *from = "sysfs";
        return;
    }
    const size_t mark = out.find("\nblit-process\n");
    if (read_amd_smi_metric(std::string_view(out).substr(0, mark), gpus) && !gpus->empty()) *from = "amd-smi";
    if (mark != std::string::npos) read_amd_smi_process(std::string_view(out).substr(mark + 14), procs);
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
    // (The GPUs: as last looked at, and each one's busy over time.)
    std::vector<GpuStat> gpus;
    std::vector<GpuProc> gpu_procs;
    std::string gpu_from;  // "amd-smi", "sysfs"; "" none seen
    std::vector<std::deque<float>> gpu_hist;
    struct Row {
        i32 pid = 0;
        std::string command;
        bool held = false;  // (a line of who holds what was asked)
    };
    // Who holds a device or a port (H): what was asked ("" nothing), and
    // what came back.
    HoldQuery hold;
    std::vector<Holder> holders;
    std::string hold_from, hold_why;
    bool hold_looking = false;
    u64 hold_looks = 0;
    std::vector<Row> lines;
    // What is drawn in pixels over its cells (whose text stays, for the
    // dumps and a copy): a meter (value, 0 to 100), a strip of values over
    // time, a column for each core; at a line, from a column, so many wide.
    struct Meter {
        enum Kind : u8 { kBar, kStrip, kCores } kind = kBar;
        u32 line = 0, col = 0, cells = 0;
        float value = 0;
        std::vector<float> values;
    };
    std::vector<Meter> meters;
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

struct MachineFeature::MachineUi {
    struct Came {
        u64 doc = 0;
        MachineSample s;
        std::string why;
        bool killed = false;  // (a K's answer)
        bool gpu = false;     // (the GPUs were looked at too)
        std::vector<GpuStat> gpus;
        std::vector<GpuProc> gpu_procs;
        std::string gpu_from;
        bool hold = false;  // (who holds what was asked)
        std::vector<Holder> holders;
        std::string hold_from;
        bool relaunch = false;  // (an R's: ended, and what to start again)
        Relaunch again;
        std::string host, name;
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
void MachineFeature::choose() {
    std::vector<std::string> hosts;
    auto add = [&](const std::string& path) {
        std::string h, there;
        if (is_remote(path) && split_remote(path, &h, &there) && !hop_host(h) && !std::ranges::contains(hosts, h)) hosts.push_back(h);
    };
    if (const std::string* root = workspace_.open_folder()) add(*root);
    layout_.each_tab([&](Doc& d, bool) { add(d.ed.path); });
    if (hosts.empty()) return open({});
    std::string front;
    if (docs_.front_doc() && is_remote(docs_.front_doc()->ed.path)) {
        std::string there;
        split_remote(docs_.front_doc()->ed.path, &front, &there);
    }
    std::vector<std::string> items = {machine_name({})};
    for (const std::string& h : hosts) items.push_back(h);
    status_.choose("Which machine", items, [this, hosts](int k) {
        if (k == 0) open({});
        else if (k > 0 && static_cast<size_t>(k) <= hosts.size()) open(hosts[static_cast<size_t>(k) - 1]);
    }, front);
}

void MachineFeature::open(const std::string& host) {
    if (!state_) state_ = std::make_shared<MachineUi>();
    std::shared_ptr<MachineUi> ui = state_;
    u64& id = ui->tabs[host];
    const bool had = id && docs_.find_doc(id);
    Doc* d = panels_.view_open(&id, ("Machine: " + machine_name(host)).c_str());
    if (had && d->machine) return;
    auto t = std::make_shared<MachineTab>();
    t->host = host, t->title = "Machine: " + machine_name(host);
    if (const std::string* root = workspace_.open_folder(); root && host.empty() && !is_remote(*root)) t->root = *root;
    d->machine = t;
    ui->first.insert(d->id);
    fill(*d);
    const u64 doc = d->id;
    MachineTab* raw = t.get();
    t->on_show = true;  // (it is in front now: its first look at once)
    t->th = std::thread([ui, doc, host, raw] {
        bool first = true;
        u64 gpu_turn = 0;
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
            // (The GPUs every other look: amd-smi takes a moment.)
            if (gpu_turn++ % 2 == 0) {
                std::string out, err, why;
                int code = 0;
                std::stop_source never;
                if (engine_capture(host, {"sh", "-c", gpu_look_script()}, {}, 15'000, never.get_token(), &out, &err, &code, &why)) {
                    c.gpu = true;
                    gpu_look_read(out, &c.gpus, &c.gpu_procs, &c.gpu_from);
                }
            }
            ui->post(std::move(c));
        }
    });
}

bool MachineFeature::busy() const {
    if (!state_) return false;
    std::erase_if(state_->first, [this](u64 doc) { return !docs_.find_doc(doc); });
    return !state_->first.empty();
}

void MachineFeature::done() {
    if (!state_) return;
    MachineUi& ui = *state_;
    std::vector<MachineUi::Came> came;
    {
        std::lock_guard lock(ui.mu);
        came.swap(ui.came);
    }
    for (MachineUi::Came& c : came) {
        if (c.relaunch) {
            if (!c.why.empty()) status_.notify(c.why, 1);
            else {
                relaunched_ = c.again.args + " @ " + c.again.cwd;
                tasks_.run_command(c.host.empty() ? c.again.cwd : remote_prefix(c.host) + c.again.cwd, c.again.args, "Restart: " + c.name);
            }
        }
        if (c.killed || c.relaunch) {
            if (c.killed && !c.why.empty()) status_.notify(c.why, 1);
            if (Doc* d = c.doc ? docs_.find_doc(c.doc) : nullptr; d && d->machine && !d->machine->hold.said().empty()) look_holders(*d);
            continue;
        }
        if (c.hold) {
            Doc* d = docs_.find_doc(c.doc);
            if (!d || !d->machine) continue;
            MachineTab& t = *d->machine;
            t.hold_looking = false;
            ++t.hold_looks;
            t.holders = std::move(c.holders);
            t.hold_from = std::move(c.hold_from);
            t.hold_why = std::move(c.why);
            fill(*d);
            continue;
        }
        ui.first.erase(c.doc);
        Doc* d = docs_.find_doc(c.doc);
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
        if (c.gpu) {
            t.gpus = std::move(c.gpus);
            t.gpu_procs = std::move(c.gpu_procs);
            t.gpu_from = std::move(c.gpu_from);
            t.gpu_hist.resize(t.gpus.size());
            for (size_t i = 0; i < t.gpus.size(); ++i) {
                t.gpu_hist[i].push_back(static_cast<float>(std::max(0.0, t.gpus[i].busy)));
                if (t.gpu_hist[i].size() > kHistory / 2) t.gpu_hist[i].pop_front();  // (a look every other second)
            }
        }
        fill(*d);
    }
}

void MachineFeature::fill(Doc& d) {
    MachineTab& t = *d.machine;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    t.lines.clear();
    t.meters.clear();
    using Meter = MachineTab::Meter;
    // (A line of a meter, its percentage, and its strip: each marked where it is.)
    auto meter_line = [&](const std::string& head, double pct, const std::string& said, const std::deque<float>* hist, const std::string& after) {
        const u32 line = static_cast<u32>(t.lines.size()), col = width_of(head);
        t.meters.push_back({Meter::kBar, line, col, 24, static_cast<float>(std::clamp(pct, 0.0, 100.0)), {}});
        std::string out = head + bar(pct, 24) + " " + said + "   ";
        if (hist && !hist->empty()) {
            const std::string st = strip(*hist, 60);
            // (Nothing after it: drawn as wide as a full one from the first look, filling from the right.)
            t.meters.push_back({Meter::kStrip, line, width_of(out), after.empty() ? std::max<u32>(width_of(st), 40) : width_of(st), 0, std::vector<float>(hist->begin(), hist->end())});
            out += st;
        }
        return out + after;
    };
    auto put = [&](const std::string& line, u8 st, MachineTab::Row row = {}) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += line + "\n";
        t.lines.push_back(std::move(row));
    };
    // (Who holds what was asked, at the top: before the first look too.)
    auto holders_part = [&] {
        if (!t.hold.said().empty()) {
            put("Who holds " + t.hold.said() + (t.hold_looking ? std::string("  \xC2\xB7 looking\xE2\x80\xA6") : t.hold_from.empty() ? std::string() : "  \xC2\xB7 " + t.hold_from) +
                    "  \xC2\xB7 K ends one, R restarts it, H asks of another",
                3);
            if (!t.hold_why.empty()) put("         " + t.hold_why, 4);
            else if (t.holders.empty() && !t.hold_looking)
                put(t.hold_from.empty() ? std::string("         neither lsof nor Linux's /proc to ask") : "         nobody (of the processes this user can see)", 4);
            else if (!t.holders.empty()) {
                put("     PID  USER        FD     COMMAND             HOLDS", 4);
                for (const Holder& h : t.holders) {
                    char b[128];
                    const std::string user = h.user.size() > 10 ? h.user.substr(0, 10) : h.user;
                    std::snprintf(b, sizeof b, "%8d  %-10s  %-5s  %-18s  ", h.pid, user.c_str(), h.fd.c_str(), h.command.substr(0, 18).c_str());
                    put(b + h.what, 0, {h.pid, h.command, true});
                }
            }
            put("", 0);
        }
    };
    const MachineSample& s = t.last;
    if (!t.have) {
        put(t.title + "  \xC2\xB7 " + (t.why.empty() ? std::string("looking\xE2\x80\xA6") : t.why), t.why.empty() ? 4 : 3);
        put("", 0);
        holders_part();
        panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), 0, 0);
        return;
    }
    char load[64] = "no load figure on Windows";
    if (s.load[0] >= 0) std::snprintf(load, sizeof load, "load %.2f %.2f %.2f", s.load[0], s.load[1], s.load[2]);
    put(t.title + "  \xC2\xB7 " + std::to_string(s.cores.size()) + (s.cores.size() == 1 ? " core" : " cores") + "  \xC2\xB7 " + load + "  \xC2\xB7 " + std::to_string(s.procs) + " processes" +
            (t.why.empty() ? std::string() : "  \xC2\xB7 " + t.why),
        4);
    put("", 0);
    holders_part();
    put(meter_line("CPU      ", s.cpu, pct_text(s.cpu), &t.cpu_hist, ""), 0);
    std::string cores = "cores    ";
    static const char* const h[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
    for (const double c : s.cores) cores += h[std::clamp(static_cast<int>(c / 100.0 * 7.999), 0, 7)];
    if (!s.cores.empty()) {
        // (Nothing after them on their line: drawn wider than a cell each, up to the meters' width.)
        const u32 per = std::clamp<u32>(24 / static_cast<u32>(s.cores.size()), 1, 3);
        Meter m{Meter::kCores, static_cast<u32>(t.lines.size()), 9, static_cast<u32>(s.cores.size()) * per, 0, {}};
        for (const double c : s.cores) m.values.push_back(static_cast<float>(c));
        t.meters.push_back(std::move(m));
    }
    put(cores, 4);
    const double mem = s.mem_total ? 100.0 * static_cast<double>(s.mem_used) / static_cast<double>(s.mem_total) : 0;
    put(meter_line("Memory   ", mem, pct_text(mem), &t.mem_hist, ""), 0);
    put("         " + bytes_text(s.mem_used) + " of " + bytes_text(s.mem_total) + " used, " + bytes_text(s.mem_cached) + " cached", 4);
    if (s.swap_total) {
        const double sw = 100.0 * static_cast<double>(s.swap_used) / static_cast<double>(s.swap_total);
        put(meter_line("Swap     ", sw, pct_text(sw), nullptr, bytes_text(s.swap_used) + " of " + bytes_text(s.swap_total)), 0);
    }
    if (!t.root.empty()) {
        struct statvfs v{};
        if (::statvfs(t.root.c_str(), &v) == 0 && v.f_blocks) {
            const u64 total = static_cast<u64>(v.f_blocks) * v.f_frsize, free = static_cast<u64>(v.f_bavail) * v.f_frsize;
            const double used = 100.0 * static_cast<double>(total - free) / static_cast<double>(total);
            put(meter_line("Disk     ", used, pct_text(used), nullptr, bytes_text(free) + " free of " + bytes_text(total) + " where the project is"), 0);
        }
    }
    // The GPUs, each a line of figures and its busy over time, then the processes on them.
    if (!t.gpus.empty()) {
        put("", 0);
        const std::string chosen = perf_.gpu_devices_chosen();
        put(std::string("GPUs") + (t.gpu_from == "sysfs" ? "  \xC2\xB7 the driver's files (amd-smi is not there): busy and VRAM only" : "  \xC2\xB7 amd-smi") +
                (chosen.empty() ? std::string("  \xC2\xB7 Enter on one: the project's runs see it alone") : "  \xC2\xB7 the project's runs see GPU " + chosen + " (Enter on it again: all)"),
            3);
        for (size_t i = 0; i < t.gpus.size(); ++i) {
            const GpuStat& g = t.gpus[i];
            char b[64];
            std::snprintf(b, sizeof b, "GPU %-4d ", g.gpu);
            const double busy = std::max(0.0, g.busy);
            put(meter_line(b, busy, g.busy >= 0 ? pct_text(g.busy) : std::string(" N/A"), i < t.gpu_hist.size() ? &t.gpu_hist[i] : nullptr, ""), 0);
            std::string more = "         ";
            if (g.vram_total > 0) more += bytes_text(static_cast<u64>(g.vram_used * 1048576.0)) + " of " + bytes_text(static_cast<u64>(g.vram_total * 1048576.0)) + " VRAM";
            auto add = [&](double v, const std::string& before, const std::string& after) {
                if (v < 0) return;
                more += "  \xC2\xB7 " + before + std::to_string(static_cast<long long>(std::lround(v))) + after;
            };
            add(g.mem_busy, "memory ", "% busy");
            add(g.power, "", " W");
            add(g.temp_hotspot >= 0 ? g.temp_hotspot : g.temp_edge, "", " \xC2\xB0" "C");
            add(g.gfx_clock, "", " MHz");
            put(more, 4);
        }
        if (!t.gpu_procs.empty()) {
            put("", 0);
            put("On the GPUs", 3);
            put("     PID  GPU        VRAM   CU  COMMAND", 4);
            for (const GpuProc& p : t.gpu_procs) {
                char b[96];
                std::snprintf(b, sizeof b, "%8lld  %3d  %10s  %3s  ", static_cast<long long>(p.pid), p.gpu, bytes_text(static_cast<u64>(p.vram)).c_str(),
                              p.cu_occupancy >= 0 ? std::to_string(p.cu_occupancy).c_str() : "");
                put(b + p.name, 0, {static_cast<i32>(p.pid), p.name});
            }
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
    put("K ends the process on the line (SIGTERM), 9K kills it (SIGKILL), each asked first; H: who holds a port or device", 4);
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), -1, 0);
}

bool MachineFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->machine || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    MachineTab& t = *d->machine;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (!shift && k.key >= SDLK_0 && k.key <= SDLK_9) {
        t.count = t.count * 10 + static_cast<u32>(k.key - SDLK_0);
        panels_.key_taken();
        return true;
    }
    if (!shift && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER)) {
        // Enter on a GPU's line: the project's runs see that GPU alone (again: all of them).
        t.count = 0;
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        const std::string l = d->ed.buf.text(d->ed.buf.line_start(line), d->ed.line_end(line) - d->ed.buf.line_start(line));
        if (!l.starts_with("GPU ") || l.size() < 5 || !std::isdigit(static_cast<unsigned char>(l[4]))) return false;
        const std::string root = perf_.gpu_choice_root();
        if (root.empty()) return status_.notify("No folder open: the GPU is chosen for a project's runs"), panels_.key_taken(), true;
        const std::string gpu = std::to_string(std::atoi(l.c_str() + 4));
        perf_.gpu_devices_set(root, perf_.gpu_devices_chosen() == gpu ? std::string() : gpu);
        panels_.key_taken();
        return true;
    }
    if (shift && k.key == SDLK_H) {
        t.count = 0;
        panels_.key_taken();
        hold_ask(*d);
        return true;
    }
    if (shift && k.key == SDLK_R) {
        t.count = 0;
        panels_.key_taken();
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        if (line >= t.lines.size() || !t.lines[line].held) return status_.notify("No process holding it on this line"), true;
        restart(*d, t.lines[line].pid, t.lines[line].command);
        return true;
    }
    if (!(shift && k.key == SDLK_K)) {
        t.count = 0;
        return false;
    }
    const int sig = t.count == 9 ? SIGKILL : SIGTERM;
    t.count = 0;
    panels_.key_taken();
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    if (line >= t.lines.size() || !t.lines[line].pid) return status_.notify("No process on this line"), true;
    const MachineTab::Row row = t.lines[line];
    std::string name = row.command.substr(0, 60);
    if (!status_.confirm(std::string(sig == SIGKILL ? "Kill" : "End") + " process " + std::to_string(row.pid) + " (" + name + ") on " + machine_name(t.host) + (sig == SIGKILL ? " with SIGKILL?" : "?"),
                 sig == SIGKILL ? "Kill" : "End"))
        return true;
    killed_ = std::to_string(row.pid) + (sig == SIGKILL ? " KILL" : " TERM");
    if (t.host.empty() && !row.held) {
        if (::kill(row.pid, sig) != 0) status_.notify("Process " + std::to_string(row.pid) + ": " + std::strerror(errno), 1);
        else status_.notify((sig == SIGKILL ? "Killed " : "Ended ") + std::to_string(row.pid));
        return true;
    }
    // (On a host, and a holder anywhere: through `kill` on its machine, and who holds it asked again.)
    if (row.held) t.hold_looking = true, fill(*d);  // (asked again once it is done)
    std::shared_ptr<MachineUi> ui = state_;
    const std::string host = t.host;
    std::thread([ui, host, pid = row.pid, sig, doc = row.held ? d->id : 0] {
        std::string out, err, why;
        int code = 0;
        std::stop_source never;
        MachineUi::Came c;
        c.killed = true, c.doc = doc;
        if (!engine_capture(host, {"kill", sig == SIGKILL ? "-KILL" : "-TERM", std::to_string(pid)}, {}, 15'000, never.get_token(), &out, &err, &code, &why)) c.why = why;
        else if (code != 0) c.why = "kill: " + err.substr(0, err.find('\n'));
        ui->post(std::move(c));
    }).detach();
    return true;
}

// "Who holds a port or device…": asked in the Machine tab in front, else in
// this machine's (opened for it).
void MachineFeature::hold_pick() {
    Doc* d = docs_.front_doc();
    if (!d || !d->machine) {
        open({});
        d = docs_.front_doc();
    }
    if (d && d->machine) hold_ask(*d);
}

void MachineFeature::hold_ask(Doc& d) {
    const u64 doc = d.id;
    status_.ask("Who holds (a port such as :3333, or a device such as /dev/ttyACM0)", d.machine->hold.said(), [this, doc](const std::string& typed) {
        Doc* at = docs_.find_doc(doc);
        if (!at || !at->machine) return;
        HoldQuery q;
        std::string why;
        if (!hold_query(typed, &q, &why)) return status_.notify(why, 1);
        MachineTab& t = *at->machine;
        t.hold = std::move(q);
        t.holders.clear();
        t.hold_from.clear(), t.hold_why.clear();
        look_holders(*at);
        at->ed.move_to(0, false);
    });
}

// Who holds what the tab was asked, asked on its machine (on a thread: lsof
// can take a moment).
void MachineFeature::look_holders(Doc& d) {
    MachineTab& t = *d.machine;
    if (t.hold.said().empty()) return;
    t.hold_looking = true;
    fill(d);
    if (!state_) state_ = std::make_shared<MachineUi>();
    std::thread([ui = state_, doc = d.id, host = t.host, q = t.hold] {
        std::string out, err, why;
        int code = 0;
        std::stop_source never;
        MachineUi::Came c;
        c.doc = doc, c.hold = true;
        if (windows_system(remote_system(remote_path(host, "/")))) c.why = "blit does not see who holds a file or a port of a Windows machine";
        else if (!engine_capture(host, {"sh", "-c", holders_script(q)}, {}, 30'000, never.get_token(), &out, &err, &code, &why)) c.why = why;
        else c.holders = holders_read(out, q, &c.hold_from);
        ui->post(std::move(c));
    }).detach();
}

// R on a holder's line: what it was started as read (its command line and
// folder), asked first, then it is ended (SIGTERM), and once it has gone
// that command line is run again in its folder, in a terminal tab.
void MachineFeature::restart(Doc& d, i32 pid, const std::string& command) {
    MachineTab& t = *d.machine;
    std::string name = command.substr(0, 60);
    if (!status_.confirm("Restart process " + std::to_string(pid) + " (" + name + ") on " + machine_name(t.host) + "? It is ended, then started again as it was", "Restart"))
        return;
    killed_ = std::to_string(pid) + " TERM";
    t.hold_looking = true;  // (asked again once it is done)
    fill(d);
    std::thread([ui = state_, doc = d.id, host = t.host, pid, name = command] {
        std::string out, err, why;
        int code = 0;
        std::stop_source never;
        MachineUi::Came c;
        c.doc = doc, c.relaunch = true, c.host = host, c.name = name;
        auto run = [&](std::vector<std::string> argv) {
            out.clear(), err.clear(), why.clear();
            return engine_capture(host, std::move(argv), {}, 15'000, never.get_token(), &out, &err, &code, &why);
        };
        auto started_as = [&] {
            if (!relaunch_read(out, &c.again)) return false;
            if (host.empty()) relaunch_exact(process_args(pid), &c.again);  // (a Mac has no /proc: its arguments from the system)
            return true;
        };
        const std::string p = std::to_string(pid);
        if (!run({"sh", "-c", relaunch_script(pid)})) c.why = why;
        else if (!started_as()) c.why = "Process " + p + ": what it was started as could not be read (it has gone?)";
        else if (c.again.cwd.empty()) c.why = "Process " + p + ": the folder it runs in could not be read";
        else if (!run({"kill", "-TERM", p})) c.why = why;
        else if (code != 0) c.why = "kill: " + err.substr(0, err.find('\n'));
        else {
            // (Gone once `kill -0` finds it no more: five seconds at most.)
            bool gone = false;
            for (int i = 0; i < 50 && !gone; ++i) {
                gone = run({"kill", "-0", p}) && code != 0;
                if (!gone) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (!gone) c.why = "Process " + p + " is still running five seconds after SIGTERM: 9K kills it";
        }
        ui->post(std::move(c));
    }).detach();
}

// (each frame: whether each Machine tab is on show, the window too)
void MachineFeature::shown() {
    if (!state_) return;
    const bool window = session_.window_shown();
    layout_.each_tab([&](Doc& d, bool in_front) {
        if (!d.machine) return;
        const bool on = window && in_front;
        if (on && !d.machine->on_show.exchange(on)) d.machine->cv.notify_all();
        d.machine->on_show = on;
    });
}

// (The tests: the Machine tab in front, in figures they can check.)
std::string MachineFeature::dump(const std::string& arg) {
    Doc* d = docs_.front_doc();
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
    if (arg.starts_with("gpuline:")) {  // (the cursor on that GPU's line)
        if (!d || !d->machine) return "no machine tab";
        const std::string want = "GPU " + arg.substr(8) + " ";
        for (u64 l = 0; l < d->ed.buf.line_count(); ++l)
            if (d->ed.buf.text(d->ed.buf.line_start(l), want.size()) == want) {
                d->ed.move_to(d->ed.buf.line_start(l), false);
                return "on GPU " + arg.substr(8);
            }
        return "no line for GPU " + arg.substr(8);
    }
    if (arg == "killed") return "killed: " + killed_;
    if (arg == "relaunched") return "relaunched: " + relaunched_;
    if (arg == "holders") {  // (who holds what was asked: its lines, as shown)
        if (!d || !d->machine) return "no machine tab";
        std::string out;
        const Editor& ed = d->ed;
        bool in = false;
        for (u64 l = 0; l < ed.buf.line_count(); ++l) {
            const u64 a = ed.buf.line_start(l), e = ed.buf.line_start(l + 1);
            std::string line = ed.buf.text(a, e - a);
            while (!line.empty() && line.back() == '\n') line.pop_back();
            if (line.starts_with("Who holds")) in = true;
            else if (in && line.empty()) break;
            if (in) {
                while (line.find("  ") != std::string::npos) line.replace(line.find("  "), 2, " ");
                out += (out.empty() ? "" : " | ") + std::string(line.starts_with(' ') ? line.substr(1) : line);
            }
        }
        return out.empty() ? "nothing asked" : out;
    }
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
    if (arg == "gpu") {  // (the GPU section's lines, as shown)
        out.clear();
        const Editor& ed = d->ed;
        bool in = false;
        for (u64 l = 0; l < ed.buf.line_count(); ++l) {
            const u64 a = ed.buf.line_start(l), e = ed.buf.line_start(l + 1);
            std::string line = ed.buf.text(a, e - a);
            while (!line.empty() && line.back() == '\n') line.pop_back();
            if (line.starts_with("GPUs")) in = true;
            else if (line.starts_with("By CPU")) break;
            if (in && !line.empty()) out += (out.empty() ? "" : " | ") + line;
        }
        return out.empty() ? "no GPUs" : out;
    }
    return out;
}

// (The tests: until the Machine tab in front has looked `n` times, or failed; 15 s at most.
// more: n more times than it has now.)
void MachineFeature::hold_wait() {
    tasks_.settle_until([&] {
        Doc* d = docs_.front_doc();
        return !d || !d->machine || !d->machine->hold_looking;
    }, 30'000);
}

void MachineFeature::wait(u64 n, bool more) {
    if (more)
        if (Doc* d = docs_.front_doc(); d && d->machine) n += d->machine->looks;
    tasks_.settle_until([&] {
        Doc* d = docs_.front_doc();
        return !d || !d->machine || d->machine->looks >= n || !d->machine->why.empty();
    }, 15'000);
}

// The Machine tabs on show: each meter a rounded bar on a faint track (amber
// past 80%, red past 95%), each strip an area with a line along its top, each
// core a column; drawn over their cells' glyphs, which a patch of the
// background hides.
void MachineFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale) {
    const float* bg = theme.bg;
    const float* muted = theme.palette[kInkMuted];
    const float* accent = theme.palette[kInkAccent];
    const float* warn = theme.palette[kInkDiagnostic + 1];
    const float* bad = theme.palette[kInkDiagnostic];
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        Doc* d = docs_.find_doc(v.grid.doc);
        if (!d || !d->machine || d->machine->meters.empty()) continue;
        const MachineTab& t = *d->machine;
        const Font& f = v.font ? *v.font : font;
        const int cw = f.cell_w(), ch = f.cell_h();
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw - static_cast<int>(v.grid.first_col) * cw;
        const int y0 = v.y - static_cast<int>(v.origin[1]);
        const int px = std::max(1, static_cast<int>(std::lround(scale)));
        ui.after(fd.popup_count);
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
        for (const MachineTab::Meter& m : t.meters) {
            const i64 row = v.grid.row_of(m.line);
            if (row < 0 || !m.cells) continue;
            const int x = x0 + static_cast<int>(m.col) * cw, y = y0 + static_cast<int>(row) * ch, w = static_cast<int>(m.cells) * cw;
            ui.rect(x, y, w, ch, bg);  // (the glyphs under it, hidden)
            if (m.kind == MachineTab::Meter::kBar) {
                const int bh = std::max(4 * px, ch * 2 / 5), by = y + (ch - bh) / 2;
                const float r = bh / 2.0f;
                ui.rect(x, by, w, bh, muted, r, 0.18f);
                const float* hue = m.value > 95 ? bad : m.value > 80 ? warn : accent;
                const int fw = static_cast<int>(std::lround(m.value / 100.0f * static_cast<float>(w)));
                if (fw > 0) ui.rect(x, by, std::max(fw, bh), bh, hue, r);
            } else if (m.kind == MachineTab::Meter::kStrip) {
                // (the newest at the right; as many columns as there are pixels to give each two)
                const int base = y + ch - 2 * px, most = ch - 4 * px;
                ui.rect(x, base, w, px, muted, 0, 0.30f);
                const size_t n = m.values.size();
                if (!n) continue;
                const int cols = std::max(1, std::min<int>(static_cast<int>(n), w / (2 * px)));
                const float step = static_cast<float>(w) / static_cast<float>(cols);
                const size_t first = n > static_cast<size_t>(cols) ? n - static_cast<size_t>(cols) : 0;
                const int lead = cols - static_cast<int>(n - first);  // (a strip not yet full: from the right)
                int prev_h = -1;
                for (size_t k = first; k < n; ++k) {
                    const int c = lead + static_cast<int>(k - first);
                    const int cx = x + static_cast<int>(std::lround(c * step)), cx1 = x + static_cast<int>(std::lround((c + 1) * step));
                    const int hgt = std::max(px, static_cast<int>(std::lround(std::clamp(m.values[k], 0.0f, 100.0f) / 100.0f * static_cast<float>(most))));
                    ui.rect(cx, base - hgt, cx1 - cx, hgt, accent, 0, 0.22f);
                    ui.rect(cx, base - hgt, cx1 - cx, 2 * px, accent);
                    if (prev_h >= 0 && prev_h != hgt) ui.rect(cx, base - std::max(prev_h, hgt), 2 * px, std::abs(prev_h - hgt) + 2 * px, accent);
                    prev_h = hgt;
                }
            } else {  // (the cores: a column each, a gap between)
                const int base = y + ch - px, most = ch - 3 * px;
                const int each = m.values.empty() ? cw : w / static_cast<int>(m.values.size());
                for (size_t k = 0; k < m.values.size(); ++k) {
                    const int cx = x + static_cast<int>(k) * each;
                    ui.rect(cx + px, base - most, each - 2 * px, most, muted, 1.5f * scale, 0.22f);
                    const int hgt = std::max(2 * px, static_cast<int>(std::lround(std::clamp(m.values[k], 0.0f, 100.0f) / 100.0f * static_cast<float>(most))));
                    const float* hue = m.values[k] > 95 ? bad : m.values[k] > 80 ? warn : accent;
                    ui.rect(cx + px, base - hgt, each - 2 * px, hgt, hue, std::min(1.5f * scale, hgt / 2.0f));
                }
            }
        }
        ui.unclip();
    }
}

}  // namespace blit
