#pragma once
// "Board actions…": what the board can have done to it without a debug
// session, and its option bytes or eFuses as a table (appactions.cpp): a
// feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

struct BoardAction;

class BoardActionsFeature {
public:
    explicit BoardActionsFeature(AppCore& core) : core_(core) {}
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
    AppCore& core_;
    std::shared_ptr<ActionUi> ui_;
};

}  // namespace blit
