#pragma once
// The live heap map's runs kept (appheapkept.cpp): as the program ends, the
// last read of each of its processes' maps is kept as a file with its run
// in Recent runs (finishedruns.hpp), to be opened again and compared. What
// of a run was not kept as blit ended (it was closed, or crashed) is the
// next time the project is open: until then it stays where the program
// wrote it. And two maps compared by holder, in a tab.
//
// appheapmap.cpp's: it runs the program and shows the maps.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "finishedruns.hpp"
#include "heapfile.hpp"
#include "heapkept.hpp"
#include "heapmap.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

// What a process's reads have told so far (one read at a time, each on a worker).
struct HeapReader {
    std::mutex mu;
    HeapTrend trend;                         // (mu)
    std::shared_ptr<const HeapNames> named;  // (mu) what the last view was told with
};

// A run with a live heap map: its files' folder, until it is kept and its tab needs it no more.
struct HeapMapRun {
    std::string root, dir, command, cwd;
    std::string id;  // (the folder's first name, by which the feed tells that it has the run)
    RunHandle listed;
    i64 started = 0;  // (ms since 1970: two in a second have an order)
    bool saved = false, left = false;
    // What is known of the process last on show: who kept growing, and its lines' names.
    long pid = 0;
    std::shared_ptr<const HeapNames> names;
    std::shared_ptr<HeapReader> reader;
    std::vector<std::pair<long, std::string>> files;  // (each process's map, where it is kept)
    std::string kept_as(long process) const;             // ("": it is not)
};

// One of the two compared.
struct HeapSide {
    std::shared_ptr<const HeapView> view;
    std::string command, how;
    i64 started = 0;  // (ms)
};

class HeapKept {
public:
    HeapKept(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug);

    // A run begun, with a folder for its files (null, and why).
    std::shared_ptr<HeapMapRun> begin(const std::string& root, const std::string& command, const std::string& cwd, std::string* why);
    // Its program is over: each process's map read for the last time and kept.
    void over(const std::shared_ptr<HeapMapRun>& run, int status);
    // Its tab is closed, or shows another: its files go once they are kept.
    void leave(const std::shared_ptr<HeapMapRun>& run);
    void tick();  // (runs not kept as an earlier blit ended, looked for once in each project opened)

    // A kept map read on a worker, then given on the main thread (not where it cannot be: the user is told).
    void read(const std::string& path, std::function<void(std::shared_ptr<const HeapKeptMap>)> then);
    // Another of the project's kept maps chosen, and compared with this one (kept at `path`, "": it is not).
    void choose(const HeapSide& with, const std::string& path, const std::string& root);

    bool in_front() { return front() != nullptr; }
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();  // (the tests: the lines of the comparison in front)
    bool busy() const { return busy_ > 0; }

private:
    struct Compared;
    Compared* front();
    void recover(const std::string& root);
    void keep(const std::shared_ptr<HeapMapRun>& run, struct HeapGathered g);
    void compare(HeapSide before, HeapSide now);
    void fill(Compared& c);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    std::vector<std::shared_ptr<Compared>> compared_;
    std::set<std::string> looked_;  // (the projects looked in)
    std::string open_;
    i64 began_ = 0;
    u64 runs_ = 0;
    int busy_ = 0;
};

std::string heap_when(i64 ms);  // "2027-01-02 14:03:22"

}  // namespace blit
