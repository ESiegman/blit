// The rows "Choose the probe" lists for the USB devices plugged in
// (probes.hpp's probe_rows), from devices given here: none is read.
#include <cstdio>
#include <string>

#include "probes.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static UsbDevice device(u16 vid, u16 pid, const char* maker, const char* product, const char* serial, const char* port = "") {
    UsbDevice d;
    d.vid = vid, d.pid = pid;
    d.manufacturer = maker, d.product = product, d.serial = serial;
    if (*port) d.ports.push_back({port, 0, ""});
    return d;
}

static std::string rows(const std::vector<UsbDevice>& v) {
    std::string out;
    for (const ProbeRow& r : probe_rows(v)) out += (out.empty() ? "" : "|") + r.text;
    return out;
}

int main() {
    check("a device by its product's name", rows({device(0x1234, 1, "Maker", "Thing", "S1")}), "Thing  S1  1234:0001");
    check("a product that starts with a space (a SanDisk stick's)", rows({device(0x0781, 0x5591, " USB", " SanDisk 3.2Gen1", "0401")}), "SanDisk 3.2Gen1  0401  0781:5591");
    check("a maker that does, where there is no product", rows({device(0x1234, 1, " Maker ", "", "S1")}), "Maker  S1  1234:0001");
    check("a product of spaces only: the maker", rows({device(0x1234, 1, "Maker", "  ", "S1")}), "Maker  S1  1234:0001");
    check("both of spaces only", rows({device(0x1234, 1, " ", " ", "")}), "USB device  1234:0001");
    check("a serial port's", rows({device(0x1234, 1, "Maker", " Port", "S1", "/dev/ttyACM0")}), "Port  S1  /dev/ttyACM0");
    if (failed) std::printf("probes: %d failed\n", failed);
    else std::printf("probes: all passed\n");
    return failed != 0;
}
