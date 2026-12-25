// Whether blit's configuration is committed and pushed (git.config_status):
// where init.lua, or the folder it is in, is in a git repository, whether
// by a symlink or not, the status bar says how many of its files are not
// committed and how far its branch is ahead of and behind its upstream.
// One `git status` on a worker, limited to the configuration's folder (a
// home folder that is a repository is not walked), when something may have
// changed it: never on a timer. Nothing is fetched, pulled, committed or
// pushed: the upstream is as it was last fetched here.
#include "appconfigsync.hpp"

#include <climits>
#include <cstdlib>
#include <utility>

#include "config.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "paths.hpp"
#include "process.hpp"

namespace blit {

namespace {

constexpr int kGitMs = 20'000;  // (a repository on a disk that does not answer: given up)

std::string real_or_none(const std::string& path) {
    char real[PATH_MAX];
    return ::realpath(path.c_str(), real) ? std::string(real) : std::string();
}

// The repository a folder is in (its top: where .git is, a folder or, in a
// worktree or a submodule, a file), or "".
std::string repo_of(std::string dir) {
    while (!dir.empty()) {
        if (fs_kind(dir + (dir == "/" ? ".git" : "/.git"))) return dir;
        if (dir == "/") break;
        dir = parent_of(dir);
    }
    return {};
}

int git(const std::string& program, const std::string& dir, std::vector<std::string> args, std::string* out, std::stop_token stop) {
    ProcessSpec spec;
    spec.argv = {program, "--no-pager", "--no-optional-locks", "-c", "core.quotepath=off", "-c", "color.ui=false"};
    for (std::string& w : git_guard(program, dir)) spec.argv.push_back(std::move(w));
    spec.argv.push_back("-C"), spec.argv.push_back(dir);
    for (std::string& a : args) spec.argv.push_back(std::move(a));
    spec.group = true;
    return process_run(std::move(spec), out, kGitMs, stop);
}

// (On a worker.) init.lua's own folder first, once its links are followed (a
// dotfiles manager may link the one file), then the folder blit reads.
ConfigSync read(const std::string& init, std::stop_token stop) {
    const std::string file = real_or_none(init);
    std::string dirs[] = {file.empty() ? std::string() : parent_of(file), real_or_none(parent_of(init))};
    if (dirs[0] == dirs[1]) dirs[1].clear();
    std::string program;
    for (const std::string& dir : dirs) {
        const std::string root = dir.empty() ? std::string() : repo_of(dir);
        if (root.empty()) continue;
        if (program.empty()) program = Lsp::find_program("git");
        if (program.empty()) return {};
        // (A folder that only happens to be under a repository, none of it
        // committed there, is not kept in it.)
        std::string out;
        if (dir != root && (git(program, dir, {"ls-files", "-z", "--", "."}, &out, stop) != 0 || out.empty())) continue;
        out.clear();
        if (git(program, dir, {"status", "--porcelain=v2", "--branch", "--no-renames", "-z", "--", "."}, &out, stop) != 0) continue;
        return config_sync_of(parse_status(out), root);
    }
    return {};
}

}  // namespace

bool ConfigSyncFeature::wanted() const { return workspace_.config().git && workspace_.config().config_status; }

void ConfigSyncFeature::start() {
    if (std::exchange(started_, true)) return;
    look();
}

void ConfigSyncFeature::look() {
    if (!started_) return;  // (start() will)
    if (!wanted() && !say_) {
        if (now_.repo) now_ = {}, status_.redraw();
        return;
    }
    if (looking_) {  // (what changed since it was asked: asked again once it is back)
        again_ = true;
        return;
    }
    const std::string init = scripts_.init_path();
    if (init.empty()) return;
    looking_ = true;
    tasks_.job([this, init](std::stop_token stop) -> std::function<void()> {
        return [this, s = read(init, stop)] {
            looking_ = false;
            if (std::exchange(again_, false)) return look();
            if (std::exchange(say_, false)) {
                std::string root = s.root;  // (where it really is: so with the home folder)
                if (const std::string home = real_or_none(home_dir()); home.size() > 1 && root.starts_with(home + "/")) root.replace(0, home.size(), "~");
                status_.notify(config_sync_said(s, root));
            }
            const ConfigSync next = wanted() ? s : ConfigSync{};
            if (next == now_) return;
            now_ = next;
            status_.redraw();
        };
    });
}

void ConfigSyncFeature::git_news() {
    if (!now_.repo) return;
    const GitSummary g = repo_.git_summary();
    if (!g.repo || g.root != now_.root) return;
    std::string key = g.head + " " + g.branch + " " + std::to_string(g.ahead) + " " + std::to_string(g.behind) + " " + std::to_string(g.changed);
    if (key == seen_) return;
    seen_ = std::move(key);
    look();
}

std::string ConfigSyncFeature::word(bool arrows) const { return config_sync_word(now_, arrows); }

void ConfigSyncFeature::say() {
    started_ = true;
    say_ = true;
    look();
}

}  // namespace blit
