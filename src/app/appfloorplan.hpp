#pragma once
// The floorplan (appfloorplan.cpp): where a design landed on its chip,
// in a tab of its own (floorplan.hpp reads it, floorplandraw.hpp draws it):
// "Show the floorplan" (its cells by module), "Show the routing congestion"
// (its tiles by how full they are), a timing path drawn across it, a
// chosen cell gone to in the sources; read from what the build wrote, or
// from Vivado's session. A feature of its own, over the FPGA builds'
// results (appfpgaresults.hpp) and the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class FpgaResultsFeature;
struct Doc;

class FloorplanFeature {
public:
    FloorplanFeature(FpgaResultsFeature& runs, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, ViewAccess& views)
        : runs_(runs), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), views_(views) {}
    FloorplanFeature(const FloorplanFeature&) = delete;
    FloorplanFeature& operator=(const FloorplanFeature&) = delete;

    void show(bool congestion);    // the front file's design, else the last build's, the project's newest, or Vivado's
    void show_design(const std::string& file, const std::string& dir, bool congestion);  // that one (a chip flow's stage's)
    void from_vivado();            // "Read the floorplan from Vivado": the design open there, else the routed checkpoint
    void show_path(size_t which);  // one of the Timing tab's paths drawn on it
    void sync();                   // each frame: painted again for a new theme or font
    bool key(const SDL_KeyboardEvent& k);
    void click(Doc& d, float px, float py);  // (window pixels) on its picture: the tile there chosen
    bool busy() const;
    std::string dump() const;  // the tab as the tests see it
    bool window_at(const std::string& cell, float* px, float* py) const;  // (the tests: where a cell is drawn)

private:
    struct Ui;
    struct Made;  // (what a worker read, or painted)
    Ui& ui();
    std::stop_source make(std::function<Made(const std::stop_token&)> work);
    void took(Made& r);
    void read(const std::string& file, const std::string& dir, bool vivado);
    void paint();
    void footer();
    void choose(u32 tile, u32 cell);
    void reveal();
    void path_step(int by);
    void source();
    std::string newest_design(const std::string& root) const;

    FpgaResultsFeature& runs_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    ViewAccess& views_;
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
