#pragma once
// ESP-IDF's partition table and NVS (appesp.cpp), filesystem images built,
// flashed, unpacked and listed (appfsimage.cpp), and secure boot and flash
// encryption checked (appsecboot.cpp): a feature of its own, through
// AppCore.
#include "appcore.hpp"
#include "fsimage.hpp"

namespace blit {

struct EspPart;

class EspFeature {
public:
    explicit EspFeature(AppCore& core) : core_(core) {}
    void parts_show();
    void nvs_pick();
    void nvs_read_board();
    void secboot_show();  // ESP32 secure boot and flash encryption checked
    void secboot_make_key();
    void fs_build();
    void fs_flash();
    void fs_pick();
    void fs_read_board();

private:
    bool parts_find(std::vector<EspPart>* parts, std::string* from, u32* flash, std::vector<std::string>* errors);
    void nvs_show_file(const std::string& path);
    bool board(std::string* chip, std::string* port);
    void fs_partition_then(std::function<void(const EspPart&, FsKind)> fn);
    void fs_unpack(const std::string& image, FsKind kind, u32 size);
    AppCore& core_;
    struct FsLast {
        FsKind kind{};
        std::string out;
        u32 size = 0, offset = 0;
        bool esp = false;
        std::string name;
    } fs_last_;  // (the image last built or read)
};

}  // namespace blit
