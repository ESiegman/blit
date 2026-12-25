#pragma once
// "Show the containers" (appcontainers.cpp): a tab of a machine's
// containers, images, compose projects and other Linux environments, to
// start, stop, inspect and shell into, a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct ContainerRow;
struct ContainersTab;

class ContainersFeature {
public:
    ContainersFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, TermAccess& terms, SessionAccess& session,
                      ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), terms_(terms), session_(session), views_(views) {}
    bool busy() const;
    void open();
    void done();
    bool key(const SDL_KeyboardEvent& k);
    void shown();
    std::string dump();

private:
    struct ContainersCame;  // (what an engine's events, or something asked of it, came back with)
    struct ContainersUi;
    void ask(std::function<ContainersCame(std::stop_token)> work);
    void take(std::vector<ContainersCame> came);
    void list(Doc& d);
    void watch(Doc& d);  // (its engine's events and stats, once the first list has said which)
    static void look_later(ContainersTab& t);
    void fill(Doc& d);
    void act(Doc& d, std::vector<std::string> args, const std::string& said);
    void list_envs(Doc& d);  // (the environments that are not docker's: localenvs.hpp)
    void open_env(Doc& d, const ContainerRow& row);
    void env_key(Doc& d, const ContainerRow& row, const SDL_KeyboardEvent& k, bool enter, const std::string& dir);
    void act_sh(Doc& d, const std::string& line, const std::string& said, const std::string& tool);
    void inspect(Doc& d, const std::string& what, const std::string& name);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    TermAccess& terms_;
    SessionAccess& session_;
    ViewAccess& views_;
    std::shared_ptr<ContainersUi> ui_;
};

}  // namespace blit
