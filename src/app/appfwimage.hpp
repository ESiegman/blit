#pragma once
// Firmware images: opened, compared, read back from the board, disassembled;
// MCUboot's slots and signing; a heap trace's call sites not freed
// (appfwimage.cpp, appmcuboot.cpp, appheaptrace.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class FwImageFeature {
public:
    FwImageFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                   DebugAccess& debug, DeviceAccess& devices)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), devices_(devices) {}
    bool path(const std::string& path);
    bool open(const std::string& path);
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    void compare_ask();
    void readback();
    std::string dump();
    void heap_trace_show();  // ESP-IDF's heap trace dump in the tab in front
    void mcuboot_sign();
    void mcuboot_pick();
    void mcuboot_slots();

private:
    struct FwUi;
    void fill(u64 id, i64 at);
    void disassemble(const std::string& elf, u16 machine, const std::string& name, u64 addr, u64 len);  // (d on a function: its instructions, by the toolchain's objdump, in a tab)
    std::string board_image();
    std::string mcuboot_key();
    void mcuboot_show_file(const std::string& path);
    void mcuboot_slots_read(u64 a, u64 b, u64 size);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    DeviceAccess& devices_;
    std::shared_ptr<FwUi> fwui_;
    std::string mcuboot_sign_cmd_, mcuboot_slots_;  // (the last typed)
};

}  // namespace blit
