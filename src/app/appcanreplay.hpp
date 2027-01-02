#pragma once
// "Replay a CAN log…" (appcanreplay.cpp): a log's frames sent onto a bus
// again, in a tab that shows where it is. A part of CanFeature (appcan.hpp).
#include <functional>
#include <memory>
#include <string>

#include <SDL3/SDL_events.h>

#include "canreplay.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CanReplay {
public:
    // say: a frame as the database has it ("Engine Speed=1500 rpm", "").
    CanReplay(PanelHost& panels, TaskRunner& tasks, Status& status, DeviceAccess& devices, PythonAccess& python, Workspace& workspace, std::function<std::string(const CanFrame&)> say);
    // The log at `path`: which of its buses, onto which (starting from
    // `bus`), how fast: asked, and begun.
    void open(const std::string& path, const std::string& bus);
    void pause();  // or goes on
    void step();
    void faster(int by);  // 1 or -1: through the speeds there are
    void stop();
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);

private:
    struct Ui;
    void ask_bus(const std::string& bus);
    void ask_speed();
    void start(double speed, bool stepped);
    void play(double speed, bool stepped, std::shared_ptr<const HwGate> gate, const std::string& python);
    void fill(bool front = false);
    bool going(const char* what);  // a replay is; else said
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    DeviceAccess& devices_;
    PythonAccess& python_;
    Workspace& workspace_;
    std::function<std::string(const CanFrame&)> say_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
