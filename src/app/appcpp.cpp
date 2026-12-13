// C and C++ depth (milestone 23): the tools' results read on workers and
// put to use on the main thread. Clang's optimisation remarks as problems
// (what it did not do) and as a table of every remark by pass; coverage
// from a file (lcov, gcov's JSON or text, coverage.py's JSON).
#include <algorithm>
#include <ctime>
#include <mutex>
#include <thread>

#include <sys/stat.h>

#include "app.hpp"
#include "apptest.hpp"
#include "debugger.hpp"
#include "scripthooks.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "profile.hpp"
#include "profread.hpp"
#include "remarks.hpp"
#include "tests.hpp"
#include "vcpkgstate.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct App::CppWork {
    std::mutex mu;
    std::vector<std::function<void(App&)>> done;  // (mu) what the jobs finished leave for the main thread
    size_t running = 0;                           // (the main thread's) jobs started and not yet taken
    std::vector<std::jthread> threads;            // (last: they end before what they write to goes)
};

// A job on a worker; what it gives back is run on the main thread.
void App::cpp_job(std::function<std::function<void(App&)>(std::stop_token)> job) {
    if (!cpp_) cpp_ = std::make_shared<CppWork>();
    CppWork* w = cpp_.get();
    ++w->running;
    w->threads.emplace_back([w, job = std::move(job)](std::stop_token stop) {
        std::function<void(App&)> then = job(stop);
        {
            std::lock_guard lock(w->mu);
            w->done.push_back(then ? std::move(then) : [](App&) {});
        }
        post_wake(Wake::kCpp);
    });
}

void App::cpp_take() {
    if (!cpp_) return;
    std::vector<std::function<void(App&)>> done;
    {
        std::lock_guard lock(cpp_->mu);
        done.swap(cpp_->done);
    }
    cpp_->running -= std::min(cpp_->running, done.size());
    if (!cpp_->running) cpp_->threads.clear();  // (each has ended, or is about to)
    for (auto& f : done) f(*this);
    dirty_ = true;
}

bool App::cpp_busy() const { return cpp_ && cpp_->running > 0; }

// ---------------------------------------------------------------- optimisation remarks

// "Read the optimisation remarks…": the file in front, if it is one; else a
// folder chosen (the build folder to begin with), every .opt.yaml in it.
void App::remarks_pick() {
    if (const Doc* d = pane_->doc; d && d->ed.path.ends_with(".opt.yaml")) return remarks_open(d->ed.path);
    find_choose(kFindFolder, "Optimisation remarks in", build_root().empty() ? std::string() : build_root() + "/", [this](const std::string& path) {
        if (!path.empty()) remarks_open(path);
    });
}

// The remarks in a file, or in every .opt.yaml under a folder: what was
// not done, as problems (Builds::build_read); and every remark, as a table
// of them by pass (a TSV in blit's cache, whose Place column Enter goes to).
void App::remarks_open(const std::string& given) {
    if (is_remote(given)) return notify("Optimisation remarks are read from this machine");
    std::string path = full_path(given);
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    build_read(path);
    cpp_job([path](std::stop_token stop) -> std::function<void(App&)> {
        const std::vector<std::string> files = fs_kind(path) == 2 ? files_under(path, {".opt.yaml"}, 8, 5000) : std::vector<std::string>{path};
        std::vector<std::pair<std::string, Remark>> all;
        for (const std::string& f : files) {
            if (stop.stop_requested()) return {};
            std::string text, why;
            if (!fs_read_whole(f, &text, &why, 512ull << 20, stop) || !looks_like_remarks(text)) continue;
            const std::string target = remarks_target(f), dir = parent_of(f);
            for (Remark& r : parse_remarks(text, 200000 - std::min<size_t>(all.size(), 200000))) {
                // (A relative place from the folder of its file, or one above it, where it is.)
                if (!r.file.empty() && r.file[0] != '/') {
                    std::string at = dir;
                    for (int up = 0; up < 4; ++up) {
                        if (fs_kind(at + "/" + r.file) == 1) {
                            r.file = at + "/" + r.file;
                            break;
                        }
                        if (at == "/" || at.empty()) break;
                        at = parent_of(at);
                    }
                }
                all.emplace_back(target, std::move(r));
            }
        }
        if (all.empty()) return [path](App& a) { a.notify("No optimisation remarks in " + path + " (-fsave-optimization-record writes them)", 1); };
        const std::string base = path.substr(path.find_last_of('/') + 1);
        const std::string tsv = cache_dir() + "/remarks/" + base + " remarks.tsv";
        std::string err;
        if (!fs_mkdirs(parent_of(tsv), &err) || !fs_write(tsv, remarks_table(all), &err)) return [err](App& a) { a.notify("Cannot write the remarks' table: " + err, 1); };
        auto kept = std::make_shared<const std::vector<std::pair<std::string, Remark>>>(std::move(all));
        return [tsv, kept](App& a) {
            a.remarks_kept_ = kept;  // (the Inspector's: what the optimiser did with the symbol)
            a.table_open(tsv);
        };
    });
}

