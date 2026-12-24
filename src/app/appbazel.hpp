#pragma once
// Bazel's part of the editor (appbazel.cpp): the compile database made from
// what Bazel would run, for clangd and whatever else reads one, kept as the
// BUILD files change.
#include <map>
#include <string>

#include "lspaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct LspServer;

class BazelFeature {
public:
    BazelFeature(TaskRunner& tasks, Status& status, Workspace& workspace, LspAccess& code) : tasks_(tasks), status_(status), workspace_(workspace), code_(code) {}
    // clangd is to be started for a folder ("": the one open): a Bazel
    // workspace's database made, once a session, if it has none of its own.
    void server_starts(const LspServer& s, const std::string& folder);
    // A file saved; a build task ended (`cmd`: what it ran).
    void saved(const std::string& path);
    void built(const std::string& cmd, int status);
    // "Write compile_commands.json from Bazel": into the workspace, for
    // other programs, and for a folder on another machine.
    void write();
    bool busy() const;  // (the tests: whether Bazel is being asked)

private:
    struct Asked {
        bool running = false, again = false, failed = false;
    };
    // Bazel asked, then its answer given to `then` on the main thread: the
    // database's text, "" and why if there is none.
    void ask(const std::string& root, std::function<void(std::string db, std::string why)> then);
    void make(const std::string& root);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    std::map<std::string, Asked> asked_;  // (by workspace)
    bool writing_ = false;
};

}  // namespace blit
