#pragma once
// "Connect to an instrument (SCPI)…" and "Send the lines to the instrument"
// (appscpi.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>

#include "bufferaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class ScpiFeature {
public:
    ScpiFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, DeviceAccess& devices, WriteAccess& writes, PythonAccess& python);
    void connect();                               // (its address asked for)
    void connect_to(const std::string& address);
    void done();
    void closed(u64 tab);  // a tab has gone: if it is an instrument's, its link ends now
    bool busy() const;
    u64 readings() const;  // the readings the logs have taken so far, those not yet written in too (the tests' scpiwait)
    void send_lines();
    bool key(const SDL_KeyboardEvent& k);

private:
    struct ScpiUi;
    static void run(std::weak_ptr<ScpiUi> w, struct ScpiAddress addr, const std::atomic<bool>& quit);
    static void start(const std::shared_ptr<ScpiUi>& u);  // its link's thread
    ScpiUi* front();
    void fill(ScpiUi& u);
    void send(ScpiUi& u, std::vector<std::string> cmds);
    void ask(ScpiUi& u);
    void log(ScpiUi& u);
    void stop_log(ScpiUi& u);
    void log_values(ScpiUi& u, const std::vector<std::pair<double, double>>& values);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    DeviceAccess& devices_;
    WriteAccess& writes_;
    PythonAccess& python_;
    std::map<u64, std::shared_ptr<ScpiUi>> tabs_;  // (by its tab)
    std::string last_;
};

}  // namespace blit
