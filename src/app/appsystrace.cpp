// System calls on a timeline (G7, systrace.hpp): "Trace a command's system
// calls…" runs it in a terminal tab under strace (Linux) or watched by
// fs_usage (a Mac's, as root: sudo asks in the terminal), its output to a
// file in blit's cache, and opens that file as a trace when the command
// ends (apptrace.cpp), on the time bus by the wall clock
// (apptimebus.cpp). "Trace a running program's system calls…" attaches the
// same to a process until Ctrl+C. "Plot a bpftrace program's numbers…"
// (Linux) runs bpftrace as root with its JSON to a file, which a thread
// reads as it grows: each map printed and each printf's numbers a variable
// of a plot (StreamPlot) that a wave tab follows, its time 0 the run's
// start by the wall clock, so that it is on the time bus too.
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <thread>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "appprofile.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "remote.hpp"
#include "streamplot.hpp"
#include "systrace.hpp"

namespace blit {

struct SysUi {
    std::string command, program;  // (what was asked last: asked again with it)
    std::string line;              // (the last command line run: the tests')
    int pending = 0;               // runs whose trace is yet to open
    std::shared_ptr<StreamPlot> plot;
    std::shared_ptr<std::atomic<bool>> ended;  // (bpftrace's run has: what is left of its file read, then the reader stops)
    std::atomic<bool> reading{false};
    u32 made = 0;
    std::jthread reader;  // (last: stopped and joined first, before what it uses goes)
};

namespace {

// Where a run runs: the folder worked in, else where a terminal starts.
std::string run_dir(Workspace& w) {
    const std::string d = w.work_root();
    return d.empty() ? w.default_workdir() : d;
}

u64 wall_ns() { return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

// A folder of blit's cache for these files (those of runs a day gone dropped
// the first time), "" (why) if there is none.
std::string cache_folder(const char* name, std::string* why) {
    std::string dir = cache_dir();
    if (dir.empty()) return *why = "No folder to keep it in (no HOME)", std::string();
    dir += name;
    if (!fs_mkdirs(dir, why)) return *why = "Cannot make " + dir + ": " + *why, std::string();
    static bool swept = false;
    if (!swept && std::string_view(name) == "/systrace") {
        swept = true;
        const time_t now = std::time(nullptr);
        for (const FsEntry& e : fs_list(dir)) {
            struct stat st{};
            const std::string f = dir + "/" + e.name;
            if (!e.dir && ::stat(f.c_str(), &st) == 0 && now - st.st_mtime > 86400) ::unlink(f.c_str());
        }
    }
    return dir;
}

// A name for a file: letters, digits, - and _ (others as -), 40 at most.
std::string file_word(std::string_view s) {
    std::string w;
    for (const char c : s.substr(0, 40)) w += std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' ? c : '-';
    return w.empty() ? std::string("run") : w;
}

}  // namespace

void ProfileFeature::systrace_pick() {
    if (!sysui_) sysui_ = std::make_shared<SysUi>();
    status_.ask("Trace the system calls of (a command, run in the folder)", sysui_->command, [this](const std::string& c) { systrace_run(c); });
}

void ProfileFeature::systrace_run(const std::string& command) {
    if (!sysui_) sysui_ = std::make_shared<SysUi>();
    SysUi& u = *sysui_;
    if (command.find_first_not_of(" \t") == std::string::npos) return;
    u.command = command;
    const std::string dir = run_dir(workspace_);
    if (is_remote(dir)) return status_.notify("System calls are traced on this machine: the folder is another's", 1);
#if defined(__linux__)
    const char* tool = "strace";
    if (Lsp::find_program(tool).empty()) return status_.notify("strace is not installed (your package manager has it: pacman -S strace, apt install strace)", 1);
    const std::string prog = fs_usage_name(command);
#elif defined(__APPLE__)
    const char* tool = "fs_usage";
    const std::string prog = fs_usage_name(command);
    if (prog.empty()) return status_.notify("No program in that command for fs_usage to watch", 1);
#else
    return status_.notify("System calls are traced on Linux (strace) and on a Mac (fs_usage)", 1);
#endif
    std::string why;
    const std::string folder = cache_folder("/systrace", &why);
    if (folder.empty()) return status_.notify(why, 1);
    const std::string file = folder + "/" + tool + "-" + file_word(prog) + "-" + std::to_string(::getpid()) + "-" + std::to_string(++u.made) + ".txt";
    std::remove(file.c_str());
#if defined(__linux__)
    u.line = strace_command(file, command);
#else
    u.line = fs_usage_command(file, command);
#endif
    ++u.pending;
    tasks_.run_command(dir, u.line, "System calls: " + (prog.empty() ? std::string("a command") : prog), [this, file](int status) { systrace_ended(file, status); });
}

void ProfileFeature::systrace_attach_pick() {
    if (!sysui_) sysui_ = std::make_shared<SysUi>();
#if !defined(__linux__) && !defined(__APPLE__)
    return status_.notify("System calls are traced on Linux (strace) and on a Mac (fs_usage)", 1);
#endif
    const std::string dir = workspace_.default_workdir();
    if (is_remote(dir)) return status_.notify("System calls are traced on this machine: the folder is another's", 1);
    tasks_.job([this, dir](std::stop_token) -> std::function<void()> {
        std::vector<std::pair<std::string, i64>> procs;
        const bool ok = user_processes(dir, &procs);
        return [this, ok, procs = std::move(procs)] {
            if (!ok) return status_.notify("Cannot list the processes");
            std::vector<std::string> items;
            for (const auto& [text, pid] : procs) items.push_back(text);
            status_.choose("Trace the system calls of", std::move(items), [this, procs](int i) {
                if (i < 0 || static_cast<size_t>(i) >= procs.size()) return;
                const std::string& text = procs[static_cast<size_t>(i)].first;
                systrace_attach(procs[static_cast<size_t>(i)].second, text.substr(text.rfind("  ") + 2));
            });
        };
    });
}

void ProfileFeature::systrace_attach(i64 pid, const std::string& name) {
    if (!sysui_) sysui_ = std::make_shared<SysUi>();
    SysUi& u = *sysui_;
    if (pid <= 0) return;
    std::string why;
    const std::string folder = cache_folder("/systrace", &why);
    if (folder.empty()) return status_.notify(why, 1);
    std::string prog = fs_usage_name(name);
    if (prog.empty()) prog = "process";
#if defined(__linux__)
    if (Lsp::find_program("strace").empty()) return status_.notify("strace is not installed (your package manager has it: pacman -S strace, apt install strace)", 1);
    // (Yama's ptrace_scope above 0 lets a process be traced by none but its
    // parent: as root then, sudo asking in the terminal.)
    std::string scope;
    const bool sudo = ::geteuid() != 0 && fs_read("/proc/sys/kernel/yama/ptrace_scope", &scope, 64) && !scope.starts_with('0');
    const std::string file = folder + "/strace-" + file_word(prog) + "-" + std::to_string(pid) + "-" + std::to_string(++u.made) + ".txt";
    u.line = strace_attach_command(file, pid, sudo);
#elif defined(__APPLE__)
    const std::string file = folder + "/fs_usage-" + file_word(prog) + "-" + std::to_string(pid) + "-" + std::to_string(++u.made) + ".txt";
    u.line = fs_usage_attach_command(file, pid);
#else
    return status_.notify("System calls are traced on Linux (strace) and on a Mac (fs_usage)", 1);
#endif
    std::remove(file.c_str());
    ++u.pending;
    tasks_.run_command(run_dir(workspace_), u.line, "System calls: " + prog + " " + std::to_string(pid), [this, file](int status) { systrace_ended(file, status); });
    status_.notify("Tracing the system calls of " + prog + " (" + std::to_string(pid) + "): Ctrl+C in its terminal to stop, and they open as a trace");
}

// A run ended: its file opened as a trace (apptrace.cpp), or why not.
void ProfileFeature::systrace_ended(const std::string& file, int status) {
    if (sysui_ && sysui_->pending > 0) --sysui_->pending;
    struct stat st{};
    if (::stat(file.c_str(), &st) != 0 || st.st_size == 0)
        return status_.notify("No system calls were recorded" + (status != 0 ? " (it ended with status " + std::to_string(status) + ": see its terminal)" : std::string()), 1);
    trace_open(file);
}

void ProfileFeature::bpftrace_pick() {
    if (!sysui_) sysui_ = std::make_shared<SysUi>();
#if !defined(__linux__)
    return status_.notify("bpftrace is Linux's (on a Mac, trace a command's system calls: fs_usage)", 1);
#endif
    if (const Doc* d = docs_.front_doc(); d && !d->term && d->ed.path.ends_with(".bt") && !is_remote(d->ed.path)) return bpftrace_run(d->ed.path, true);
    status_.ask("Plot a bpftrace program's numbers (its text, or a .bt file)", sysui_->program, [this](const std::string& p) {
        if (p.find_first_not_of(" \t") == std::string::npos) return;
        const bool file = p.ends_with(".bt") && p.find('{') == std::string::npos;
        bpftrace_run(file ? full_path(p) : p, file);
    });
}

void ProfileFeature::bpftrace_run(const std::string& program, bool is_file) {
    if (!sysui_) sysui_ = std::make_shared<SysUi>();
    SysUi& u = *sysui_;
    if (u.reading.load()) return status_.notify("A bpftrace program is running: Ctrl+C in its terminal first", 1);
    if (Lsp::find_program("bpftrace").empty()) return status_.notify("bpftrace is not installed (your package manager has it: pacman -S bpftrace, apt install bpftrace)", 1);
    u.program = program;
    std::string why;
    const std::string folder = cache_folder("/systrace", &why), plots = cache_folder("/numbers", &why);
    if (folder.empty() || plots.empty()) return status_.notify(why, 1);
    const std::string tag = std::to_string(::getpid()) + "-" + std::to_string(++u.made);
    const std::string json = folder + "/bpftrace-" + tag + ".json";
    const std::string vcd = plots + "/bpftrace plot " + tag + ".vcd";
    if (std::FILE* f = std::fopen(json.c_str(), "wb")) std::fclose(f);
    u.plot = std::make_shared<StreamPlot>(vcd, "bpftrace", wall_ns());
    if (!u.plot->error().empty()) return status_.notify(u.plot->error(), 1);
    u.ended = std::make_shared<std::atomic<bool>>(false);
    u.line = bpftrace_command(json, program, is_file);
    // (Its output read as it grows: each line timed as it comes. bpftrace
    // writes the file again from its start as root, after blit made it.)
    u.reading.store(true);
    u.reader = std::jthread([this, json, plot = u.plot, ended = u.ended, reading = &u.reading](std::stop_token stop) {
        const int fd = ::open(json.c_str(), O_RDONLY | O_CLOEXEC);
        std::string part;
        off_t at = 0;
        char buf[16384];
        for (bool last = false; fd >= 0 && !stop.stop_requested();) {
            struct stat st{};
            if (::fstat(fd, &st) == 0 && st.st_size < at) at = 0, part.clear();  // (written again from its start)
            bool got = false, drew = false;
            for (ssize_t n; (n = ::pread(fd, buf, sizeof buf, at)) > 0;) {
                at += n, got = true;
                part.append(buf, static_cast<size_t>(n));
            }
            const u64 now = wall_ns();
            std::vector<std::pair<std::string, int>> news;
            for (size_t nl; (nl = part.find('\n')) != std::string::npos; part.erase(0, nl + 1)) {
                BpfLine b;
                if (!bpftrace_line(std::string_view(part).substr(0, nl), &b)) continue;
                for (const std::string& t : b.text) plot->line(t, now);
                if (!b.values.empty()) plot->values(b.values, now);
                drew |= !b.text.empty() || !b.values.empty();
                if (!b.said.empty() && news.size() < 8) news.emplace_back("bpftrace: " + b.said, b.error ? 1 : 0);
            }
            if (drew || !news.empty())
                tasks_.main_queue().post([this, plot, news = std::move(news)] {
                    if (plot->take_written()) panels_.waves_changed(plot->path());
                    for (const auto& [text, level] : news) status_.notify(text, level);
                });
            if (last) break;
            if (ended->load() && !got) last = true;  // (once more: what came as it ended)
            else std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (fd >= 0) ::close(fd);
        reading->store(false);
        if (stop.stop_requested()) return;  // (blit is closing)
        tasks_.main_queue().post([this, plot] {
            if (plot->take_written()) panels_.waves_changed(plot->path());
            const std::vector<std::string> names = plot->names();
            status_.notify(names.empty() ? std::string("bpftrace's program ended with no numbers to plot (print a map, or printf name=value)")
                                         : "bpftrace's program ended: " + std::to_string(names.size()) + (names.size() == 1 ? " variable" : " variables") + " plotted");
        });
    });
    tasks_.run_command(run_dir(workspace_), u.line, "bpftrace", [ended = u.ended](int) { ended->store(true); });
    panels_.show_waves(vcd, false, false);
    status_.notify("Plotting bpftrace's numbers as they come (Ctrl+C in its terminal ends it)");
}

bool ProfileFeature::systrace_busy() const { return sysui_ && (sysui_->pending > 0 || sysui_->reading.load()); }

std::string ProfileFeature::systrace_dump() {
    if (!sysui_) return "no runs";
    std::string out = "line " + sysui_->line + " ;; pending " + std::to_string(sysui_->pending) + (sysui_->reading.load() ? ", reading" : "");
    if (sysui_->plot) {
        out += " ;; plot";
        for (const std::string& n : sysui_->plot->names()) out += " " + n;
        out += " ;; lines " + std::to_string(sysui_->plot->lines());
    }
    return out;
}

}  // namespace blit
