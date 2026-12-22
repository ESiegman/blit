// "Find what makes the build slow" (appslowbuild.hpp): the project's last
// Ninja build read on a worker, by Ninja's own log and tools and by Clang's
// traces where the build wrote them (slowbuild.hpp works it out), the page
// shown at once; then its headers timed with the build's own commands, and
// what a precompiled header and a unity build of each large target would
// save measured the same way, and the page made again. At most about a
// minute of it, one compile at a time, so that the times are true.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <list>
#include <memory>
#include <mutex>

#include "appslowbuild.hpp"
#include "blitstate.hpp"
#include "buildkeep.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "slowbuild.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

constexpr const char* kTitle = "What makes the build slow";
constexpr double kSeconds = 75;       // the timing's, in all
constexpr int kRunMs = 60'000;        // one compile's, at most
constexpr double kTraceSeconds = 30;  // reading Clang's traces

double seconds_since(u64 ns) { return static_cast<double>(now_ns() - ns) * 1e-9; }

i64 modified(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) : 0;
}

std::string program_in_path(const char* name) {
    const char* path = std::getenv("PATH");
    const std::string_view p = path ? path : "";
    for (size_t at = 0; at < p.size();) {
        const size_t end = std::min(p.find(':', at), p.size());
        std::string full = std::string(p.substr(at, end - at)) + "/" + name;
        if (end > at && fs_kind(full) == 1) return full;
        at = end + 1;
    }
    return {};
}

// The Ninja a build folder is built with: CMake's own choice, else one on the PATH.
std::string ninja_of(const std::string& dir) {
    std::string cache;
    if (fs_read(dir + "/CMakeCache.txt", &cache)) {
        constexpr std::string_view kKey = "\nCMAKE_MAKE_PROGRAM:FILEPATH=";
        if (const size_t at = cache.find(kKey); at != std::string::npos) {
            const size_t from = at + kKey.size();
            const std::string p = cache.substr(from, cache.find('\n', from) - from);
            if (p.find("ninja") != std::string::npos && fs_kind(p) == 1) return p;
        }
    }
    for (const char* n : {"ninja", "ninja-build", "samu"})
        if (std::string p = program_in_path(n); !p.empty()) return p;
    return {};
}

