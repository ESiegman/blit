#pragma once
// "Show the PIO state machines" (apppio.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class PioFeature {
public:
    PioFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug) {}
    void show();                // "Show the PIO state machines"
    void stopped(bool stopped); // (a board's stop: the PIO tab read again)
    void programs_forget();                       // (a build has ended: its .pio.h headers may be new)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    void source_check(const std::string& path);  // a .pio opened or saved: pioasm's errors as problems

private:
    struct PioUi;
    void check_done(std::vector<BuildProblem> found, const std::string& why);
    void read();
    void programs_find(const std::string& root);  // (on a worker; kept until pio_programs_forget)
    void fill(i64 at);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    std::shared_ptr<PioUi> ui_;
};

}  // namespace blit
