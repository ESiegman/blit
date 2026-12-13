#pragma once
// "Show the PIO state machines" (apppio.cpp): a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class PioFeature {
public:
    explicit PioFeature(AppCore& core) : core_(core) {}
    void show();                // "Show the PIO state machines"
    void stopped(bool stopped); // (a board's stop: the PIO tab read again)
    void programs_forget();                       // (a build has ended: its .pio.h headers may be new)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    void source_check(const std::string& path);  // a .pio opened or saved: pioasm's errors as problems
    void check_done();          // (Wake::kHdlLint: pioasm has ended)

private:
    struct PioUi;
    void read();
    void programs_find(const std::string& root);  // (on a worker; kept until pio_programs_forget)
    void fill(i64 at);
    AppCore& core_;
    std::shared_ptr<PioUi> ui_;
};

}  // namespace blit
