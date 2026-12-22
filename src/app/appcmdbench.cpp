// "Benchmark commands…" (cmdbench.hpp): the commands asked for one after
// another, timed by blit --bench-commands as a task in the build's
// terminal ("Stop the build" stops it, the status bar says how far it has
// got), and as it ends its results kept with the project's others, by commit
// (appbenchres.cpp), and shown as a page: the order, the outliers and the
// noise, and what changed since the commits before.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <functional>

#include "appcmdbench.hpp"
#include "appvariant.hpp"
#include "build.hpp"
#include "cmdbench.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "shell.hpp"
#include "trust.hpp"

namespace blit {

namespace {

constexpr size_t kLookedAt = 200;  // the results files read for the commits before
constexpr const char* kNoneKept = "No benchmark of commands is kept for this project yet: \"Benchmark commands\xE2\x80\xA6\" makes one";

// The commands' results kept for a project, newest first (a worker's call).
// Those of other tools that time no commands are passed over.
std::vector<CmdBenchKept> kept_results(const std::string& root, size_t most) {
    const std::string dir = project_state(root, "bench");
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.ends_with(".json")) names.push_back(e.name);
    std::ranges::sort(names, std::greater<>());
    if (names.size() > kLookedAt) names.resize(kLookedAt);
    std::vector<CmdBenchKept> out;
    for (const std::string& name : names) {
        CmdBenchKept k;
        std::string text, meta;
        if (!cmdbench_kept_name(name, &k) || !fs_read(dir + "/" + name, &text, 8u << 20) || !cmdbench_read(text, &k.bench)) continue;
        if (fs_read(dir + "/" + name.substr(0, name.size() - 5) + ".meta", &meta))
            if (const size_t at = meta.find("\npower "); at != std::string::npos) k.power = meta.substr(at + 7, meta.find('\n', at + 7) - at - 7);
        out.push_back(std::move(k));
        if (out.size() == most) break;
    }
    return out;
}

struct Shown {
    std::string page, said;
    bool slower = false;
};

// The newest results as a page, against those before them.
Shown newest_shown(const std::string& root) {
    std::vector<CmdBenchKept> kept = kept_results(root, kLookedAt);
    Shown s;
    if (kept.empty()) return s;
    const CmdBenchKept now = std::move(kept.front());
    kept.erase(kept.begin());
    s.page = cmdbench_report(now, kept);
    s.said = "Benchmark: " + cmdbench_headline(now, kept, &s.slower);
    return s;
}

}  // namespace

struct CmdBenchFeature::Going {
    std::string root, name, out;
    BenchAt at;
};

CmdBenchFeature::CmdBenchFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}

CmdBenchFeature::~CmdBenchFeature() = default;

// The folder the commands run in; false (and said) where they cannot be timed.
bool CmdBenchFeature::root(std::string* dir) {
    const std::string* open = workspace_.open_folder();
    *dir = open ? *open : workspace_.default_workdir();
    if (!is_remote(*dir)) return true;
    status_.notify("Commands are timed on this machine only: the project is on another", 1);
    return false;
}

void CmdBenchFeature::ask() {
    if (std::string dir; root(&dir)) ask_next({});
}

void CmdBenchFeature::ask_next(std::vector<std::string> commands) {
    const std::string prompt = commands.empty() ? "Benchmark a command" : "Against (Enter alone: start)";
    status_.ask(prompt, {}, [this, commands](const std::string& typed) mutable {
        const bool none = typed.find_first_not_of(" \t") == std::string::npos;
        if (none && commands.empty()) return;
        if (!none) {
            commands.push_back(typed);
            return ask_next(std::move(commands));
        }
        if (std::string dir; root(&dir)) start(dir, std::move(commands));
    });
}

