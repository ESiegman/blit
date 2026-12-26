// A USB device's descriptors (usbdesc.hpp): a CDC ACM and mass storage
// composite device built here as TinyUSB's examples lay one out, read
// whole and found right; then broken in the ways firmware breaks them.
#include <cstdio>
#include <string>

#include "usbdesc.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string b(std::initializer_list<int> v) {
    std::string s;
    for (const int x : v) s += static_cast<char>(x);
    return s;
}

static std::string device(int cls = 0xEF, int sub = 2, int proto = 1, int ep0 = 64) {
    return b({18, 1, 0x00, 0x02, cls, sub, proto, ep0, 0xFE, 0xCA, 0x01, 0x40, 0x00, 0x01, 1, 2, 3, 1});
}

// Configuration: IAD (0, 1) CDC; interface 0 CDC ACM (header, call
// management, ACM, union 0/1, EP 0x81 interrupt); interface 1 CDC data (EP
// 0x02 OUT, 0x82 IN bulk); interface 2 mass storage (0x03 OUT, 0x83 IN).
static std::string config(bool iad = true, int bulk = 64, int total_fix = 0, int nif = 3) {
    std::string body;
    if (iad) body += b({8, 0x0B, 0, 2, 2, 2, 0, 0});
    body += b({9, 4, 0, 0, 1, 2, 2, 0, 4});
    body += b({5, 0x24, 0x00, 0x20, 0x01}) + b({5, 0x24, 0x01, 0x00, 0x01}) + b({4, 0x24, 0x02, 0x02}) + b({5, 0x24, 0x06, 0, 1});
    body += b({7, 5, 0x81, 3, 8, 0, 16});
    body += b({9, 4, 1, 0, 2, 0x0A, 0, 0, 0}) + b({7, 5, 0x02, 2, bulk & 0xFF, bulk >> 8, 0}) + b({7, 5, 0x82, 2, bulk & 0xFF, bulk >> 8, 0});
    body += b({9, 4, 2, 0, 2, 8, 6, 0x50, 5}) + b({7, 5, 0x03, 2, bulk & 0xFF, bulk >> 8, 0}) + b({7, 5, 0x83, 2, bulk & 0xFF, bulk >> 8, 0});
    const int total = 9 + static_cast<int>(body.size()) + total_fix;
    return b({9, 2, total & 0xFF, total >> 8, nif, 1, 0, 0x80, 50}) + body;
}

static std::string problems(const UsbDescReport& r) {
    std::string out;
    for (const std::string& e : r.errors) out += (out.empty() ? "E: " : " | E: ") + e;
    for (const std::string& w : r.warnings) out += (out.empty() ? "W: " : " | W: ") + w;
    return out.empty() ? "none" : out;
}

