#pragma once
// What a build on another machine made, brought here (appartifacts.cpp,
// artifactsync.hpp): fetched once a task there has gone well, or when
// asked. A feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ArtifactsFeature {
public:
    ArtifactsFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, BufferAccess& docs)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), docs_(docs) {}
    // A task has gone well: what the project's rules say comes back after it does.
    void built(const std::string& task, const std::string& kind, const std::string& dir);
    void fetch();  // "Fetch the build's files from the project's machine"
    void rules();  // "Choose which files a remote build sends back": .blit/sync.toml, made the first time
    bool busy() const { return running_ || waiting_; }

private:
    void start(bool asked);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BufferAccess& docs_;
    bool running_ = false, waiting_ = false;  // waiting_: asked for before the rules were read
    std::string again_;  // the folder one was wanted for while one ran: run once more after it ("": none)
};

}  // namespace blit