// ---------------------------------------------------------------- coverage from a file

void App::coverage_pick() {
    const std::string root = build_root();
    find_choose(kFindOpen, "Coverage (lcov, Cobertura, gcov's, coverage.py's)", root.empty() ? std::string() : root + "/", [this](const std::string& path) {
        if (!path.empty()) coverage_open(path);
    });
}

// A coverage file read (here, or another machine's), and shown as a run's
// with coverage is: the project's own files of it.
void App::coverage_open(const std::string& given) {
    const std::string path = is_remote(given) ? given : full_path(given);
    std::string root = build_root();
    if (root.empty()) root = parent_of(path);
    cpp_job([path, root](std::stop_token stop) -> std::function<void(App&)> {
        std::string text, why, kind;
        if (!fs_read_whole(path, &text, &why, 512ull << 20, stop)) return [path, why](App& a) { a.notify("Cannot read " + path + ": " + why, 1); };
        std::string host, there;
        const bool remote = split_remote(path, &host, &there);
        std::vector<std::pair<std::string, FileCoverage>> files = parse_coverage_file(text, parent_of(remote ? there : path), &kind);
        if (remote)
            for (auto& [p, c] : files)
                if (p.starts_with('/')) p = remote_path(host, p);
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (kind.empty()) return [name](App& a) { a.notify(name + " is not coverage blit reads (lcov, Cobertura's XML, gcov's JSON or text, coverage.py's JSON)", 1); };
        return [files = std::move(files), root, name, kind](App& a) mutable {
            size_t hit = 0, all = 0;
            for (const auto& [p, c] : files)
                if (p.starts_with(root + "/")) hit += c.hit.size(), all += c.hit.size() + c.missed.size();
            const size_t n = a.testing().take_coverage(std::move(files), root);
            a.notify(n ? name + " (" + kind + "): " + std::to_string(static_cast<int>(100.0 * static_cast<double>(hit) / static_cast<double>(std::max<size_t>(all, 1)) + 0.5)) +
                             "% of the lines in " + std::to_string(n) + (n == 1 ? " file" : " files")
                       : name + " (" + kind + ") has no coverage of " + root);
        };
    });
}

// ---------------------------------------------------------------- build times

// "Read the build's times…": a build folder (the project's, to begin with).
void App::build_times_pick() {
    find_choose(kFindFolder, "The build's times in", build_root().empty() ? std::string() : build_root() + "/", [this](const std::string& path) {
        if (!path.empty()) build_times_open(path);
    });
}

