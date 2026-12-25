#pragma once
// "Git: Clone a repository…" (appgitclone.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <string>

#include "bufferaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class GitCloneFeature {
public:
    GitCloneFeature(BufferAccess& docs, Status& status, Workspace& workspace, TaskRunner& tasks, SessionAccess& session)
        : docs_(docs), status_(status), workspace_(workspace), tasks_(tasks), session_(session) {}
    void ask();

private:
    std::string start_folder();
    void clone(const std::string& address, std::string under);
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    SessionAccess& session_;
};

}  // namespace blit
