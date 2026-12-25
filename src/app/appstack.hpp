#pragma once
// "Show the stack depth" (appstack.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class StackGraph;

class StackFeature {
public:
    StackFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
    std::shared_ptr<const StackGraph> graph() const;  // (the stack depths last worked out, if any)
    void show();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct StackUi;
    void done(const std::string& why);
    void fill(i64 at);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::shared_ptr<StackUi> ui_;
};

}  // namespace blit