// Where a build's time went, as profiles in the Profile tab: every file's
// compile that Clang traced (-ftime-trace's .json beside each object), the
// files on lanes of their own, what each spent its time on (parsing which
// header, instantiating what, the optimiser's passes) as the flame graph;
// and ninja's steps (its .ninja_log), on lanes as they ran at once.
void App::build_times_open(const std::string& given) {
    if (is_remote(given)) return notify("A build's times are read from this machine");
    std::string dir = full_path(given);
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    notify("Reading the build's times\xE2\x80\xA6");
    cpp_job([dir](std::stop_token stop) -> std::function<void(App&)> {
        std::vector<std::shared_ptr<Profile>> made;
        auto traces = std::make_shared<Profile>();
        u64 files = 0;
        double from = 1e300, to = 0;
        for (const std::string& f : files_under(dir, {".json"}, 10, 20000)) {
            if (stop.stop_requested()) return {};
            std::string head, why;
            if (!fs_read_range(f, 0, 64, 64, &head, &why, stop) || head.find("\"traceEvents\"") == std::string::npos) continue;
            std::string text;
            if (!fs_read(f, &text, 256u << 20)) continue;
            std::string name = f.substr(dir.size() + 1);
            if (name.ends_with(".json")) name.resize(name.size() - 5);
            if (parse_time_trace(text, name, ++files, traces.get(), &why, &from, &to)) continue;
            --files;
        }
        if (files) {
            traces->seconds = to > from ? to - from : 0;
            traces->program = dir.substr(dir.find_last_of('/') + 1) + " (" + std::to_string(files) + " files compiled)";
            made.push_back(traces);
        }
        std::string log;
        if (fs_read(dir + "/.ninja_log", &log, 64u << 20)) {
            auto ninja = std::make_shared<Profile>();
            std::string why;
            if (parse_ninja_log(log, ninja.get(), &why)) {
                ninja->program = dir.substr(dir.find_last_of('/') + 1) + " (ninja's steps)";
                made.push_back(ninja);
            }
        }
        if (made.empty())
            return [dir](App& a) { a.notify("No build times in " + dir.substr(dir.find_last_of('/') + 1) + ": build with Clang's -ftime-trace, or with ninja"); };
        return [made](App& a) {
            for (const std::shared_ptr<Profile>& p : made) a.prof_take_profile(p);
        };
    });
}

// ---------------------------------------------------------------- Tracy

// "Capture with Tracy…": a program instrumented with Tracy and running here
// (listening, as its client does) captured for the seconds asked, kept in
// blit's cache (for Tracy's own window too), and its zones as a profile.
void App::tracy_capture_ask() {
    find_choose(kFindInput, "Seconds to capture with Tracy (the program running here)", "10", [this](const std::string& said) {
        const int seconds = std::atoi(said.c_str());
        if (seconds > 0) tracy_capture(seconds);
    });
}

