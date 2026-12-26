#pragma once
// "Rerun the simulation on each save (on or off)" and "Open the last run's
// waves" (appsim.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "testaccess.hpp"
#include "workspace.hpp"

namespace blit {

class SimFeature {
public:
    SimFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools,
               TestAccess& tests)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), tests_(tests) {}
    void on_save_toggle();  // "Rerun the simulation on each save (on or off)"
    void saved(const std::string& path);
    void ended(u64 term, const std::string& dir, const std::string& cmd, i64 started, std::function<void()> again = {});  // (again: how it is run again; none: its command)
    void again_by(std::function<void()> again, const std::string& waves);
    void sync();
    void last_waves();
    bool busy() const;

private:
    struct SimUi;
    std::string folder_now() const;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    TestAccess& tests_;
    std::shared_ptr<SimUi> simui_;  // (made the first time)
};

}  // namespace blit
