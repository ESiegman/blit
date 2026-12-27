#pragma once
// Firmware on a board: its flash read back and compared with its image;
// MCUboot's slots and signing; a heap trace's call sites not freed
// (appfwimage.cpp, appmcuboot.cpp, appheaptrace.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

class BinaryFeature;  // (appbinary.hpp)
class Jobs;
struct FwImage;
struct JobSpec;

class FwImageFeature {
public:
    FwImageFeature(BinaryFeature& binary, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                   DebugAccess& debug, DeviceAccess& devices, TermAccess& terms);
    ~FwImageFeature();
    bool busy() const { return busy_ > 0; }
    void readback();  // the board's flash, compared with its image in the binary inspector (appbinary.hpp)
    void heap_trace_show();  // ESP-IDF's heap trace dump in the tab in front, else in what the monitors open have heard
    void mcuboot_sign();
    void mcuboot_pick();
    void mcuboot_slots();

private:
    std::string board_image();
    void readback_run(const Board& b, JobSpec spec, const std::string& size, const std::string& tool);
    std::string mcuboot_key();
    void mcuboot_show_file(const std::string& path);
    void mcuboot_slots_read(u64 a, u64 b, u64 size);
    void mcuboot_slots_dump(const Board& bd, const std::vector<std::pair<u64, u64>>& pieces, const std::function<void(std::vector<std::string>)>& show);
    BinaryFeature& binary_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    DeviceAccess& devices_;
    TermAccess& terms_;
    std::unique_ptr<Jobs> jobs_;  // (OpenOCD or esptool, reading the flash)
    int busy_ = 0;
    std::string reading_;  // (what is said while the flash is read back: gone once it has been)
    std::string mcuboot_sign_cmd_, mcuboot_slots_;  // (the last typed)
};

}  // namespace blit