void App::tracy_capture(int seconds) {
    const std::string folder = cache_dir() + "/tracy";
    std::string err;
    (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
    const std::time_t now = std::time(nullptr);
    char when[32];
    std::tm local{};
    ::localtime_r(&now, &local);
    std::strftime(when, sizeof when, "%Y-%m-%d-%H%M%S", &local);
    const std::string file = folder + "/capture-" + when + ".tracy";
    notify("Capturing with Tracy for " + std::to_string(seconds) + " s\xE2\x80\xA6");
    cpp_job([file, folder, seconds](std::stop_token) -> std::function<void(App&)> {
        std::string out;
        const std::string cmd = "tracy-capture -o " + sh_word(file) + " -f -a 127.0.0.1 -s " + std::to_string(seconds) + " >/dev/null 2>&1; [ -s " + sh_word(file) +
                                " ] && tracy-csvexport -u " + sh_word(file);
        if (!fs_run(folder, cmd, &out, (seconds + 60) * 1000) || out.empty())
            return [](App& a) { a.notify("Tracy captured nothing: is tracy-capture installed, and the program (built with TRACY_ENABLE) running here?"); };
        auto p = std::make_shared<Profile>();
        std::string why;
        if (!parse_tracy_csv(out, p.get(), &why)) return [why](App& a) { a.notify("Tracy's capture: " + why); };
        p->program = file.substr(file.find_last_of('/') + 1);
        return [p](App& a) { a.prof_take_profile(p); };
    });
}

// ---------------------------------------------------------------- crashes

// "Open a crash…": the system's record of a program that crashed, newest
// first. On a Mac, its crash reports (~/Library/Logs/DiagnosticReports,
// .ips), read as a problem at the crash with the crashed thread's frames
// under it. On Linux, systemd's cores (coredumpctl): the core written out
// and opened in the debugger with its program.
void App::crash_pick() {
#if defined(__APPLE__)
    const char* home = std::getenv("HOME");
    const std::string dir = std::string(home ? home : "") + "/Library/Logs/DiagnosticReports";
    std::vector<std::pair<std::string, std::string>> reports;  // (sort key: its name's date and time, then its name)
    for (const FsEntry& e : fs_list(dir)) {
        if (e.dir || !e.name.ends_with(".ips")) continue;
        // "count-2026-12-03-101112.ips": the program, and when.
        const size_t dash = e.name.find("-20");
        reports.emplace_back(dash == std::string::npos ? e.name : e.name.substr(dash + 1) + " " + e.name.substr(0, dash), e.name);
    }
    if (reports.empty()) return notify("No crash reports in " + dir);
    std::ranges::sort(reports, std::greater<>());
    std::vector<std::string> items;
    std::vector<std::string> paths;
    for (const auto& [key, name] : reports) {
        if (items.size() >= 200) break;
        const size_t dash = name.find("-20");
        items.push_back(dash == std::string::npos ? name : name.substr(0, dash) + "  " + name.substr(dash + 1, name.size() - dash - 5));
        paths.push_back(dir + "/" + name);
    }
    find_choose_item("Crash report", std::move(items), [this, paths](int i) {
        if (i >= 0 && static_cast<size_t>(i) < paths.size()) build_read(paths[static_cast<size_t>(i)]);
    });
#else
    // (coredumpctl asked on a worker: through a login shell, up to 10 s.)
    cpp_job([dir = default_workdir()](std::stop_token) -> std::function<void(App&)> {
        std::string out;
        const bool ok = fs_run(dir, "coredumpctl list --no-pager --json=short 2>/dev/null", &out, 10000) && !out.empty();
        return [ok, out = std::move(out)](App& a) { a.crash_cores(ok, out); };
    });
#endif
}

#if !defined(__APPLE__)
void App::crash_cores(bool listed, const std::string& out) {
    if (!listed) return notify("No cores: coredumpctl has none (or systemd-coredump does not keep them here)");
    json::Doc doc;
    if (!doc.parse(out) || !doc.root().is_array()) return notify("coredumpctl said what blit cannot read");
    struct Core {
        i64 pid = 0;
        std::string exe;
        u64 time = 0;
    };
    std::vector<Core> cores;
    for (const json::Value c : doc.root())
        if (c["corefile"].str() == "present") cores.push_back({c["pid"].integer(), std::string(c["exe"].str()), static_cast<u64>(c["time"].integer())});
    if (cores.empty()) return notify("No cores kept (coredumpctl lists crashes whose cores are gone)");
    std::ranges::sort(cores, [](const Core& a, const Core& b) { return a.time > b.time; });
    if (cores.size() > 200) cores.resize(200);
    std::vector<std::string> items;
    for (const Core& c : cores) {
        const std::time_t t = static_cast<std::time_t>(c.time / 1000000);
        char when[32];
        std::tm local{};
        ::localtime_r(&t, &local);
        std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &local);
        items.push_back(c.exe.substr(c.exe.find_last_of('/') + 1) + "  " + when + "  pid " + std::to_string(c.pid));
    }
    find_choose_item("Crash (its core)", std::move(items), [this, cores](int i) {
        if (i < 0 || static_cast<size_t>(i) >= cores.size()) return;
        const Core c = cores[static_cast<size_t>(i)];
        const std::string folder = cache_dir() + "/cores";
        std::string err;
        (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
        const std::string core = folder + "/core." + std::to_string(c.pid);
        notify("Writing out the core of " + c.exe.substr(c.exe.find_last_of('/') + 1) + "\xE2\x80\xA6");
        cpp_job([dir = default_workdir(), c, core](std::stop_token) -> std::function<void(App&)> {
            std::string said;
            const bool ok = fs_run(dir, "coredumpctl dump --no-pager -o " + sh_word(core) + " " + std::to_string(c.pid) + " >/dev/null 2>&1 && echo ok", &said, 120000) &&
                            said.starts_with("ok");
            if (!ok) return [](App& a) { a.notify("coredumpctl could not write the core out (it may need your group to read the journal's cores)"); };
            return [c, core](App& a) { a.dbg().debug_core(c.exe, core); };
        });
    });
}
#endif

// A file's time of change here, in seconds (0: none).
static i64 mtime_of(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) : 0;
}

