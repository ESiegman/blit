#pragma once
// Whether blit's configuration is committed and pushed, in the status bar
// (appconfigsync.cpp; git.config_status): a feature of its own, through the
// parts of AppCore it takes.
#include <string>

#include "configsync.hpp"
#include "gitaccess.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ConfigSyncFeature {
public:
    ConfigSyncFeature(TaskRunner& tasks, Status& status, Workspace& workspace, GitAccess& repo, ScriptAccess& scripts)
        : tasks_(tasks), status_(status), workspace_(workspace), repo_(repo), scripts_(scripts) {}

    // Asked for the first time, once a frame is up; looked at again (the
    // window come to the front, a file saved, the settings changed), one
    // look at a time.
    void start();
    void look();
    // The Git tab's repository has news: looked at again if it is the
    // configuration's and its commits or changes are others.
    void git_news();
    // The status bar's words ("": none to show), whether they ask for
    // something to be done; the whole of it in a message, read afresh.
    std::string word(bool arrows) const;
    bool behindhand() const { return now_.changed || now_.ahead || now_.behind; }
    void say();

    // For the tests: whether a look is under way.
    bool looking() const { return looking_; }

private:
    bool wanted() const;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    ScriptAccess& scripts_;
    ConfigSync now_;
    bool started_ = false, looking_ = false, again_ = false, say_ = false;
    std::string seen_;  // the Git tab's repository as git_news() last saw it
};

}  // namespace blit
