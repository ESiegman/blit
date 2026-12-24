#pragma once
// "Compare a variable across the MPI ranks" (appmpivalues.cpp): what an
// expression is in each rank being debugged, those that differ marked
// (mpivalues.hpp), in a tab that is read again at each stop. A feature of
// its own, through the parts of AppCore it takes; what it asks the debugger
// is DebugFeature's to lend.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "layoutaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class DebugFeature;

class MpiValuesFeature {
public:
    MpiValuesFeature(DebugFeature& debugging, BufferAccess& docs, PanelHost& panels, Status& status, DebugAccess& debug, LayoutAccess& layout, NotebookAccess& notebooks);
    ~MpiValuesFeature();
    void ask();   // "Compare a variable across the MPI ranks…"
    void pause(); // "Pause every MPI rank", and "Continue every MPI rank"
    void go_on();
    void tick();  // once a turn of the loop: read again once the ranks have stopped elsewhere
    int wait_ms() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump() const;

private:
    struct Data;
    void read();
    void fill();
    DebugFeature& debugging_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    DebugAccess& debug_;
    LayoutAccess& layout_;
    NotebookAccess& notebooks_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
