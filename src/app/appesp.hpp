#pragma once
// ESP-IDF's partition table and NVS (appesp.cpp), filesystem images built,
// flashed, unpacked and listed (appfsimage.cpp), and secure boot and flash
// encryption checked (appsecboot.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "fsimage.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct EspPart;

class EspFeature {
public:
    EspFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices) {}
    void parts_show();
    void nvs_pick();
    void nvs_read_board();
    void secboot_show();  // ESP32 secure boot and flash encryption checked
    void secboot_make_key();
    void fs_build();
    void fs_flash();
    void fs_put(const DeviceClaim& want, const std::string& command);
    void fs_pick();
    void fs_read_board();
    // A filesystem partition's bytes read off the board into a file (then
    // fn), the partition picked where there are several.
    void fs_save_then(std::function<void(const std::string& file, const EspPart&, FsKind)> fn);
    bool here();  // the project is ESP-IDF's, or its board an ESP32
    // Its board, as esptool reads it: the run configuration's, else the chip
    // sdkconfig says on the port it is found on. False: not an ESP32's.
    bool board_of(Board* b);

private:
    bool parts_find(std::vector<EspPart>* parts, std::string* from, u32* flash, std::vector<std::string>* errors);
    void nvs_show_file(const std::string& path);
    std::string arduino_table(const std::string& root);
    bool board(std::string* chip, std::string* port);
    DeviceClaim claim(const std::string& port, std::string what) const;  // the board, on that port
    // A partition read off the board by `command` (told the file to write, on
    // the machine the project is on), then the file, here: `kept` in the cache.
    void part_read(const std::string& what, const EspPart& p, const std::string& kept, DeviceClaim claim, const std::function<std::string(const std::string& file)>& command,
                   std::function<void(const std::string& file)> then);
    void fs_partition_then(std::function<void(const EspPart&, FsKind)> fn);
    void fs_unpack(const std::string& image, FsKind kind);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    struct FsLast {
        FsKind kind{};
        std::string out;
        u32 size = 0, offset = 0;
        bool esp = false;
        std::string name;
    } fs_last_;  // (the image last built, well)
    std::string fs_typed_;  // (the kind, size and address last asked for)
};

}  // namespace blit
