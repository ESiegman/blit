#pragma once
// "Work out a bus's timing…" (appbustiming.cpp, bustiming.hpp): the
// peripheral, its clock and the rate asked for, and the dividers that come
// nearest in a tab: a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>

#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct TimingUnit;

class BusTimingFeature {
public:
    BusTimingFeature(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build) : panels_(panels), status_(status), workspace_(workspace), build_(build) {}
    void pick();  // the peripheral, then ask()
    bool key(const SDL_KeyboardEvent& k);

private:
    struct Ui;
    void ask(const std::shared_ptr<const TimingUnit>& unit);
    void fill(bool front);
    double clock_of(const TimingUnit& unit) const;  // as the project's CubeMX file says it (0: it does not)
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::shared_ptr<Ui> ui_;
    std::map<std::string, std::string> typed_;  // by the peripheral: what was last asked of it
};

}  // namespace blit
