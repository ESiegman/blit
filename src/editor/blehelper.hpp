#pragma once
// blit's BLE helper, blit_ble.py: bleak (MIT) run with a Python of blit's own
// venv (~/.local/share/blit/venvs/blit-ble), installed only once it is asked
// for (install.cpp's "blit-ble:python"). The script and its requirements.txt
// are written to ~/.local/share/blit/ble/ each time it is started. It speaks
// JSON lines out (read in ble.hpp), and takes commands a line each on its
// input. One process a connected device: it lets go of the device as it ends.
// Used by the BLE explorer (appble.cpp) and by device updates over Bluetooth
// (appdeviceupdate.cpp).
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "common.hpp"

namespace blit {

struct BleHelperAt {
    std::string dir, script, python;
};
// The helper written, and its Python there: "", or why not (*missing: bleak
// is not installed, for missing_note("blit-ble:python")).
std::string ble_helper(BleHelperAt* at, bool* missing);

class BleHelper {
public:
    // Started, connecting to a device; `notify` (on a thread of its own) when
    // there is something to take. Null, and why, if it does not start.
    static std::unique_ptr<BleHelper> connect(const BleHelperAt& at, const std::string& addr, std::function<void()> notify, std::string* why);
    ~BleHelper();  // end()
    // Told to quit, and waited for: a second at most, then stopped, and after
    // another killed. A worker's call (appdeviceupdate.cpp and appble.cpp:
    // bleending.hpp), once at most; send no more after it.
    void end();
    BleHelper(const BleHelper&) = delete;
    BleHelper& operator=(const BleHelper&) = delete;

    bool send(const std::string& line);  // "read 11", "writenr 11 00ff"... (false: it is not listening)
    struct Look {
        std::deque<std::string> lines;  // since the last take
        bool ended = false;
        int code = 0;
    };
    Look take();
    bool waiting() const;  // something is there to take
    bool ended() const;

private:
    BleHelper() = default;
    struct Shared;
    std::shared_ptr<Shared> s_;
    int to_ = -1;
    std::thread reader_;
};

}  // namespace blit
