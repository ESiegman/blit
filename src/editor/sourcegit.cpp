// Git asked about a project's sources on a worker (sourcegit.hpp).
#include "sourcegit.hpp"

#include <climits>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <vector>

#include "fsio.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "runfeed.hpp"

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

}  // namespace blit
