// libFuzzer: what blit's BLE helper says (ble.hpp), a JSON object a line:
// read as a scan's devices, and taken line by line into a connected
// device's services and characteristics, each value shown as the tab does.
#include <cstdint>
#include <string>

#include "ble.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    for (const blit::BleDevice& d : blit::ble_scan_read(in).devices) (void)d.services;
    blit::BleLink link;
    std::string_view rest = in;
    while (!rest.empty()) {
        const size_t nl = rest.find('\n');
        (void)blit::ble_take(&link, rest.substr(0, nl));
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
    }
    for (const blit::BleChar& c : link.chars) (void)blit::ble_printable(c.value);
    (void)blit::ble_printable(std::string(in.substr(0, 64)));
    return 0;
}