// The program a command runs, by its file's name: behind KEY=VALUE, env,
// nice and the like ("nice -n 5 ./build/inventory 100" is "inventory").
static std::string run_program(std::string_view cmd) {
    static constexpr std::string_view kWrappers[] = {"env", "nice", "nohup", "timeout", "stdbuf", "taskset", "chrt", "ionice", "time", "caffeinate", "exec"};
    bool after_wrapper = false;
    while (!cmd.empty()) {
        while (!cmd.empty() && cmd.front() == ' ') cmd.remove_prefix(1);
        size_t end = 0;
        char quote = 0;
        while (end < cmd.size() && (quote || cmd[end] != ' ')) {
            if (cmd[end] == '"' || cmd[end] == '\'') quote = quote == cmd[end] ? 0 : quote ? quote : cmd[end];
            ++end;
        }
        std::string word(cmd.substr(0, end));
        cmd.remove_prefix(end);
        std::erase(word, '"');
        std::erase(word, '\'');
        if (word.empty()) continue;
        if (word.find('=') != std::string::npos && word.find('/') == std::string::npos) continue;
        if (after_wrapper && (word.front() == '-' || std::isdigit(static_cast<unsigned char>(word.front())))) continue;
        const std::string base = word.substr(word.find_last_of('/') + 1);
        if (std::ranges::find(kWrappers, std::string_view(base)) != std::end(kWrappers)) {
            after_wrapper = true;
            continue;
        }
        return base;
    }
    return {};
}