// One of Ninja's tools run in the build folder (-n: Ninja writes nothing
// there, not even its log put in order), for all of `names`, as many at a
// time as a command line takes. Each part of what it says to `take`.
bool ninja_tool(const std::string& ninja, const std::string& dir, const std::vector<std::string>& tool, const std::vector<std::string>& names, std::stop_token stop,
                const std::function<void(std::string)>& take) {
    size_t i = 0;
    do {
        ProcessSpec s;
        s.argv = {ninja, "-n", "-t"};
        s.argv.insert(s.argv.end(), tool.begin(), tool.end());
        s.cwd = dir;
        for (size_t bytes = 0, n = 0; i < names.size() && bytes < 100'000 && n < 300; ++n) bytes += names[i].size() + 1, s.argv.push_back(names[i++]);
        std::string out;
        if (process_run(std::move(s), &out, kRunMs, stop) != 0) return false;
        take(std::move(out));
    } while (i < names.size());
    return true;
}

// All that is known without timing anything.
std::shared_ptr<SlowBuild> look(const std::string& root, const std::string& dir, std::stop_token stop) {
    auto b = std::make_shared<SlowBuild>();
    b->root = root, b->dir = dir;
    std::string log;
    if (!fs_read(dir + "/.ninja_log", &log, 64u << 20)) return b;
    b->steps = ninja_log_read(log);
    if (b->steps.empty()) return b;
    b->system = fs_kind(dir + "/CMakeCache.txt") == 1 ? "cmake" : fs_kind(dir + "/meson-private") == 2 ? "meson" : "";

    const std::string ninja = ninja_of(dir);
    if (ninja.empty()) b->notes.emplace_back("`ninja` is not on the PATH: without it, what waits for what and which headers each file reads are not known.");
    std::map<std::string, std::string> targets;
    if (!ninja.empty() && !ninja_tool(ninja, dir, {"targets", "all"}, {}, stop, [&](std::string t) { targets = ninja_targets_read(t); }))
        b->notes.emplace_back("Ninja could not read the build's `build.ninja`.");

    // The graph: each step of the last build, then the phony targets they
    // are made from, and those they are.
    std::map<std::string, std::vector<std::string>> inputs;
    std::vector<std::string> ask;
    for (const NinjaStep& s : b->steps)
        if (s.last && targets.contains(s.outs[0])) ask.push_back(s.outs[0]);
    while (!ask.empty()) {
        std::set<std::string> more;
        const bool ok = ninja_tool(ninja, dir, {"query"}, ask, stop, [&](const std::string& t) {
            for (auto& [out, in] : ninja_query_read(t)) {
                for (const std::string& i : in)
                    if (const auto it = targets.find(i); it != targets.end() && it->second == "phony") more.insert(i);
                inputs[out] = std::move(in);
            }
        });
        if (!ok) break;
        b->graph = true;
        ask.clear();
        for (const std::string& m : more)
            if (!inputs.contains(m)) ask.push_back(m);
    }
    b->path = build_path(b->steps, inputs);

    // The compiles: their commands, and the files each read.
    std::string commands;
    if (!ninja.empty()) (void)ninja_tool(ninja, dir, {"compdb"}, {}, stop, [&](std::string t) { commands = std::move(t); });
    if (commands.empty()) (void)fs_read(dir + "/compile_commands.json", &commands, 256u << 20);
    std::vector<std::string> objects;
    for (const NinjaStep& s : b->steps)
        if (ninja_step_kind(s.outs[0]) == "compile" && targets.contains(s.outs[0])) objects.push_back(s.outs[0]);
    std::list<std::string> texts;
    std::map<std::string_view, std::vector<std::string_view>> deps;
    if (!objects.empty())
        (void)ninja_tool(ninja, dir, {"deps"}, objects, stop, [&](std::string t) {
            texts.push_back(std::move(t));
            ninja_deps_read(texts.back(), &deps);
        });
    b->units = slow_units(commands, b->steps, deps, dir, &b->files);
    if (!b->units.empty() && b->files.empty()) b->notes.emplace_back("Ninja has no record of the headers each file reads (its rules set no `deps = gcc`), so no header can be blamed.");
    b->uses = header_uses(b->units, root, [](const std::string& path, std::string* text) { return fs_read(path, text, 8u << 20); });

    // Clang's traces: a .json beside each object, if it is of that compile.
    const u64 began = now_ns();
    for (const SlowUnit& u : b->units) {
        if (stop.stop_requested() || seconds_since(began) > kTraceSeconds) break;
        const std::string object = (std::filesystem::path(dir) / u.out).string(), json = std::filesystem::path(object).replace_extension(".json").string();
        const i64 made = modified(json);
        if (!made || made + static_cast<i64>(u.seconds) + 5 < modified(object)) continue;
        std::string text;
        TraceCompile t;
        if (fs_read(json, &text, 256u << 20) && trace_compile_read(text, u.dir, &t)) b->traces[u.out] = std::move(t);
    }
    (void)slow_headers_traced(b.get());

    // The times of earlier commits; this build's with them, unless HEAD has moved since it.
    if (git_head_read(root).moved <= modified(dir + "/.ninja_log")) compile_times_keep(root, dir);
    if (const std::shared_ptr<StateDb> db = project_state_db(root)) b->growth = compile_growth(compile_times_of(*db, dir));
    return b;
}

// The compiler timed with the build's own commands, on files of a folder
// of its own in blit's cache.
class CompilerTimer final : public SlowTimer {
public:
    CompilerTimer(std::stop_token stop, std::function<void(const std::string&)> say) : stop_(std::move(stop)), say_(std::move(say)), began_(now_ns()) {
        std::string err;
        dir_ = cache_dir() + "/slowbuild";
        if (!fs_mkdirs(dir_, &err)) return;
        dir_ += "/XXXXXX";
        if (!::mkdtemp(dir_.data())) return;
        ok_ = true;
    }
    ~CompilerTimer() override {
        std::error_code ec;
        if (ok_) std::filesystem::remove_all(dir_, ec);
    }
    CompilerTimer(const CompilerTimer&) = delete;
    CompilerTimer& operator=(const CompilerTimer&) = delete;

    double read(const SlowUnit& like, const std::vector<std::string>& includes) override {
        const std::string probe = dir_ + "/probe" + probe_ext(like.source);
        if (!lines(probe, includes)) return -1;
        std::vector<std::string> argv = words(like);
        argv.insert(argv.end(), {"-fsyntax-only", probe});
        return run(std::move(argv), like.dir);
    }

    bool precompiled(const SlowUnit& like, const std::vector<std::string>& includes, double* make, double* load, std::string* why) override {
        std::vector<std::string> argv = words(like);
        const PchWay* way = argv.empty() ? nullptr : way_of(argv[0]);
        if (!way) return false;
        const std::string ext = probe_ext(like.source), header = dir_ + "/pch.h", made = header + std::string(way->suffix), probe = dir_ + "/empty" + ext;
        const char* language = ext == ".c" ? "c-header" : ext == ".m" ? "objective-c-header" : ext == ".mm" ? "objective-c++-header" : "c++-header";
        if (!lines(header, includes) || !lines(probe, {})) return false;
        std::vector<std::string> making = argv;
        making.insert(making.end(), {"-c", "-x", language, header, "-o", made});  // (-c: GCC on a Mac links what it made without it)
        std::string said;
        *make = run(std::move(making), like.dir, &said);
        if (*make < 0) return *why = compiler_said(said), false;
        // (Where the header is what is named, it is made one that does not
        // compile: a compiler that would read it, not what was made, fails.)
        std::string err;
        if (!way->use_made && !fs_write(header, "#error " + std::string(kPchNotUsed) + "\n", &err)) return false;
        argv.insert(argv.end(), {std::string(way->use), way->use_made ? made : header, "-fsyntax-only", probe});
        const double one = run(argv, like.dir), two = run(argv, like.dir);
        *load = std::min(one, two);
        if (*load < 0) {  // (asked again with its warnings on: GCC says why in one)
            std::erase(argv, "-w");
            argv.emplace_back("-Winvalid-pch");
            (void)run(argv, like.dir, &said);
            *why = compiler_said(said);
        }
        std::error_code ec;
        std::filesystem::remove(made, ec);
        return *load >= 0;
    }

    bool enough(double share) override { return !ok_ || stop_.stop_requested() || seconds_since(began_) > kSeconds * share; }

    void doing(const std::string& what) override {
        if (said_ && seconds_since(said_) < 4) return;
        said_ = now_ns();
        say_("Timing " + what + "\xE2\x80\xA6");
    }

    // The compiler of the first unit, in words: "GCC (g++-16)".
    std::string name(const SlowUnit& u) {
        const std::vector<std::string> w = words(u);
        if (w.empty()) return {};
        const PchWay* way = way_of(w[0]);
        const std::string leaf = w[0].substr(w[0].find_last_of('/') + 1);
        return way ? std::string(way->compiler) + " (`" + leaf + "`)" : "`" + leaf + "`";
    }

private:
    static std::vector<std::string> words(const SlowUnit& u) {
        std::string source, out;
        (void)compile_words(u.words, &source, &out);
        return probe_words(u.words, source);
    }
    bool lines(const std::string& path, const std::vector<std::string>& includes) {
        std::string text, err;
        for (const std::string& i : includes) text += "#include " + i + "\n";
        return ok_ && fs_write(path, text, &err);
    }
    double run(std::vector<std::string> argv, const std::string& cwd, std::string* said = nullptr) {
        if (stop_.stop_requested()) return -1;
        ProcessSpec s;
        s.argv = std::move(argv);
        s.cwd = cwd;
        s.group = true;
        std::string out;  // (read to its end, which comes the moment the compiler ends)
        const u64 t0 = now_ns();
        if (said) s.err = Stdio::kOut;
        const int status = process_run(std::move(s), said ? said : &out, kRunMs, stop_);
        return status == 0 ? seconds_since(t0) : -1;
    }
    const PchWay* way_of(const std::string& program) {
        const auto [it, fresh] = ways_.try_emplace(program, nullptr);
        if (fresh && !(it->second = pch_way(program, {}))) {
            ProcessSpec s;
            s.argv = {program, "--version"};
            std::string out;
            if (process_run(std::move(s), &out, 5000, stop_) == 0) it->second = pch_way(program, out);
        }
        return it->second;
    }

    std::stop_token stop_;
    std::function<void(const std::string&)> say_;
    u64 began_ = 0, said_ = 0;
    std::string dir_;
    bool ok_ = false;
    std::map<std::string, const PchWay*> ways_;
};

}  // namespace

