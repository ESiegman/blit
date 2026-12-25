// "Find races between the CPU and the GPU": the run's files (gpurace.hpp)
// written into its folder in the project's state, on the project's machine,
// their script run in a terminal tab, and as it ends the checker's report
// read into the Problems tab and a page.
#include <unistd.h>

#include <algorithm>
#include <utility>

#include "appgpurace.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "gpurace.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostRead = 64u << 20;

std::string there(const std::string& path) {  // (as its own machine has it)
    std::string host, p;
    return split_remote(path, &host, &p) ? p : path;
}

const GpuRaceChecker& checker_of(const std::string& id) {
    for (const GpuRaceChecker& c : gpu_race_checkers())
        if (id == c.id) return c;
    return gpu_race_checkers().front();
}

}  // namespace

// The project, the program and the run's folder, as blit names them.
struct GpuRaceFeature::Where {
    std::string root, dir, program, args, cwd;
};

GpuRaceFeature::GpuRaceFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
GpuRaceFeature::~GpuRaceFeature() = default;

void GpuRaceFeature::work(const std::string& root, std::function<std::function<void()>()> job) {
    const auto run = [job = std::move(job), here = std::weak_ptr<bool>(here_)](std::stop_token) -> std::function<void()> {
        return [here, then = job()] {
            if (here.lock()) then();
        };
    };
    if (!is_remote(root) || !tasks_.remote_errand(run)) tasks_.job(run);
}

void GpuRaceFeature::find(bool choose) {
    if (busy_) return status_.notify("A check for races between the CPU and the GPU is running: its terminal tab shows it");
    if (!choose) return begin(gpu_race_checkers().front().id);
    std::vector<std::string> rows;
    for (const GpuRaceChecker& c : gpu_race_checkers()) rows.push_back(std::string(c.name) + "  \xC2\xB7 " + c.tells);
    status_.choose("Find races between the CPU and the GPU with", std::move(rows), [this](int i) {
        if (i >= 0) begin(gpu_race_checkers()[static_cast<size_t>(i)].id);
    });
}

void GpuRaceFeature::begin(const std::string& checker) {
    Where w;
    build_.debug_target(&w.program, &w.args, &w.cwd);
    w.args = sh_join(command_words(w.args));  // (the words F5 gives it, for sh)
    if (w.program.empty() || w.program.starts_with("-m ") || w.program.ends_with(".py")) w.program = build_.build_program(), w.args.clear(), w.cwd.clear();
    if (w.program.empty()) return status_.notify("No program to check: choose one in the Debug tab (F5's), or build one", 1);
    if (!build_.run_config_trusted()) return;
    const std::string* open = workspace_.open_folder();
    w.root = open ? *open : workspace_.build_root();
    while (w.root.size() > 1 && w.root.ends_with('/')) w.root.pop_back();
    if (w.root.empty() || !w.program.starts_with(w.root + "/")) {
        // (A build folder beside the project's is known by its CMake cache alone.)
        if (is_remote(w.program) != is_remote(w.root) || w.root.empty()) return status_.notify(w.program + " is not in the open folder", 1);
    }
    w.dir = project_state(w.root, "gpurace");
    busy_ = true;
    GpuRacePlan plan;
    plan.checker = checker, plan.scabbard = workspace_.config().gpu_scabbard_path;
    plan.root = there(w.root), plan.dir = there(w.dir), plan.args = w.args, plan.cwd = there(w.cwd);
    // The CMake build folder that makes it: the nearest above it that has a cache.
    work(w.root, [this, w, plan]() -> std::function<void()> {
        GpuRacePlan p = plan;
        std::string dir = w.program;
        for (int up = 0; up < 8 && p.cache.empty(); ++up) {
            const size_t cut = dir.rfind('/');
            if (cut == std::string::npos || cut == 0) break;
            dir.resize(cut);
            if (fs_read(dir + "/CMakeCache.txt", &p.cache, 8u << 20)) p.cache_dir = there(dir);
        }
        std::string typed;
        if (!p.cache.empty()) {
            p.program = w.program.substr(dir.size() + 1);
            p.target = path_base(w.program);
        } else if (w.program.starts_with(w.root + "/")) {
            p.program = w.program.substr(w.root.size() + 1);
            fs_read(w.dir + "/command", &typed, 1u << 16);
            if (typed.empty() && fs_kind(w.root + "/Makefile") == 1) typed = "make -B " + sh_word(p.program);
        }
        return [this, w, p, typed = std::string(str_trim(typed))] {
            if (p.program.empty()) return busy_ = false, status_.notify(w.program + " is not in the open folder", 1);
            if (!p.cache.empty()) return start(w, p);
            busy_ = false;
            const auto had = builds_.find(w.root);
            status_.ask("Build " + p.program + " with (in a copy of the folder, from the start, with the checker added)", had != builds_.end() ? had->second : typed, [this, w, p](const std::string& answer) {
                if (str_trim(answer).empty() || busy_) return;
                GpuRacePlan q = p;
                q.build = builds_[w.root] = str_trim(answer);
                busy_ = true;
                start(w, q);
            });
        };
    });
}

