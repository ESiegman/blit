#pragma once
// "Board actions…": what the board can have done to it without a debug
// session, and its option bytes or eFuses as a table (appactions.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct BoardAction;

class BoardActionsFeature {
public:
    BoardActionsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                        DebugAccess& debug, BoardAccess& board)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), board_(board) {}
    void actions();  // "Board actions…"
    void table_done();  // (the option bytes or eFuses read, or one written)
    bool table_key(const SDL_KeyboardEvent& k);  // r and Enter in the table's tab
    bool table_busy() const;
    std::string table_dump();

private:
    struct ActionUi;
    void action(const BuildTask& config, const BoardAction& a);
    void table(const BuildTask& config, const std::string& kind);
    void table_read(const std::string& write);
    void table_fill(i64 at);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    BoardAccess& board_;
    std::shared_ptr<ActionUi> ui_;
};

}  // namespace blit
