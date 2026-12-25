#pragma once
// "Check a log, trace or waves against the specification" (appspecrun.cpp, over
// specrun.hpp): a log, a trace or a waveform dump read as steps of a Quint,
// TLA+ or Alloy specification, as the steps file beside it says
// (bank.steps.toml), and a checker of its language asked how far the
// specification can do the same. What it says is shown in the specification's
// tab (appspec.cpp), and from there each step is gone to where it was
// recorded: the log's line, the trace's span, the dump at its time.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class SpecFeature;
struct SpecRecord;

class SpecRunFeature {
public:
    SpecRunFeature(SpecFeature& specs, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, PerfAccess& perf, ViewAccess& views);
    ~SpecRunFeature();
    void check(bool choose);  // "Check a log, trace or waves against the specification" (choose: which one is asked)
    void write_steps();       // "Write a steps file for this specification"
    void sync();              // each frame: a dump or a trace just opened taken to what was asked for in it

private:
    struct Data;
    struct Steps;  // a steps file, and the files it names
    struct Asked;
    std::string recording(bool front, bool* sure);  // the run that is in front (sure: it can be nothing else), or in the last tab that shows one
    void with(const Steps& s, const std::string& run, bool choose);
    void pick_run(const Steps& s);
    void begin(const Steps& s, const std::string& run);
    void follow(const Asked& a);
    void go(const SpecReport& of, size_t event);
    SpecFeature& specs_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    PerfAccess& perf_;
    ViewAccess& views_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
