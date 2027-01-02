#pragma once
// The application's logic run on this machine with its hardware calls made
// on a board (apphostlogic.cpp; hostlogic.hpp, boardcalls.hpp): set up, run,
// built again and started again at each save with the board left as it is,
// its calls listed in a tab with their times, and replayed from a recording
// with no board. A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct BuildTask;
struct HostLogic;
struct HostLogicBuild;
struct HostLogics;

class HostLogicFeature {
public:
    HostLogicFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, TermAccess& terms, DebugAccess& debug, WriteAccess& writes);
    ~HostLogicFeature();
    HostLogicFeature(const HostLogicFeature&) = delete;
    HostLogicFeature& operator=(const HostLogicFeature&) = delete;

    void run();     // "Run the logic here, its hardware calls on the board"
    void replay();  // "Replay the recorded hardware calls…"
    void set_up();  // "Set up logic to run here, its hardware on the board…"
    void choose();  // "Choose the logic that runs here…"
    void edit();    // "Edit the logic that runs here"
    void show();    // "Show the hardware calls"
    void keep();    // "Keep the recording of the hardware calls…"
    void stop();    // "Stop the logic and let go of the board"

    void saved(const std::string& path);  // (a file it is made from: built again)
    void done();                          // (Wake::kHostLogic: a call was made, or the link changed)
    void sync();                          // each frame: the board let go of once the calls' tab is closed
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;        // something asked for is under way
    bool running() const;     // the logic runs, or is about to
    std::string dump() const;  // (the tests: the calls' tab)

private:
    struct Ui;
    struct SetUp;
    std::string local_root();
    bool read(HostLogics* all, std::string* root);
    bool write(const std::string& root, const HostLogics& all);
    bool board_of(const HostLogic& c, BuildTask* out);
    void begin(const HostLogic& c, const std::string& root, const std::string& replayed);
    void build();
    void built(HostLogicBuild b);
    void connect(const HostLogicBuild& b);
    void start();
    void end();
    void fill();
    void need_link(std::function<void(const std::string& link)> then);
    void set_up_logic(std::shared_ptr<SetUp> s);
    void set_up_done(const SetUp& s);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    TermAccess& terms_;
    DebugAccess& debug_;
    WriteAccess& writes_;
    std::shared_ptr<Ui> ui_;
    u64 tab_ = 0;
    u64 left_ = 0;  // the terminal of the run before, closed as the next one starts
    int working_ = 0;  // (a setup's jobs, a list being made)
};

}  // namespace blit
