#pragma once
// The vendor's schematic (appnetlist.cpp): the netlist a vendor's tool made
// of an FPGA design (vendornet.hpp reads it: a Vivado checkpoint, EDIF,
// structural Verilog), a module, a timing path or a cell's surroundings of
// it drawn at a time (netview.hpp takes them out, schematic.hpp draws
// them), each cell gone to in the sources or on its timing path. A feature
// of its own, over the FPGA builds' results (appfpgaresults.hpp) and the
// parts of AppCore it takes.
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
struct NetCell;

class NetlistFeature {
public:
    NetlistFeature(FpgaResultsFeature& runs, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, ViewAccess& views)
        : runs_(runs), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), views_(views) {}
    NetlistFeature(const NetlistFeature&) = delete;
    NetlistFeature& operator=(const NetlistFeature&) = delete;

    void show();                   // the front file's netlist, else the project's newest, or the design open in Vivado
    void from_vivado();            // "Read the schematic from Vivado": the design open there, else the project's newest checkpoint
    void show_path(size_t which);  // one of the Timing tab's paths, its cells alone
    void sync();                   // each frame: painted again for a new theme or font, read again after a build
    bool key(const SDL_KeyboardEvent& k);
    bool click(Doc& d, float px, float py);  // (window pixels) on its picture: the cell there chosen
    bool busy() const;
    std::string dump() const;  // the tab as the tests see it
    bool window_at(const std::string& cell, float* px, float* py) const;  // (the tests: where a cell is drawn)

private:
    struct Ui;
    struct Made;  // (what a worker read, or painted)
    struct View;
    Ui& ui();
    std::stop_source make(std::function<Made(const std::stop_token&)> work);
    void took(Made& r);
    void ask_vivado(const std::string& checkpoint, bool only);
    void read(const std::string& file, const std::string& dir);
    void open(View v);           // shown, what was before it kept for Backspace
    void open_module(u32 inst, const NetCell* chosen);
    void open_path(int which);
    void open_around(const NetCell& c);
    void grow(bool drivers);     // what drives the chosen cell's inputs, or what its outputs drive, drawn too
    void path_through();         // the worst timing path the chosen cell is on
    void paint(bool relayout);
    void footer();
    void choose(int node);
    void reveal(int node);
    void source();
    bool chosen(NetCell* c) const;
    std::string newest(const std::string& root, bool checkpoints) const;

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
