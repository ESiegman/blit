#pragma once
// "Show the supply rails" (apprails.cpp): the project's rails, by the table
// .blit/rails.csv (supplyrails.hpp), in a tab that shows how each is set and
// what it measures, sets them, turns them on and off, runs the table's
// steps, and logs them into a wave tab on the shared time cursor.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class RailsFeature {
public:
    RailsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices, PythonAccess& python);
    ~RailsFeature();
    RailsFeature(const RailsFeature&) = delete;
    RailsFeature& operator=(const RailsFeature&) = delete;

    void show();
    // The same for an instrument's row of the Devices tab: where no rail of
    // the table is on it, a row with its address is offered.
    void show_for(const std::string& address);
    void all_off();  // (their tab opened first, if it is not)
    void run_table();
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    u64 readings() const;  // logged so far (the tests' scpiwait)

private:
    struct Ui;
    struct Op;
    static void work(const std::shared_ptr<Ui>& u);  // its thread
    bool open(const std::string& what);
    void loaded();
    void offer();
    void take(size_t supply);
    void news();
    void fill();
    void end();
    int here();
    void push(Op op);
    bool may(const std::string& what);
    void ask_value(bool volts);
    void log_ask();
    void log_stop();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DeviceAccess& devices_;
    PythonAccess& python_;
    std::shared_ptr<Ui> ui_;
    u64 tab_ = 0;
    std::string for_;  // (show_for's address, until the table is read)
};

}  // namespace blit