// A run that crashed (SIGSEGV, SIGABRT...): its core, where the system
// kept one (systemd's coredumpctl, a core file in the folder it ran in,
// the Mac's /cores), offered to debug; on a Mac, else its crash report.
void App::run_crashed(const std::string& cmd, const std::string& dir, const std::string& how, i64 started_at) {
    if (is_remote(dir)) return;
    const std::string program = run_program(cmd);
    if (program.empty()) return;
    cpp_job([program, dir, how, started_at](std::stop_token) -> std::function<void(App&)> {
        // (The system writes the core as the program dies: a moment for it.)
        for (int tries = 0; tries < 10; ++tries) {
#if defined(__APPLE__)
            for (const FsEntry& e : fs_list("/cores"))
                if (!e.dir && e.name.starts_with("core.") && mtime_of("/cores/" + e.name) >= started_at)
                    return [program, how, core = "/cores/" + e.name](App& a) {
                        a.notify_act(program + " crashed (" + how + "), core dumped: " + core, kWarn, "Debug the core", [&a, program, core] { a.dbg().debug_core(program, core); });
                    };
            const char* home = std::getenv("HOME");
            const std::string reports = std::string(home ? home : "") + "/Library/Logs/DiagnosticReports";
            for (const FsEntry& e : fs_list(reports))
                if (!e.dir && e.name.ends_with(".ips") && e.name.starts_with(program + "-") && mtime_of(reports + "/" + e.name) >= started_at)
                    return [program, how, path = reports + "/" + e.name](App& a) {
                        a.notify_act(program + " crashed (" + how + ")", kWarn, "Open the crash report", [&a, path] { a.build_read(path); });
                    };
#else
            std::string out;
            if (fs_run(dir, "coredumpctl list --no-pager --json=short -S @" + std::to_string(started_at) + " 2>/dev/null", &out, 10000) && !out.empty()) {
                json::Doc doc;
                if (doc.parse(out) && doc.root().is_array()) {
                    i64 pid = 0;
                    std::string exe;
                    for (const json::Value c : doc.root()) {
                        const std::string e(c["exe"].str());
                        if (c["corefile"].str() == "present" && e.substr(e.find_last_of('/') + 1) == program) pid = c["pid"].integer(), exe = e;
                    }
                    if (pid)
                        return [program, how, pid, exe](App& a) {
                            a.notify_act(program + " crashed (" + how + "), core dumped (coredumpctl, pid " + std::to_string(pid) + ")", kWarn, "Debug the core", [&a, pid, exe] {
                                const std::string folder = cache_dir() + "/cores";
                                std::string err;
                                (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
                                const std::string core = folder + "/core." + std::to_string(pid);
                                a.notify("Writing out the core of " + exe.substr(exe.find_last_of('/') + 1) + "\xE2\x80\xA6");
                                a.cpp_job([dir = a.default_workdir(), pid, exe, core](std::stop_token) -> std::function<void(App&)> {
                                    std::string said;
                                    const bool ok = fs_run(dir, "coredumpctl dump --no-pager -o " + sh_word(core) + " " + std::to_string(pid) + " >/dev/null 2>&1 && echo ok", &said, 120000) &&
                                                    said.starts_with("ok");
                                    if (!ok) return [](App& b) { b.notify("coredumpctl could not write the core out (it may need your group to read the journal's cores)"); };
                                    return [exe, core](App& b) { b.dbg().debug_core(exe, core); };
                                });
                            });
                        };
                }
            }
#endif
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && (e.name == "core" || (e.name.starts_with("core.") && std::isdigit(static_cast<unsigned char>(e.name[5])))) && mtime_of(dir + "/" + e.name) >= started_at)
                    return [program, how, dir, core = dir + "/" + e.name](App& a) {
                        a.notify_act(program + " crashed (" + how + "), core dumped: " + core, kWarn, "Debug the core", [&a, program, dir, core] {
                            a.dbg().debug_core(fs_kind(dir + "/" + program) == 1 ? dir + "/" + program : program, core);
                        });
                    };
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        }
        return {};
    });
}

// ---------------------------------------------------------------- vcpkg

