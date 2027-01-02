#pragma once
// An FPGA build's results (appfpgaresults.cpp): its reports read as each stage
// ends, "Show the run's results", the placed and routed design's pictures, and
// the Timing tab of its worst paths (apptiming.cpp), to go to, see in the
// waves or the schematic: a feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "docsaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct TimingPath;  // (timingpaths.hpp)
struct FlowRun;     // (asicflow.hpp)
struct FpgaPage;    // (appfpgaresults.cpp)

class FpgaResultsFeature {
public:
    FpgaResultsFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools,
                       DocsAccess& pages, ViewAccess& views)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), pages_(pages), views_(views) {}
    void timing_show();
    void timing_set(std::vector<TimingPath> paths, const std::string& source, const std::string& dir, bool from_run, const std::string& design = {});
    bool timing_key(const SDL_KeyboardEvent& k);
    std::string timing_dump();
    void began(u64 term, const std::string& key, const std::string& kind, const std::string& cmd, const std::string& dir, i64 started);
    void ended(u64 term, const std::string& key, const std::string& name, const std::string& dir, i64 started, u32 errors, u32 warnings);
    void sync();
    u64 runs_kept() const;  // (goes up as a run is kept in the project's state.db)
    void show_results();
    void open_entry(const std::string& page, const std::string& link);  // an entry of a results page (fpga_results_markdown's links), by the page's title
    void open_when_read(const std::string& task);  // (a task's results, once its run about to start has ended and they are read)
    void picture(bool routed);
    bool busy() const;
    // The placed design the last FPGA build wrote (the Run button's task's
    // first; "" none), its folder and how many builds have ended; the paths
    // the Timing tab shows, else that build's (floorplan's: appfloorplan.cpp).
    std::string design(std::string* dir, u64* builds = nullptr) const;
    std::vector<TimingPath> timing_now() const;
    // The layout the Timing tab's paths are of, where whoever gave them said it (a chip flow's stage's), and its folder.
    std::string timing_design(std::string* dir) const;
    // The Timing tab's cursor on the worst path of setup's (else hold's), its hops open.
    void timing_worst(bool setup, const std::string& clock = {});  // (that clock's)
    // The last chip flow blit ran, as it ended (null: none); how many there were, and its terminal.
    std::shared_ptr<const FlowRun> flow(u64* flows, u64* term) const;

private:
    struct FpgaUi;
    struct TimingUi;
    void timing_run_ended();
    void timing_fill(i64 line);
    bool timing_doc(const Doc& d) const;
    PageTables tables_of(const std::string& title, const FpgaPage& page);
    void timing_go(i32 path, i32 hop);
    void timing_waves(i32 path, i32 hop);
    void timing_waves(const TimingPath& p, i32 hop);
    void timing_schematic(i32 path, i32 hop);
    bool last_paths(std::vector<TimingPath>* paths, std::string* name, std::string* dir) const;  // (the last FPGA build's, the Run button's task's first)
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    DocsAccess& pages_;
    ViewAccess& views_;
    std::shared_ptr<FpgaUi> fpgaui_;  // (made the first time)
    std::shared_ptr<TimingUi> timingui_;
};

}  // namespace blit
