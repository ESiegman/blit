// Builds' compile times kept at each commit (buildkeep.hpp).
#include <sys/stat.h>

#include <algorithm>
#include <ctime>

#include "blitstate.hpp"
#include "buildkeep.hpp"
#include "compiletimes.hpp"
#include "fsio.hpp"
#include "ninjalog.hpp"
#include "runfeed.hpp"
#include "statedb.hpp"

namespace blit {

std::vector<std::string> ninja_build_dirs(const std::string& dir, i64 since) {
    std::vector<std::pair<i64, std::string>> found;
    std::vector<std::pair<std::string, int>> todo{{dir, 0}};
    for (size_t i = 0; i < todo.size() && i < 4000; ++i) {
        const auto [at, depth] = todo[i];
        struct stat st{};
        if (::stat((at + "/.ninja_log").c_str(), &st) == 0) {  // (a build folder: none within it is looked for)
            if (st.st_mtime >= since) found.emplace_back(static_cast<i64>(st.st_mtime), at);
            if (i) continue;
        }
        if (depth < 3)
            for (const FsEntry& e : fs_list(at))
                if (e.dir && !e.name.starts_with('.') && e.name != "node_modules" && e.name != "CMakeFiles") todo.emplace_back((at == "/" ? "" : at) + "/" + e.name, depth + 1);
    }
    std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::string> out;
    for (auto& [when, at] : found) out.push_back(std::move(at));
    return out;
}

void compile_times_keep(const std::string& root, const std::string& build) {
    const GitHead h = git_head_read(root);
    std::string log;
    if (h.commit.empty() || !fs_read(build + "/.ninja_log", &log, 64u << 20)) return;
    std::vector<std::pair<std::string, double>> ms;
    for (const NinjaStep& s : ninja_log_read(log))
        if (s.last && ninja_step_kind(s.outs[0]) == "compile") ms.emplace_back(s.outs[0], static_cast<double>(s.ms()));
    if (ms.empty()) return;
    if (const std::shared_ptr<StateDb> db = project_state_db(root)) {
        (void)compile_times_add(*db, h, static_cast<i64>(std::time(nullptr)), build, ms);
        db->trim();
    }
}

}  // namespace blit