namespace {

// A folder's own and its build folders' vcpkg_installed (manifest mode puts
// it in the build folder; VCPKG_INSTALLED_DIR, often the source folder).
std::vector<std::string> vcpkg_status_files(const std::string& root) {
    std::vector<std::string> out;
    auto look = [&](const std::string& dir) {
        if (const std::string s = dir + "/vcpkg_installed/vcpkg/status"; fs_kind(s) == 1) out.push_back(s);
    };
    look(root);
    for (const FsEntry& e : fs_list(root)) {
        if (!e.dir || !(e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out")) continue;
        look(root + "/" + e.name);
        for (const FsEntry& in : fs_list(root + "/" + e.name))
            if (in.dir && in.name != "vcpkg_installed") look(root + "/" + e.name + "/" + in.name);
    }
    return out;
}

// $env{NAME} and ${sourceDir} in a preset's path, as this machine has them.
std::string preset_path(std::string p) {
    for (size_t at; (at = p.find("$env{")) != std::string::npos;) {
        const size_t end = p.find('}', at);
        if (end == std::string::npos) break;
        const char* v = std::getenv(p.substr(at + 5, end - at - 5).c_str());
        p.replace(at, end + 1 - at, v ? v : "");
    }
    return p;
}

}  // namespace

// "Show vcpkg's state": what vcpkg.json asks for beside what each build
// folder has installed, for each triplet, as a table.
void App::vcpkg_state_open(const std::string& given) {
    if (given.empty()) return notify("No folder open", 1);
    const std::string root = is_remote(given) ? given : full_path(given);
    cpp_job([root](std::stop_token) -> std::function<void(App&)> {
        std::string manifest;
        const bool has = fs_read(root + "/vcpkg.json", &manifest);
        std::vector<VcpkgInstalled> installed;
        for (const std::string& f : vcpkg_status_files(root)) {
            std::string text;
            if (!fs_read(f, &text, 64u << 20)) continue;
            for (VcpkgInstalled& i : vcpkg_status(text))
                if (std::ranges::none_of(installed, [&](const VcpkgInstalled& o) { return o.port == i.port && o.triplet == i.triplet; })) installed.push_back(std::move(i));
        }
        if (!has && installed.empty()) return [root](App& a) { a.notify("No vcpkg here: no vcpkg.json in " + root + ", nothing installed in its build folders", 1); };
        const std::string base = root.substr(root.find_last_of('/') + 1);
        const std::string tsv = cache_dir() + "/vcpkg/" + base + " vcpkg.tsv";
        std::string err;
        if (!fs_mkdirs(parent_of(tsv), &err) || !fs_write(tsv, vcpkg_state_tsv(manifest, installed), &err)) return [err](App& a) { a.notify("Cannot write vcpkg's table: " + err, 1); };
        return [tsv](App& a) { a.table_open(tsv); };
    });
}

// "Chain-load a preset's toolchain through vcpkg…": the configure presets
// with a toolchain of their own (a cross one), one chosen.
void App::vcpkg_chain_pick() {
    const std::string root = build_root();
    if (root.empty()) return notify("No folder open", 1);
    std::vector<std::string> names, items;
    for (const std::string& n : cmake_preset_names(root)) {
        const std::string tc = cmake_preset_toolchain(root, n);
        if (tc.empty() || tc.ends_with("vcpkg.cmake")) continue;
        names.push_back(n);
        items.push_back(n + "  \xC2\xB7 " + tc.substr(tc.find_last_of('/') + 1));
    }
    if (names.empty()) return notify("No preset here has a toolchain of its own to chain-load (toolchainFile)", 1);
    find_choose_item("Chain-load through vcpkg", std::move(items), [this, root, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) vcpkg_chain(root, names[static_cast<size_t>(i)]);
    });
}

// A preset of the user's (CMakeUserPresets.json) that is the one chosen
// with vcpkg's toolchain in front: vcpkg loads the preset's own after it,
// and builds the libraries for the triplet the toolchain says.
void App::vcpkg_chain(const std::string& given, const std::string& preset) {
    const std::string root = is_remote(given) ? given : full_path(given);
    const std::string tc = preset_path(cmake_preset_toolchain(root, preset));
    if (tc.empty()) return notify("The preset " + preset + " has no toolchain file of its own", 1);
    std::string text, why;
    if (!fs_read(tc, &text)) return notify("Cannot read its toolchain, " + tc, 1);
    const std::string triplet = vcpkg_triplet_for(text, &why);
    if (triplet.empty()) return notify("Not chain-loaded: " + why, 1);
    const std::string file = root + "/CMakeUserPresets.json";
    std::string user;
    fs_read(file, &user);
    const std::string made = vcpkg_chain_preset(user, preset, tc, triplet, &why);
    if (made.empty()) return notify("Not chain-loaded: " + why, 1);
    std::string err;
    if (!fs_write(file, made, &err)) return notify("Cannot write " + file + ": " + err, 1);
    build_changed();  // (its Configure task)
    notify("The preset " + preset + "-vcpkg (in CMakeUserPresets.json) is " + preset + " with vcpkg's libraries for " + triplet +
           (std::getenv("VCPKG_ROOT") ? std::string() : ": VCPKG_ROOT says where vcpkg is, and is not set here"));
}

}  // namespace blit
