#pragma once
// MPI programs (appmpi.cpp): one run with its output told apart by rank,
// filtered and split (mpioutput.hpp), as whichever launcher it is started
// with labels it (mpilaunch.hpp); and where its ranks wait recorded, by a
// small library of blit's put into each (mpirun/blit_mpiwait.c), for the
// map of it (appmpimap.hpp). A feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class MpiMapFeature;

class MpiFeature {
public:
    MpiFeature(MpiMapFeature& map, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug);
    ~MpiFeature();
    void run(bool record);   // "Run an MPI program, its output by rank…", "Record where the MPI ranks wait…"
    void again(bool record); // the last command, without asking
    void stop();             // "Stop the MPI run"
    void show();             // "Show the MPI ranks' output"
    void split_front();      // "Split this output by MPI rank"
    void tick();             // once a turn of the loop: the output's tab filled as it comes
    int wait_ms() const;     // (until it is to be filled; -1: nothing to fill)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump() const;  // the output's tab (the tests)

private:
    struct Data;
    struct Asked;
    void begin(const Asked& a);
    using OnMain = std::function<void(std::move_only_function<void()>)>;
    void work(const Asked& a, const OnMain& on_main, const std::stop_token& stop);
    void ended(const std::string& how, bool failed);
    void fill();
    void filter_ask();
    void rank_tab(int rank);
    MpiMapFeature& map_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