int main() {
    UsbDescriptors d;
    d.device = device(), d.configs = {config()}, d.speed_mbps = 12;
    d.strings = {{1, "TinyUSB"}, {2, "TinyUSB Device"}, {3, "123456"}, {4, "TinyUSB CDC"}, {5, "TinyUSB MSC"}};
    UsbDescReport r = usb_desc_check(d);
    check("right", problems(r), "none");
    check("the summary", r.summary, "USB 2.0 full speed, 1 configuration (CDC ACM (serial) control, mass storage (SCSI, bulk-only))");
    check("the tree's first lines", r.tree.substr(0, r.tree.find("    - CDC header")),
          "- **Device** cafe:4001 \"TinyUSB Device\" by \"TinyUSB\", USB 2.0 at full speed, class miscellaneous (interface associations), release 1.0, EP0 64 bytes, serial \"123456\"\n"
          "- **Configuration 1**: 98 bytes, 3 interfaces, bus-powered, 100 mA\n"
          "  - Interface association: interfaces 0 to 1, CDC ACM (serial) control\n"
          "  - Interface 0: CDC ACM (serial) control \"TinyUSB CDC\", 1 endpoint\n");
    check("an endpoint's line", r.tree.find("    - Endpoint 0x81 IN 1: interrupt, 8 bytes, interval 16\n") != std::string::npos ? "yes" : r.tree, "yes");
    check("the union's line", r.tree.find("    - CDC union: control 0, data 1\n") != std::string::npos ? "yes" : r.tree, "yes");

    d.configs = {config(false)}, d.device = device(0, 0, 0);
    check("composite without its IAD", problems(usb_desc_check(d)),
          "E: CDC interfaces 0 and 1 are not in an interface association: Windows binds them as two devices, and the serial port does not appear");
    d.configs = {config(true, 64)}, d.device = device(0, 0, 0);
    check("an IAD with class 0", problems(usb_desc_check(d)), "W: interface associations, but the device's class is not 0xEF/2/1: Windows may not read them");
    d.device = device(), d.speed_mbps = 480;
    check("full-speed packet sizes at high speed", problems(usb_desc_check(d)).substr(0, 102), "E: endpoint 0x02 (bulk): 64 bytes; at high speed a bulk endpoint's must be 512 | E: endpoint 0x82 (bul");
    d.configs = {config(true, 512)};
    check("512 at high speed: right", problems(usb_desc_check(d)), "none");
    d.speed_mbps = 12;
    d.configs = {config(true, 64, 2, 4)};
    check("lengths and counts that do not add up", problems(usb_desc_check(d)), "E: wTotalLength says 100 bytes, the descriptors come to 98 | E: bNumInterfaces says 4, 3 are there");
    d.configs = {config()}, d.device = device(0xEF, 2, 1, 7);
    d.device[16] = 0;
    check("EP0 and no serial", problems(usb_desc_check(d)),
          "E: bMaxPacketSize0 7 is not 8, 16, 32 or 64 (9 at SuperSpeed) | W: no serial number string: two of these boards plugged in look alike (and Windows makes a new COM port for each USB port it meets)");
    std::string twice = config();
    twice[twice.size() - 5] = static_cast<char>(0x82);  // (MSC's IN endpoint made 0x82, the CDC data's)
    d.device = device(), d.configs = {twice};
    check("an endpoint used twice", problems(usb_desc_check(d)), "E: endpoint 0x82 is used by two interfaces");
    std::string cut = config();
    cut[9 + 8 + 9] = 100;
    d.configs = {cut};
    check("a length past the end", problems(usb_desc_check(d)).substr(0, 82), "E: a descriptor at byte 26 has bLength 100, past the configuration's end | E: inte");
    // (A count that runs past the last number there is: said, and the check ends.)
    std::string far = config();
    far[9 + 2] = 2, far[9 + 3] = static_cast<char>(255);
    d.configs = {far};
    check("an association past interface 255", problems(usb_desc_check(d)).substr(0, 79), "E: an interface association names interfaces 2 to 256: their numbers end at 255");
    // (USB 2.01, as an ESP32-S3's USB Serial/JTAG says it is, and release 1.01: two digits after the point.)
    d.configs = {config()}, d.device = device(), d.device[2] = 0x01, d.device[12] = 0x01, d.device[13] = 0x01;
    {
        const UsbDescReport v = usb_desc_check(d);
        check("2.01", v.summary.substr(0, 8), "USB 2.01");
        check("release 1.01", v.tree.find("release 1.01,") != std::string::npos ? "yes" : v.tree.substr(0, 200), "yes");
    }
    // Two configurations, the second CDC alone: one function, no association needed, whatever the first holds.
    {
        std::string body = b({9, 4, 0, 0, 1, 2, 2, 0, 0}) + b({5, 0x24, 0x06, 0, 1}) + b({7, 5, 0x81, 3, 8, 0, 16}) + b({9, 4, 1, 0, 2, 0x0A, 0, 0, 0}) + b({7, 5, 0x02, 2, 64, 0, 0}) + b({7, 5, 0x82, 2, 64, 0, 0});
        const std::string cdc = b({9, 2, 9 + static_cast<int>(body.size()), 0, 2, 2, 0, 0x80, 50}) + body;
        d.configs = {config(), cdc}, d.device = device(), d.device[17] = 2;
        check("a plain CDC configuration after a composite one", problems(usb_desc_check(d)), "none");
    }
    if (!failed) std::printf("usbdesc: all passed\n");
    return failed ? 1 : 0;
}
