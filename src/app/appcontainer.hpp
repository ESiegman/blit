#pragma once
// "Open in the dev container" and "Rebuild the dev container"
// (appcontainer.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <string>
#include <vector>

#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

// A dev container, as its devcontainer.json says it is made.
struct ContainerPlan {
    std::string engine = "docker";  // or "podman", where docker is not
    std::string root, name, image, dockerfile, context, workspace, mount;
    std::string host, there;  // the folder's machine ("": this one) and its path there
    std::vector<std::string> run_args, env, mounts;
    std::string user, remote_user;                // containerUser (docker run -u), remoteUser (docker exec -u)
    std::vector<std::string> remote_env, ports;   // remoteEnv, forwardPorts
    bool override_command = true;                 // (false: the image's own command runs)
    using Commands = std::vector<std::vector<std::string>>;  // (one of devcontainer.json's commands: a string, a list, or an object of either)
    Commands initialize, on_create, update_content, post_create, post_start, post_attach;
    std::vector<std::string> ignored;             // keys blit takes no notice of
};

class ContainerFeature {
public:
    ContainerFeature(TaskRunner& tasks, Status& status, Workspace& workspace, SessionAccess& session)
        : tasks_(tasks), status_(status), workspace_(workspace), session_(session) {}
    void open(bool anew);

private:
    bool make_plan(const std::string& root, ContainerPlan* plan, std::string* err);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    SessionAccess& session_;
};

}  // namespace blit
