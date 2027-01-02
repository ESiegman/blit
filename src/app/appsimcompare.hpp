#pragma once
// The program on a simulator and on its board compared (appsimcompare.cpp,
// over simcomparerun.hpp): both run to the points chosen, the registers and
// interrupts that differ there listed in a tab, and what always differs left
// out from it. A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct CompareAsk;     // (simcomparerun.hpp)
struct CompareRan;
struct CompareConfig;  // (simcompare.hpp)

class SimCompareFeature {
public:
    SimCompareFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, DebugAccess& debug, BoardAccess& board, WriteAccess& writes);
    ~SimCompareFeature();
    SimCompareFeature(const SimCompareFeature&) = delete;
    SimCompareFeature& operator=(const SimCompareFeature&) = delete;

    void run(bool board_kept);  // "Compare the simulator with the board" (board_kept: "… as it was", its last record in its place)
    void show();                // "Show what differed between the simulator and the board"
    void edit();                // "Edit how the simulator and the board are compared"

    void saved(const std::string& path);  // (the configuration: what is left out, read again)
    void sync();                          // each frame: a run stopped once its tab is closed
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump() const;  // (the tests: the tab)

private:
    struct Ui;
    std::string local_root();
    bool read(const std::string& root, CompareConfig* out);
    void ask_of(const std::string& root, const CompareConfig& c, CompareAsk* out);
    void start(const CompareAsk& ask, u64 loan);
    void done(CompareRan ran);
    void leave_out(bool at_point);
    void keep();
    void look();  // the two records compared again
    void fill(bool from_top);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    DebugAccess& debug_;
    BoardAccess& board_;
    WriteAccess& writes_;
    std::shared_ptr<Ui> ui_;
    u64 tab_ = 0;
    int working_ = 0;
};

}  // namespace blit
