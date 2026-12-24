#pragma once
// The ASIC flow tab (appasicflow.cpp): a chip flow's run (asicflow.hpp), a
// line for each stage with its time and what it measured; from one, to its
// layout and congestion (appfloorplan.cpp), its timing paths (apptiming.cpp)
// and its log; from the stage that failed, to the cause. A feature of its
// own, over the builds' results and the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class FloorplanFeature;
class FpgaResultsFeature;
struct FlowRun;

class AsicFlowFeature {
public:
    AsicFlowFeature(FpgaResultsFeature& runs, FloorplanFeature& floorplan, BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace)
        : runs_(runs), floorplan_(floorplan), docs_(docs), panels_(panels), status_(status), workspace_(workspace) {}
    ~AsicFlowFeature();
    AsicFlowFeature(const AsicFlowFeature&) = delete;
    AsicFlowFeature& operator=(const AsicFlowFeature&) = delete;

    void show();        // "Show the ASIC flow": the project's newest run
    void show_cause();  // "Go to why the ASIC flow failed"
    // A chip flow's task has begun: the tab, where it is open, follows it.
    void began(const std::string& cmd, const std::string& dir, i64 started);
    void done();  // (Wake::kResults: a run read, or one blit ran has ended)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump() const;  // the tab as the tests see it

private:
    struct Ui;
    Ui& ui();
    enum class Then : u8 { kNothing, kShow, kCause };
    void ask(Then then);
    void taken(std::shared_ptr<const FlowRun> run);
    void fill(i64 line);
    void cause();
    void layout(int stage, bool congestion);
    void timing(int stage, int setup);
    void other_run(int by);

    FpgaResultsFeature& runs_;
    FloorplanFeature& floorplan_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
