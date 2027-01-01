#pragma once
// "Git: Scan the changes for secrets" (appsecrets.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "secretscan.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class SecretsFeature {
public:
    SecretsFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, GitAccess& repo)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), repo_(repo) {}
    void scan();    // the changes looked at for keys and tokens: gitleaks, and blit's rules
    // Whether a problem is one of its own; that one accepted with a reason
    // (accepted.hpp), `then` called once it is.
    bool has(const BuildProblem& p) const;
    void accept(const BuildProblem& p, std::function<void()> then);

private:
    const SecretHit* hit(const BuildProblem& p) const;
    void tell();  // what was found, less what is accepted, in Problems

    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    u64 problems_ = 0;
    std::string root_;              // what was last looked at: the repository,
    std::vector<SecretHit> found_;  // all that was found, accepted or not,
    std::map<std::string, std::vector<std::string>> kept_;  // and of each file an entry names, the hashes of the secrets in it now
};

}  // namespace blit