void SlowBuildFeature::show(const std::string& dir) {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("What makes the build slow: open a project folder first");
    if (is_remote(root)) return status_.notify("A build's times are read from this machine");
    if (busy_) return status_.notify("The build's headers are still being timed");
    busy_ = true;
    status_.notify("Reading the build's times\xE2\x80\xA6");
    tasks_.job([this, root, dir](std::stop_token stop) -> std::function<void()> {
        MainQueue& queue = tasks_.main_queue();
        const auto over = [&](const std::string& why) {
            queue.post([this, why] {
                busy_ = false;
                status_.notify(why);
            });
            return std::function<void()>{};
        };
        const std::vector<std::string> dirs = ninja_build_dirs(dir.empty() ? root : dir);
        if (dirs.empty() && !dir.empty()) return over("No build by Ninja in " + dir + ": build it with Ninja first (CMake's -G Ninja, or Meson)");
        if (dirs.empty()) {  // (built beside the project, or not by Ninja)
            queue.post([this, root] {
                busy_ = false;
                status_.unnotify("Reading the build's times\xE2\x80\xA6");
                status_.ask_folder("No build by Ninja in " + root.substr(root.find_last_of('/') + 1) + ". Its build folder", parent_of(root) + "/", [this](const std::string& path) {
                    std::string at = path.empty() ? path : full_path(path);
                    while (at.size() > 1 && at.back() == '/') at.pop_back();
                    if (!at.empty()) show(at);
                });
            });
            return {};
        }
        const std::shared_ptr<SlowBuild> b = look(root, dirs[0], stop);
        if (stop.stop_requested()) return {};
        if (b->steps.empty()) return over("Ninja's log in " + dirs[0] + " has no steps in it");
        queue.post([this, page = slow_build_markdown(*b, static_cast<i64>(std::time(nullptr)))]() mutable {
            status_.unnotify("Reading the build's times\xE2\x80\xA6");
            panels_.open_page(kTitle, std::move(page));
        });
        {
            CompilerTimer timer(stop, [&](const std::string& what) {
                queue.post([this, what] {
                    if (!said_.empty()) status_.unnotify(said_);
                    status_.notify(said_ = what);
                });
            });
            if (!b->units.empty()) {
                b->compiler = timer.name(b->units[0]);
                slow_build_time(b.get(), timer);
            }
        }
        b->timed = true;
        if (stop.stop_requested()) return {};
        queue.post([this, page = slow_build_markdown(*b, static_cast<i64>(std::time(nullptr)))]() mutable {
            busy_ = false;
            if (!said_.empty()) status_.unnotify(said_);
            said_.clear();
            pages_.docs_replace(kTitle, std::move(page));
        });
        return {};
    });
}

}  // namespace blit
