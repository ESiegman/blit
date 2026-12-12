#pragma once
// "Show the RTOS's tasks and queues" (apprtos.cpp): a feature of its own,
// through AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class RtosFeature {
public:
    explicit RtosFeature(AppCore& core) : core_(core) {}
    void show();
    void stopped(bool stopped);  // (a board's session stopped, or ended)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump(bool cursor = false);

private:
    struct RtosUi;
    void read();
    void round();
    void where();  // (each task not running: where it is, unwound from its saved registers)
    void fill(i64 at);
    AppCore& core_;
    std::shared_ptr<RtosUi> ui_;
};

}  // namespace blit
