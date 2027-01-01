#pragma once
// "Show the GPIO pins" (apppinlist.cpp): every pin the project uses, with
// its name and signal, the line that sets it, and at a board's stop the
// mode and level it is in: a feature of its own, through the parts of
// AppCore it takes, and the features that assign a pin.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DevicetreeFeature;
class IocFeature;

class PinListFeature {
public:
    PinListFeature(IocFeature& cubemx, DevicetreeFeature& devicetree, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug);
    ~PinListFeature();
    void show();
    void stopped();                       // (a board's session stopped: its registers read again)
    void saved(const std::string& path);  // (a file the names may be from: read again)
    bool key(const SDL_KeyboardEvent& k);  // Enter, a, r
    std::string dump() const;              // (the tests)

private:
    struct Ui;
    void read();       // the project's files
    void registers();  // the board's
    void fill();
    void assign(const std::string& pin, bool fpga);
    IocFeature& cubemx_;
    DevicetreeFeature& devicetree_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