void CmdBenchFeature::again() {
    std::string dir;
    if (!root(&dir)) return;
    tasks_.job([this, dir](std::stop_token) -> std::function<void()> {
        std::vector<CmdBenchKept> kept = kept_results(dir, 1);
        std::vector<std::string> commands;
        if (!kept.empty())
            for (CmdTimes& c : kept.front().bench.commands) commands.push_back(std::move(c.command));
        return [this, dir, commands = std::move(commands)] {
            if (commands.empty()) return status_.notify(kNoneKept);
            // (Results kept inside a folder that is not trusted may have come with it: what they would run is asked about.)
            if (project_state(dir, "bench").starts_with(dir + "/") && folder_held_back(dir)) {
                std::string what = "This folder is not trusted, and its benchmark results name the commands. Run them?\n";
                for (const std::string& c : commands) what += "\n" + c;
                if (!status_.confirm(what, "Run them", "Cancel", false)) return;
            }
            start(dir, commands);
        };
    });
}

void CmdBenchFeature::show_last() {
    std::string dir;
    if (!root(&dir)) return;
    tasks_.job([this, dir](std::stop_token) -> std::function<void()> {
        return [this, dir, s = newest_shown(dir)] {
            if (s.page.empty()) return status_.notify(kNoneKept);
            show(dir, s.page);
        };
    });
}

// The page, a file beside the results it is made of (made anew each time).
void CmdBenchFeature::show(const std::string& root, const std::string& page) {
    const std::string dir = project_state(root, "bench"), path = dir + "/benchmark.md";
    std::string err;
    if (!fs_write(path, page, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    panels_.open_report(path, &page);
}

void CmdBenchFeature::start(const std::string& root, std::vector<std::string> commands) {
    if (build_.build_live()) status_.notify("Another task is still running: its work will show in the benchmark's times", 1);
    const Config& c = workspace_.config();
    CmdBenchPlan plan{std::move(commands), static_cast<u32>(c.bench_warmup), static_cast<u32>(c.bench_runs), c.bench_seconds, {}};
    const std::string dir = cache_dir() + "/bench";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
    plan.out = dir + "/commands-" + std::to_string(::getpid()) + "-" + std::to_string(++started_) + ".json";
    // (The commit is the one checked out as it starts: a long run may see another.)
    tasks_.job([this, root, plan = std::move(plan)](std::stop_token) -> std::function<void()> {
        return [this, root, plan, at = VariantFeature::bench_at(root)] {
            BuildTask t;
            t.name = "Benchmark: " + plan.commands.front().substr(0, 60) + (plan.commands.size() > 1 ? " and " + std::to_string(plan.commands.size() - 1) + " more" : "");
            t.cmd = sh_word(program_path()) + " --bench-commands " + sh_join(cmdbench_argv(plan));
            t.problems = {"none"};
            t.lasting = true;  // (a tab of its own: it ends no other task, and none started meanwhile ends it)
            going_.push_back({root, t.name, plan.out, at});
            build_.run_task(root, t.cmd, t);
        };
    });
}

bool CmdBenchFeature::ended(const std::string& dir, const std::string& name, const std::string& cmd) {
    const auto it = std::ranges::find_if(going_, [&](const Going& g) { return g.root == dir && g.name == name && cmd.find(g.out) != std::string::npos; });
    if (it == going_.end()) return false;
    const Going g = std::move(*it);
    going_.erase(it);
    tasks_.job([this, g](std::stop_token) -> std::function<void()> {
        std::string text, kept_as, err;
        CmdBench b;
        const bool read = fs_read(g.out, &text) && cmdbench_read(text, &b);
        std::remove(g.out.c_str());
        if (!read) return [this] { status_.notify("The benchmark's results could not be read", 1); };
        if (!VariantFeature::bench_store(g.root, "Benchmark commands", text, ".json", g.at, {}, &kept_as, &err)) return [this, err] { status_.notify(err, 1); };
        // (Its numbers kept at the commit too, for "What changed since the last commit".)
        std::vector<FeedMetric> numbers;
        for (const CmdTimes& c : b.commands) numbers.push_back({"bench: " + c.command, cmdbench_stats(c.times).median, "s"});
        feed_keep_metrics(g.root, numbers);
        return [this, dir = g.root, s = newest_shown(g.root)] {
            show(dir, s.page);
            status_.notify(s.said, s.slower ? 1 : 0);
        };
    });
    return true;
}

}  // namespace blit
