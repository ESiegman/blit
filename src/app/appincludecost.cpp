// "Show what the new #includes cost" (appincludecost.hpp): the text in front
// against the file on disk, the project's #include lines followed on a
// worker from each file the compile database has (includecost.hpp), and the
// times kept of earlier builds. Nothing is run, and nothing saved.
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "appfilecompile.hpp"
#include "appincludecost.hpp"
#include "blitstate.hpp"
#include "buildkeep.hpp"
#include "compiletimes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "includecost.hpp"
#include "ninjalog.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

constexpr const char* kReading = "Reading the project's #include lines\xE2\x80\xA6";

// How long each object of the build folders takes, by its whole path: by
// the times kept at each commit, else by Ninja's log alone.
std::map<std::string, double> times_of(const std::string& root, const std::set<std::string>& dirs) {
    std::map<std::string, double> ms;
    const std::shared_ptr<StateDb> db = project_state_db(root);
    for (const std::string& dir : dirs) {
        const auto whole = [&](const std::string& out) { return plain_path(out.starts_with('/') ? out : dir + "/" + out); };
        if (db)
            for (const auto& [out, t] : compile_times_usual(compile_times_of(*db, dir))) ms.try_emplace(whole(out), t);
        std::string log;
        if (!fs_read(dir + "/.ninja_log", &log, 64u << 20)) continue;
        for (const NinjaStep& s : ninja_log_read(log))
            if (ninja_step_kind(s.outs[0]) == "compile" && s.ms() > 0) ms.try_emplace(whole(s.outs[0]), static_cast<double>(s.ms()));
    }
    return ms;
}

}  // namespace

void IncludeCostFeature::show() {
    const Doc* d = docs_.front_doc();
    if (!d || d->ed.path.empty() || is_remote(d->ed.path)) return status_.notify("What the new #includes cost: a C or C++ file on this machine", 1);
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("What the new #includes cost: open a project folder first", 1);
    if (busy_) return status_.notify("The #includes are still being read");
    const std::string path = full_path(d->ed.path), text = d->ed.buf.text(0, d->ed.buf.size());
    std::string saved;
    (void)fs_read(path, &saved, 64u << 20);  // (not there: a file not saved once yet)
    if (includes_added(saved, text).empty()) return status_.notify("No #include here that the saved file does not have: add one, and ask before you save", 1);
    busy_ = true;
    status_.notify(kReading);
    tasks_.job([this, root, path, text, saved](std::stop_token stop) -> std::function<void()> {
        const std::string db = compile_database_path(path, root);
        std::string commands;
        std::vector<IncludeUnit> units;
        if (!db.empty() && fs_read(db, &commands, 256u << 20)) units = include_units(commands);
        const bool database = !units.empty();
        if (!database)
            for (std::string& f : files_under(root, {".c", ".cc", ".cpp", ".cxx", ".m", ".mm", ".cu"}, 12, 20000)) {
                IncludeUnit u;
                u.source = std::move(f), u.dir = root, u.dirs = {root, root + "/include", root + "/src"};
                units.push_back(std::move(u));
            }
        // (A build's times are by its folder: where the database is, where its commands run, and those Ninja built in the project.)
        std::set<std::string> dirs;
        if (database) {
            dirs.insert(parent_of(full_path(db)));
            for (const IncludeUnit& u : units) dirs.insert(u.dir);
            for (std::string& dir : ninja_build_dirs(root)) dirs.insert(std::move(dir));
        }
        const IncludeFiles files{[](const std::string& p, std::string* t) { return fs_read(p, t, 8u << 20); }, [](const std::string& p) { return fs_kind(p) == 1; }, [&] { return stop.stop_requested(); }};
        const IncludeCost c = include_cost(path, saved, text, units, files, times_of(root, dirs));
        std::string page = include_cost_markdown(c, root, std::max(1u, std::thread::hardware_concurrency()), database);
        return [this, stopped = stop.stop_requested(), page = std::move(page)]() mutable {
            busy_ = false;
            status_.unnotify(kReading);
            if (!stopped) panels_.open_page("What the new #includes cost", std::move(page));
        };
    });
}

}  // namespace blit
