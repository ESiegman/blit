// An FPGA build kept at the commit of its sources (appfpgakeep.hpp): git
// asked, with a folder not trusted kept from running anything of its own
// (git_guard), and the project's state.db written.
#include "appfpgakeep.hpp"

#include <climits>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <utility>
#include <vector>

#include "blitstate.hpp"
#include "fpgaresults.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

constexpr int kGitMs = 60'000;

std::string real_or_none(const std::string& path) {
    char real[PATH_MAX];
    return ::realpath(path.c_str(), real) ? std::string(real) : std::string();
}

}  // namespace

std::string repository_of(const std::string& given) {
    if (given.empty() || is_remote(given)) return {};
    std::string dir = real_or_none(given);
    while (!dir.empty()) {
        if (fs_kind(dir + (dir == "/" ? ".git" : "/.git"))) return dir;
        if (dir == "/") break;
        dir = parent_of(dir);
    }
    return {};
}

GitRunner git_of(const std::string& top, std::stop_token stop) {
    const std::string program = top.empty() ? std::string() : Lsp::find_program("git");
    if (program.empty()) return {};
    std::vector<std::string> words = {program, "--no-pager", "--no-optional-locks", "-c", "core.quotepath=off", "-c", "color.ui=false"};
    for (std::string& w : git_guard(program, top)) words.push_back(std::move(w));
    words.push_back("-C"), words.push_back(top);
    return [words, stop](const std::vector<std::string>& args, std::string_view input, std::string* out) {
        ProcessSpec spec;
        spec.argv = words;
        spec.argv.insert(spec.argv.end(), args.begin(), args.end());
        if (!input.empty()) spec.in = Stdio::kPipe;
        spec.group = true;
        out->clear();
        return process_run(std::move(spec), out, kGitMs, stop, input);
    };
}

SourceState run_sources(const std::string& dir, i64 started, std::stop_token stop) {
    const std::string top = repository_of(dir);
    const GitRunner git = git_of(top, stop);
    if (!git) return {};
    SourceState s = source_state_read(top, git);
    // (In the second it started, either way: taken as before.)
    if (git_head_read(top).moved > started || source_state_written(top, s) > started) s.known = false;
    return s;
}

bool modules_take(std::string_view text, ModuleUse* best) {
    if (!module_use_is(text)) return false;
    ModuleUse m;
    std::string why;
    if (!module_use_read(text, &m, &why) || m.empty() || (!best->empty() && m.rank < best->rank)) return false;
    *best = std::move(m);
    return true;
}

bool fpga_run_keep(const std::string& root, const std::string& task, SourceState sources, const FpgaResults& r, const ModuleUse& modules) {
    FpgaRun run;
    run.task = task;
    run.at = static_cast<i64>(std::time(nullptr));
    run.numbers = fpga_run_numbers(r, modules);
    if (run.numbers.empty()) return false;
    if (sources.known && sources.clean()) run.commit = sources.base;
    run.sources = std::move(sources);
    const std::shared_ptr<StateDb> db = project_state_db(root);
    return db && fpga_run_add(*db, run, modules);
}

}  // namespace blit
