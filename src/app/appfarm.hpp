#pragma once
// The Board farm tab ("Show the board farm", appfarm.cpp): the boards a farm
// shares, who has each, and one reserved, its power switched, its console
// opened and firmware written to it, through the farm's own program
// (farm.hpp). A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "deviceaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FarmBoard;
struct FarmKind;
struct FarmSettings;
enum class FarmDo : u8;

class FarmFeature {
public:
    FarmFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, InputAccess& input, DeviceAccess& devices);
    ~FarmFeature();
    void open();                           // "Show the board farm"
    void act_on_mine(bool console);        // "Switch my farm board's power off and on", "Open my farm board's console"
    bool key(const SDL_KeyboardEvent& k);  // Enter, s, c, p, r
    void tick();                           // (while the tab is on show: the farms asked again now and then)
    int wait_ms() const;                   // (until then, -1 never)
    bool busy() const;                     // (asked, or doing something, by hand)
    std::string dump() const;              // (the tests: the tab's lines, joined by |)

private:
    struct FarmUi;
    FarmSettings settings() const;
    void look(bool by_hand, std::function<void()> then = {});
    void fill();
    bool row(const FarmKind** kind, FarmBoard* b) const;
    void act();
    void ask(const FarmKind& kind, const FarmBoard& b, FarmDo what);
    void write(const FarmKind& kind, const FarmBoard& b);
    void write_file(const FarmKind& kind, const FarmBoard& b, const std::string& part);
    std::string dir() const;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    InputAccess& input_;
    DeviceAccess& devices_;
    std::shared_ptr<FarmUi> ui_;
};

}  // namespace blit
