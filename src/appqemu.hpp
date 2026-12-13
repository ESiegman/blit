#pragma once
// "Debug the firmware under QEMU…", "Record the firmware under QEMU" and
// "Replay a QEMU recording…" (appqemu.cpp): a feature of its own, through
// AppCore.
#include "appcore.hpp"

namespace blit {

class QemuFeature {
public:
    explicit QemuFeature(AppCore& core) : core_(core) {}
    void record();  // "Record the firmware under QEMU": a run recorded to be stepped back through
    void debug_pick();  // "Debug the firmware under QEMU…": an ELF and a machine chosen, a run configuration written for it, F5
    void replay_pick();  // "Replay a QEMU recording…": the newest first, chosen when there are more

private:
    AppCore& core_;
};

}  // namespace blit