void GpuRaceFeature::start(const Where& w, const GpuRacePlan& plan) {
    work(w.root, [this, w, plan]() -> std::function<void()> {
        std::map<std::string, std::string> files = gpurace_files(plan);
        if (!plan.build.empty()) files["command"] = plan.build + "\n";
        std::string why;
        bool ok = fs_mkdirs(w.dir, &why);
        for (const auto& [name, text] : files) {
            std::string had;
            // (One as it was keeps its time.)
            if (ok && (!fs_read(w.dir + "/" + name, &had, kMostRead) || had != text)) ok = fs_write(w.dir + "/" + name, text, &why);
        }
        return [this, w, plan, ok, why] {
            if (!ok) return busy_ = false, status_.notify("Could not write " + w.dir + ": " + why, 1);
            const GpuRaceChecker& c = checker_of(plan.checker);
            status_.notify("Building " + std::string(path_base(w.program)) + " again to find races between the CPU and the GPU (" + c.name + ")\xE2\x80\xA6");
            tasks_.run_command(w.root, "sh " + sh_word(plan.dir + "/run.sh"), "CPU and GPU races: " + std::string(path_base(w.program)), [this, w, checker = plan.checker](int) { ended(w, checker); });
        };
    });
}

void GpuRaceFeature::ended(const Where& w, const std::string& checker) {
    const std::string file = checker_of(checker).file;
    work(w.root, [this, w, file]() -> std::function<void()> {
        std::string why;
        fs_read(w.dir + "/why", &why, 1u << 16);
        const bool made = fs_kind(w.dir + "/" + file) == 1;
        return [this, w, file, made, why = std::string(str_trim(why))] {
            if (!why.empty()) return busy_ = false, status_.notify("Not checked for races: " + why, 1);
            if (!made) return busy_ = false, status_.notify("The check for races between the CPU and the GPU was stopped", 1);
            read(w, w.dir + "/" + file, true);
        };
    });
}

// A report read, and its places looked for in the project. (`own`: this
// folder's last run's, else one written elsewhere.)
void GpuRaceFeature::read(const Where& w, const std::string& path, bool own) {
    busy_ = true;
    work(w.root, [this, w, path, own]() -> std::function<void()> {
        std::string text, more;
        if (!fs_read(path, &text, kMostRead)) return [this, path] { busy_ = false, status_.notify("Could not read " + path, 1); };
        GpuRaceReport r = gpurace_read(text);
        if (!r.error.empty()) return [this, path, why = r.error] { busy_ = false, status_.notify(path + ": " + why, 1); };
        r.program = w.program, r.folder = w.dir;
        GpuRaceWhere where;
        std::string host, plain;
        where.root = there(w.root), where.tree = there(w.dir) + "/tree";
        if (split_remote(w.root, &host, &plain)) where.prefix = remote_path(host, "");
        if (own) {
            if (fs_read(w.dir + "/dirs", &more, 1u << 20))
                for (const std::string_view d : str_split(more, '\n'))
                    if (!d.empty()) where.dirs.emplace_back(d);
            if (fs_read(w.dir + "/ended", &more, 64)) r.status = std::atoi(more.c_str());
        }
        where.dirs.push_back(where.root);
        gpurace_places(&r, where, [](const std::string& file) {
            std::string all;
            fs_read(file, &all, kMostRead);
            return all;
        });
        std::string why;
        const std::string page = w.dir + "/races.md", markdown = gpurace_page(r, w.root);
        const bool wrote = fs_mkdirs(w.dir, &why) && fs_write(page, markdown, &why);
        return [this, r = std::move(r), page, markdown, wrote, why] {
            busy_ = false;
            if (!wrote) status_.notify("Could not write " + page + ": " + why, 1);
            take(r, wrote ? page : std::string(), markdown);
        };
    });
}

void GpuRaceFeature::take(const GpuRaceReport& r, const std::string& page, const std::string& markdown) {
    panels_.own_problems("Races between the CPU and the GPU", "gpurace", gpurace_problems(r));
    page_ = page, markdown_ = markdown;
    if (!page_.empty()) show();
    status_.notify(gpurace_headline(r), r.pairs.empty() && r.ended ? 0 : 1);
}

void GpuRaceFeature::show() {
    if (page_.empty()) return status_.notify("No races have been looked for yet: \"Find races between the CPU and the GPU\" does");
    panels_.open_report(page_, &markdown_);
}

void GpuRaceFeature::open_pick() {
    const std::string* open = workspace_.open_folder();
    Where w;
    w.root = open ? *open : workspace_.default_workdir();
    while (w.root.size() > 1 && w.root.ends_with('/')) w.root.pop_back();
    w.dir = project_state(w.root, "gpurace");
    status_.ask_file("Open a report of races between the CPU and the GPU (races.jsonl, or Scabbard's)", w.root + "/", [this, w](const std::string& path) {
        if (!path.empty() && !busy_) read(w, path, parent_of(path) == w.dir);
    });
}

}  // namespace blit
