#pragma once
// What blit's BLE helper (appble.cpp's blit_ble.py, through bleak) says, a
// JSON object a line: the devices a scan found, and a connected device's
// services and characteristics, their values as they are read and as they
// notify, writes done and errors. Read here, apart from the tab that shows
// it, so that what a device names itself and sends cannot do more than be
// shown, each on a line (fuzz/ble.cpp).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "seqtrace.hpp"

namespace blit {

struct BleDevice {
    std::string addr, name, services;  // services: the first 8 of each UUID, ", " between
    i64 rssi = 0;
};
struct BleScan {
    std::vector<BleDevice> devices;  // (as the helper said them)
    std::string error;               // the helper's, if it gave one
};
BleScan ble_scan_read(std::string_view out);

struct BleChar {
    std::string service, uuid, desc;
    i64 handle = 0;
    std::vector<std::string> props;
    std::string value, error;  // value: its bytes in hex, as last read or notified
    bool notifying = false;
    u64 changes = 0;
    size_t room = 20;  // the most bytes a write without a response takes
};
struct BleLink {
    std::vector<BleChar> chars;
    std::vector<std::pair<std::string, std::string>> services;  // (uuid, description)
    std::string state = "Connecting\xE2\x80\xA6";
    BleChar* find(i64 handle);
};
// One line of the helper's, once connected, taken into the link; what to
// tell the user of it ("Wrote 6e400002"), or "".
std::string ble_take(BleLink* link, std::string_view line);

// A value's hex as shown: the hex, then its bytes in quotes when they are
// all printable, and as a number (little-endian) when there are 1 to 4.
std::string ble_printable(const std::string& hex);

// A line between blit and the helper: a command blit sent ("read H",
// "write H HEX", "writenr H HEX", "notify H", "stop H", "quit"), or one
// of the helper's.
struct BleLogLine {
    u64 ns = 0;
    bool sent = false;
    std::string line;
};
// The exchange as a sequence diagram (seqtrace.hpp), between "blit" and
// `device`: its commands as calls, the helper's answers as replies, the
// values it notifies as async messages, connecting, losing the device and
// errors as notes. Characteristics are named as the device describes them,
// else by the first 8 of their UUID: as `link` has them (the log is only the
// last of the exchange, and may begin after they were said).
std::vector<SeqMessage> ble_sequence(const std::vector<BleLogLine>& log, const std::string& device, const BleLink& link);

}  // namespace blit
