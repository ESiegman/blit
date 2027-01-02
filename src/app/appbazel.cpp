// Bazel writes no compile_commands.json: blit asks it what it would run to
// compile each source (bazel aquery, which builds nothing) and makes one of
// the answer (bazel.hpp), in its own cache, so that clangd, the assembly view
// and the checkers have a Bazel workspace's flags with nothing set up. Asked
// when clangd is first started for the workspace, and again when a BUILD file
// or another of Bazel's is saved; only in a folder that is trusted, since a
// workspace's rules are programs Bazel runs to answer.
#include "appbazel.hpp"

#include <unistd.h>

#include <algorithm>

#include "bazel.hpp"
#include "cmakeproj.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "tests.hpp"
#include "trust.hpp"

namespace blit {

namespace {

constexpr const char* kAsking = "Asking Bazel how this workspace's files are compiled\xE2\x80\xA6";
constexpr const char* kMissing = "blit-no-bazel";

}  // namespace

void BazelFeature::ask(const std::string& root, std::function<void(std::string db, std::string why)> then) {
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    const std::string here = remote ? there : root;
    const std::string cmd = project_env_exports(project_env(root, 0).vars) + "cd " + sh_word(here) + " && { command -v bazel >/dev/null 2>&1 || { echo " + kMissing + "; exit 1; }; } && { " + bazel_compile_db_command() + "; }";
    tasks_.host_run(host, {"sh", "-c", cmd}, remote ? std::string() : root, [this, here, host, then = std::move(then)](int status, const std::string& out, const std::string& err) {
        if (out.starts_with(kMissing)) {
            missing_note("bazel", host);
            return then({}, not_installed_quiet("Bazel", host));
        }
        // (Its answer is long, a few KB a source: read off the main thread.)
        tasks_.job([here, status, out, err, then](std::stop_token) -> std::function<void()> {
            std::string why, db = bazel_compile_db(out, here, &why);
            if (db.empty() && status != 0)
                if (const std::string line = runner_said_line(err); !line.empty()) why = line;
            return [then, db = std::move(db), why = std::move(why)] { then(db, why); };
        });
    }, true);
}

void BazelFeature::make(const std::string& root) {
    Asked& a = asked_[root];
    if (a.running) return void(a.again = true);
    a = {.running = true, .again = false, .failed = false};
    status_.notify(kAsking);
    ask(root, [this, root](const std::string& db, const std::string& why) {
        Asked& now = asked_[root];
        now.running = false;
        now.failed = db.empty();
        status_.unnotify(kAsking);
        if (now.again) return make(root);
        if (db.empty()) return status_.notify("clangd guesses this Bazel workspace's flags: " + why, 1);
        const std::string dir = bazel_db_dir(root), file = dir + "/compile_commands.json";
        std::string had, err;
        if (fs_read(file, &had, 1u << 30) && had == db) return;
        if (!fs_mkdirs(dir, &err) || !fs_write(file, db, &err)) return status_.notify("Cannot keep the compile commands Bazel gave: " + err, 1);
        if (workspace_.config().lsp) code_.restart_servers();
    });
}

void BazelFeature::server_starts(const LspServer& s, const std::string& folder) {
    if (s.name != "clangd" || s.command.empty()) return;
    const std::string* open = folder.empty() ? workspace_.open_folder() : &folder;
    if (!open || open->empty() || is_remote(*open) || asked_.contains(*open)) return;
    const std::string root = *open;
    if (!cmake_active_build(root).empty() || !bazel_workspace(root) || fs_kind(root + "/compile_commands.json") == 1 || folder_held_back(root)) return;
    asked_[root];  // (once a session: this is called for each file's server)
    tasks_.job([this, root](std::stop_token) -> std::function<void()> { return [this, root] { make(root); }; });  // (not in the middle of a server's start)
}

void BazelFeature::saved(const std::string& path) {
    if (!bazel_file(path_base(path))) return;
    for (const auto& [root, a] : asked_)
        if (path.starts_with(root + "/")) return make(root);
}

void BazelFeature::built(const std::string& cmd, int status) {
    // (One that could not be made, its rules not fetched or a BUILD file
    // wrong, may be now. One that was is left: Bazel, asked with other options
    // than the build's, forgets what it had worked out for them.)
    if (status != 0 || !cmd.starts_with("bazel ")) return;
    const std::string root = workspace_.build_root();
    if (const auto it = asked_.find(root); it != asked_.end() && it->second.failed) make(root);
}

void BazelFeature::write() {
    const std::string root = workspace_.build_root();
    if (root.empty() || !bazel_workspace(root)) return status_.notify("Not a Bazel workspace: no MODULE.bazel or WORKSPACE in " + (root.empty() ? std::string("the folder") : root), 1);
    if (folder_held_back(root)) return status_.notify("Bazel runs this workspace's rules to answer: trust the folder first (Trust this folder)", 1);
    if (writing_) return;
    writing_ = true;
    status_.notify(kAsking);
    ask(root, [this, root](const std::string& db, const std::string& why) {
        writing_ = false;
        status_.unnotify(kAsking);
        if (db.empty()) return status_.notify("No compile_commands.json written: " + why, 1);
        const std::string file = root + "/compile_commands.json";
        tasks_.job([this, file, db](std::stop_token) -> std::function<void()> {
            std::string err;
            const bool ok = fs_write(file, db, &err);
            return [this, file, ok, err] {
                if (!ok) return status_.notify("Cannot write " + file + ": " + err, 1);
                status_.notify("compile_commands.json written from Bazel's answer (it is remade only by this command)");
                if (workspace_.config().lsp) code_.restart_servers();
            };
        });
    });
}

bool BazelFeature::busy() const {
    return writing_ || std::ranges::any_of(asked_, [](const auto& a) { return a.second.running; });
}

}  // namespace blit
