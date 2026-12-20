#pragma once
// "Show the containers" (appcontainers.cpp): a tab of a machine's
// containers, images and compose projects, to start, stop, inspect and
// shell into, a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "termaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class ContainersFeature {
public:
    ContainersFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, TermAccess& terms, SessionAccess& session,
                      ViewAccess& views)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), terms_(terms), session_(session), views_(views) {}
    bool busy() const;
    void open();
    void done();
    bool key(const SDL_KeyboardEvent& k);
    void shown();
    std::string dump();

private:
    struct ContainersUi;
    void list(Doc& d);
    void watch(Doc& d);  // (its engine's events and stats, once the first list has said which)
    void fill(Doc& d);
    void act(Doc& d, std::vector<std::string> args, const std::string& said);
    void inspect(Doc& d, const std::string& what, const std::string& name);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TermAccess& terms_;
    SessionAccess& session_;
    ViewAccess& views_;
    std::shared_ptr<ContainersUi> ui_;
};

}  // namespace blit
