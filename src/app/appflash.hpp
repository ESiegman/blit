#pragma once
// Flashing the board, and programming an FPGA (appflash.cpp, flash.hpp):
// its image found and hashed on a worker, then the tool run as a task; what
// each chip was last flashed with, for "only if changed": a feature of its
// own, through AppCore.
#include <functional>
#include <memory>

#include "appcore.hpp"

namespace blit {

enum class FlashMode : u8;

class FlashFeature {
public:
    explicit FlashFeature(AppCore& core) : core_(core) {}
    // (then: what waits for it, told whether it went well or was not needed;
    // config: a finder's Flash task, whose firmware it flashes: FirmwareFeature::board)
    void board(FlashMode mode, bool force, std::function<void(bool)> then = {}, const BuildTask* config = nullptr);
    bool busy() const;  // an image being found, or a flash running
    void sync();
    void ended(u64 doc, bool well, const std::string& kind);  // a run has ended (well: it exited 0, was not stopped, and said no failure; kind: its task's)
    void forget();  // the chip was written by something else (an erase, a debugger's load): what blit flashed last is not known to be there
    void under_reset();        // "Flash the board, connecting under reset"
    void debug_under_reset();  // "Debug the board, connecting under reset": flashed (if it is) and debugged so
    bool settle();             // (the tests: the build first, and the image found, waited for; false: not at its limit)
    std::string dump();        // (the tests: the board's flash object as read)

private:
    struct FlashUi;
    AppCore& core_;
    std::shared_ptr<FlashUi> flashui_;  // (made the first time)
};

}  // namespace blit
