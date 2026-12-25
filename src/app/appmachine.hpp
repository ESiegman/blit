#pragma once
// The Machine tab: this machine's (or a host's) CPU, memory, swap, free space
// and busiest processes, and each GPU's, looked at once a second while it is
// on show, and who holds a port or device: a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class UiPaint;
struct FrameDesc;
struct Theme;

class MachineFeature {
public:
    MachineFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PerfAccess& perf,
                   LayoutAccess& layout, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), perf_(perf), layout_(layout), session_(session) {}
    void choose();
    bool busy() const;
    void done();
    void fill(Doc& d);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the Machine tab's meters and strips, painted over their cells
    bool key(const SDL_KeyboardEvent& k);
    void shown();
    std::string dump(const std::string& arg);
    void wait(u64 n, bool more = false);
    void hold_pick();  // "Who holds a port or device…"
    void hold_wait();  // (the tests: until who holds it has been asked, 30 s at most)

private:
    struct MachineCame;  // (what a look at a machine, or something asked of it, came back with)
    struct MachineUi;
    void ask(std::function<MachineCame(std::stop_token)> work);
    void take(std::vector<MachineCame> came);
    void open(const std::string& host);
    void hold_ask(Doc& d);
    void look_holders(Doc& d);
    void restart(Doc& d, i32 pid, const std::string& command);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PerfAccess& perf_;
    LayoutAccess& layout_;
    SessionAccess& session_;
    std::shared_ptr<MachineUi> state_;
    std::string killed_;      // (the tests: the last K's pid and signal)
    std::string relaunched_;  // (the tests: the last R's command line and folder)
};

}  // namespace blit
