#pragma once
// What the board's flash will hold, before it is flashed (flashlayout.hpp):
// "Show the flash layout" draws the bitstream, the bootloader, the firmware
// and the room kept for each as one flash, with what cannot work; and after
// each build the layout is checked again, and each memory region that the
// linker found too small, or nearly full, is warned of (regionuse.hpp).
// A feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FlashAsk;

class FlashLayoutFeature {
public:
    FlashLayoutFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build);
    ~FlashLayoutFeature();
    FlashLayoutFeature(const FlashLayoutFeature&) = delete;
    FlashLayoutFeature& operator=(const FlashLayoutFeature&) = delete;

    void show();
    // A task's run has ended (its kind, its output, when it started, in seconds since 1970).
    void built(const std::string& kind, const std::string& log, int status, i64 started_at);
    bool busy() const;
    std::string dump() const;  // (the tests: the layouts and what is wrong with them, the regions)

private:
    struct Ui;
    FlashAsk ask() const;
    void problems(bool quiet);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::unique_ptr<Ui> ui_;
};

}  // namespace blit
