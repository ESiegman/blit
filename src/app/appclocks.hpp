#pragma once
// "Work out a clock…" and "Make a clock (PLL or MMCM)…" (appclocks.cpp,
// clockcalc.hpp): the PLL, the clock in and those wanted out, the settings
// that come nearest in a tab, and the code that sets them: a feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct ClockUnit;
struct ClockWay;

class ClockFeature {
public:
    ClockFeature(BufferAccess& docs, InputAccess& input, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools)
        : docs_(docs), input_(input), panels_(panels), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools) {}
    // The PLL, then ask(). (make: of those written as a module alone, and
    // the best settings written at once, no tab.)
    void pick(bool make);
    bool key(const SDL_KeyboardEvent& k);

private:
    struct Ui;
    struct Asked {
        std::shared_ptr<const ClockUnit> unit;
        bool make = false;
        u64 doc = 0;  // the source in front, for the code
    };
    void ask(const Asked& a);
    void fill(bool front);
    void write(const ClockWay& w, u64 doc);
    void write_module(const ClockWay& w, u64 doc);
    std::string usual(const ClockUnit& unit) const;  // what to ask, before anything was asked of it
    BufferAccess& docs_;
    InputAccess& input_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    std::shared_ptr<Ui> ui_;
    std::map<std::string, std::string> typed_;  // by the PLL: what was last asked of it
};

}  // namespace blit
