#pragma once
// "Capture an oscilloscope's traces…" (apposcilloscope.cpp): what a scope
// on the bench shows, or its next trigger, read over SCPI (scopetrace.hpp)
// and opened as a wave tab, on the shared time cursor.
#include <memory>
#include <string>

#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct ScopeAsk;

class OscilloscopeFeature {
public:
    OscilloscopeFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices, PythonAccess& python);
    ~OscilloscopeFeature();
    OscilloscopeFeature(const OscilloscopeFeature&) = delete;
    OscilloscopeFeature& operator=(const OscilloscopeFeature&) = delete;

    void capture(const std::string& address = {});  // (what is asked for typed: scope_ask_read; the address there already, from the Devices tab)
    void stop();
    bool busy() const;

private:
    struct Job;
    void start(const std::string& typed);
    void begin(const std::shared_ptr<Job>& j);
    void ended(const std::shared_ptr<Job>& j);
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DeviceAccess& devices_;
    PythonAccess& python_;
    std::shared_ptr<Job> job_;
    std::string last_;
};

}  // namespace blit
