#pragma once
// Flashing the board, and programming an FPGA (appflash.cpp, flash.hpp): its
// image found and hashed on a worker, then the tool run as a task; what each
// chip was last flashed with, for "only if changed": a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>

#include "boardaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

enum class FlashMode : u8;
struct FlashPrepared;

class FlashFeature {
public:
    FlashFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, BoardAccess& board, DeviceAccess& devices)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), board_(board), devices_(devices) {}
    // (then: what waits for it, told whether it went well or was not needed;
    // config: a finder's Flash task, whose firmware it flashes: FirmwareFeature::board;
    // or a run configuration, its board's image made already: nothing is built
    // first; under_reset: this flash's probe connects with the chip in reset)
    void board(FlashMode mode, bool force, std::function<void(bool)> then = {}, const BuildTask* config = nullptr, bool under_reset = false);
    // The board of one run configuration flashed for a script (apphwscripts.cpp),
    // which build_first builds first: `may` asked again right before the
    // tool starts (hardware may have been disarmed since), `done` told once
    // the board is given back: "" it went well (or was not needed), or why not.
    void script(const BuildTask& config, bool force, std::function<bool()> may, std::function<void(std::string why)> done);
    bool running() const;  // an image being found, its device asked for, or a flash running
    bool busy() const;  // an image being found, or a flash running
    void ended(u64 doc, bool well, const std::string& kind);  // a run has ended (well: it exited 0, was not stopped, and said no failure; kind: its task's)
    void synthesis_over(const std::string& name, bool well);  // an FPGA's build has ended: a bitstream left by one that failed is not fetched and loaded
    void forget();  // the chip was written by something else (an erase, a debugger's load): what blit flashed last is not known to be there
    void under_reset();        // "Flash the board, connecting under reset"
    void debug_under_reset();  // "Debug the board, connecting under reset": flashed (if it is) and debugged so
    bool settle();             // (the tests: the build first, and the image found, waited for; false: not at its limit)
    std::string dump();        // (the tests: the board's flash object as read)

private:
    struct FlashUi;
    bool place(std::string* at, std::string* why) const;
    DeviceClaim claim(const BuildTask& c) const;
    void borrow(const BuildTask& c, std::function<void(const std::string& why)> go);
    void look(const std::string& root, const BuildTask& c, const std::string& tool, bool guessed, FlashMode mode, bool force);
    void ready(const std::shared_ptr<FlashPrepared>& p);
    void over(bool well, const std::string& why = {});
    bool left(const std::string& root);  // another folder is open than the one the flash was for: called off, and said
    bool promised() const;               // something waits for a flash that has not begun: its build or its probe comes first
    void prepare_for(BuildTask c, FlashMode mode, bool force, bool made = false);  // (made: its image is, nothing built first)
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    BoardAccess& board_;
    DeviceAccess& devices_;
    std::string synthesis_failed_;      // the last one, if it did: its folder, its name
    std::shared_ptr<FlashUi> flashui_;  // (made the first time)
};

}  // namespace blit
