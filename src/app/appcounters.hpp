#pragma once
// What the CPU's own counters and the kernel say of the Profile tab's
// program (appcounters.cpp): a group of counters chosen from LIKWID's and
// perf's, its place on the CPU's roofline, the cache lines its threads take
// from each other, and the memory node each allocation landed on. A feature
// of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class ProfileFeature;
class SpeedFeature;
struct CounterGroup;
struct MeasureRun;

class CountersFeature {
public:
    CountersFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LayoutAccess& layout, ProfileFeature& profile, SpeedFeature& speed)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), layout_(layout), profile_(profile), speed_(speed) { runs_listed(); }
    void groups();
    void roofline(bool again = false);  // (again: the machine's ceilings measured anew)
    void contention();
    void contention_off();
    void places();
    void sync();  // (the chart drawn again in a new theme)

private:
    struct Roof;
    void runs_listed();  // (what makes a kept measurement again, and opens its page)
    bool runs(MeasureRun* run);  // (what to run; false, and said: nothing, or a Mac's)
    void count(const CounterGroup& group);
    void roof_shown(std::shared_ptr<Roof> r);
    void paint();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LayoutAccess& layout_;
    ProfileFeature& profile_;
    SpeedFeature& speed_;
    std::shared_ptr<Roof> roof_;  // (the one on show)
};

}  // namespace blit
