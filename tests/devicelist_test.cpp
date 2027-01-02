// The Devices tab's rows and text (devicelist.hpp), from canned USB lists,
// boards and claims: probes, FPGA cables, meters and instruments named and in
// order, each with the run configurations it is the board of and who uses
// it; what is not plugged in and what is on no USB list; and the programs
// outside blit that have a device open, read from lsof's, /proc's and
// ioreg's own output.
#include <cstdio>
#include <string>

#include "build.hpp"
#include "devicelist.hpp"
#include "ila.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

UsbDevice usb(u16 vid, u16 pid, const char* maker, const char* product, const char* serial, const char* location, std::vector<UsbPort> ports = {}) {
    UsbDevice d;
    d.vid = vid, d.pid = pid, d.manufacturer = maker, d.product = product, d.serial = serial, d.location = location, d.ports = std::move(ports);
    return d;
}

std::string outside(const std::vector<DeviceOutside>& v) {
    std::string s;
    for (const DeviceOutside& o : v) s += (o.port.empty() ? "at " + o.location : o.port) + " " + o.who.command + " " + std::to_string(o.who.pid) + "|";
    return s;
}

}  // namespace

int main() {
    DeviceHost here;
    here.usb = {
        usb(0x1d6b, 2, "Linux", "Hub", "", "1-0"),
        usb(0x046d, 0xc31c, "Logitech", "USB Keyboard", "", "1-9"),
        usb(0x0483, 0x374e, "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "1-1", {{"/dev/ttyACM0", 1, ""}}),
        usb(0x0403, 0x6010, "Digilent", "Digilent USB Device", "210319", "1-2", {{"/dev/ttyUSB0", 0, ""}, {"/dev/ttyUSB1", 1, ""}}),
        usb(0x1915, 0xc00a, "Nordic Semiconductor", "PPK2", "D9C5", "1-3", {{"/dev/ttyACM1", 1, ""}, {"/dev/ttyACM2", 3, ""}}),
        usb(0x1ab1, 0x04ce, "Rigol", "DS1054Z", "DS1ZA1", "1-4"),
        usb(0x10c4, 0xea60, "Silicon Labs", "CP2102N USB to UART Bridge Controller", "0001", "1-5", {{"/dev/ttyUSB2", 0, ""}}),
        usb(0x21a9, 0x1006, "Saleae", "Logic Pro 8", "", "1-6"),
        usb(0x1d50, 0x606f, "bytewerk", "candleLight USB to CAN adapter", "00AB", "1-7"),
    };
    here.usb[0].cls = 9;
    DeviceHost box;
    box.host = "box";
    box.why = "No connection to box";

    auto names = [](const std::vector<DeviceRow>& rows) {
        std::string s;
        for (const DeviceRow& r : rows) {
            s += std::string(device_kind_text(r.kind)) + " " + r.name + " " + r.id.serial;
            for (const DeviceBoard& b : r.boards) s += " [" + b.config + "]";
            if (!r.there) s += " (not there)";
            if (const std::string u = r.users(); !u.empty()) s += " <" + u + ">";
            s += "\n";
        }
        return s;
    };
    check("each named, by kind; hubs and keyboards left out", names(device_rows({here}, {}, {})),
          "Probe ST-LINK V3E 004D00283133510F37363734\n"
          "FPGA cable Digilent FT2232 (FPGA) 210319\n"
          "Meter Power Profiler Kit II D9C5\n"
          "Instrument DS1054Z DS1ZA1\n"
          "Analyzer Logic Pro 8 \n"
          "CAN candleLight USB to CAN adapter 00AB\n"
          "Serial port CP210x serial bridge (CP2102N USB to UART Bridge Controller) 0001\n");

    // Whose board each is, and who uses it.
    Board arm, fpga, away;
    arm.probe = "004D00283133510F37363734", arm.probe_kind = "stlink";
    fpga.flash = "openfpgaloader", fpga.probe = "210319";
    away.probe = "801005", away.probe_kind = "jlink";
    const std::vector<DeviceBoard> boards = {{"fw", "STM32F411CEUx", board_device(arm, {})}, {"top", "xc7a35t", board_device(fpga, {})}, {"motor", "nRF52840", board_device(away, {})}, {"there", "", board_device(arm, "box")}};
    auto claim = [](DeviceId d, DevicePart part, const char* what) {
        DeviceClaim c;
        c.device = std::move(d), c.part = part, c.what = what;
        return c;
    };
    DeviceId port1, scope;
    port1.ports = {"/dev/ttyUSB1"};
    scope.address = "192.168.1.50:5025";
    const std::vector<DeviceClaim> claims = {claim(board_device(arm, {}), DevicePart::kDebug, "debugging fw"), claim(port1, DevicePart::kPort, "the serial monitor on ttyUSB1"), claim(scope, DevicePart::kWhole, "the instrument 192.168.1.50")};
    auto hold = [](const char* port, const char* location, i32 pid, const char* command) {
        DeviceOutside o;
        o.port = port, o.location = location, o.who.pid = pid, o.who.command = command;
        return o;
    };
    here.outside = {hold("", "1-1", 400, "openocd"), hold("/dev/ttyACM0", "", 401, "minicom"), hold("/dev/ttyUSB1", "", 402, "blit"), hold("/dev/ttyUSB0", "", 403, "screen"), hold("", "1-4", 404, "python3"), hold("/dev/ttyACM1", "", 405, "ppk"), hold("/dev/ttyACM2", "", 405, "ppk")};
    const std::vector<DeviceRow> rows = device_rows({here, box}, boards, claims);
    // (openocd is the debug session's own server, and pid 402 has the port a
    // monitor of blit's has: neither is said twice.)
    check("boards and users", names(rows),
          "Probe ST-LINK V3E 004D00283133510F37363734 [fw] <debugging fw \xC2\xB7 minicom (pid 401)>\n"
          "FPGA cable Digilent FT2232 (FPGA) 210319 [top] <the serial monitor on ttyUSB1 \xC2\xB7 screen (pid 403)>\n"
          "Meter Power Profiler Kit II D9C5 <ppk (pid 405)>\n"
          "Instrument DS1054Z DS1ZA1 <python3 (pid 404)>\n"
          "Analyzer Logic Pro 8 \n"
          "CAN candleLight USB to CAN adapter 00AB\n"
          "Serial port CP210x serial bridge (CP2102N USB to UART Bridge Controller) 0001\n"
          "Board jlink 801005 [motor] (not there)\n"
          "Instrument 192.168.1.50:5025  <the instrument 192.168.1.50>\n");

    // The text.
    const DevicePage p = device_page({rows[0], rows[7]}, {here, box}, {"lab"}, [](const std::string& h) { return h.empty() ? std::string("this machine") : h; });
    check("the page", p.text,
          "Enter: what a device can do   x: its user lets go of it   r: look again   a: another machine's\n"
          "\n"
          "this machine\n"
          "  Probe  ST-LINK V3E  004D00283133510F37363734  ttyACM0  debugging fw \xC2\xB7 minicom (pid 401)  fw (STM32F411CEUx)\n"
          "  Board  jlink  801005                                   not plugged in                    motor (nRF52840)\n"
          "\n"
          "box\n"
          "  No connection to box\n"
          "\n"
          "lab  looking\xE2\x80\xA6");
    // (One long name moves its own row's columns, not all the rows'.)
    check("a long name", device_page({rows[0], rows[6]}, {here}, {}, [](const std::string&) { return std::string("this machine"); }).text.substr(96),
          "this machine\n"
          "  Probe        ST-LINK V3E  004D00283133510F37363734  ttyACM0  debugging fw \xC2\xB7 minicom (pid 401)  fw (STM32F411CEUx)\n"
          "  Serial port  CP210x serial bridge (CP2102N USB to UART Bridge Controller)  0001  ttyUSB2  free");
    std::string at;
    for (const int r : p.row_of) at += std::to_string(r) + " ";
    check("its rows", at, "-1 -1 -1 0 1 -1 -1 -1 -1 -1 ");
    DeviceHost none;
    check("nothing there", device_page({}, {none}, {}, [](const std::string&) { return std::string("this machine"); }).text.substr(96), "this machine\n  Nothing plugged in that blit knows");

    // Which FPGA is on a cable.
    ProbeRow basys;
    basys.role = ProbeRole::kFpga, basys.usb = "0403:6010", basys.serial = "210319", basys.name = "Basys 3 (xc7a35t)";
    here.fpga = {basys};
    const std::vector<DeviceRow> named = device_rows({here}, {}, {});
    check("the FPGA's board", named[1].fpga.empty() ? "" : named[1].fpga[0].name, "Basys 3 (xc7a35t)");

    // An instrument's address, and the device it is.
    std::string why;
    const DeviceId visa = scpi_device(scpi_address("USB0::0x1AB1::0x04CE::DS1ZA1::INSTR", &why));
    check("a VISA resource", visa.usb + " " + visa.serial, "1ab1:04ce DS1ZA1");
    check("a socket", scpi_device(scpi_address("192.168.1.50", &why)).address, "192.168.1.50:5025");
    check("a socket, IPv6", scpi_device(scpi_address("fe80::1%en0", &why)).address, "[fe80::1%en0]:5025");
    check("a serial port", scpi_device(scpi_address("/dev/ttyUSB0@9600", &why)).ports.at(0), "/dev/ttyUSB0");

    // The cable Vivado's hardware target is, by its serial number: Digilent's
    // targets end in the channel's letter, Xilinx's own cables' do not.
    check("Digilent's", ila_target_serial("localhost:3121/xilinx_tcf/Digilent/210183A8F2C1A"), "210183A8F2C1");
    check("Xilinx's", ila_target_serial("localhost:3121/xilinx_tcf/Xilinx/00001a2b3c4d01"), "00001a2b3c4d01");
    check("none", ila_target_serial(""), "");

    // Who has them open: lsof's fields, Linux's /proc, macOS's registry.
    const std::vector<UsbDevice> two = {here.usb[2], here.usb[3]};
    const std::string head = "blit-node /dev/ttyACM0 /dev/ttyACM0\nblit-node /dev/ttyUSB1 /dev/ttyUSB1\nblit-usb 1-1 /dev/bus/usb/001/005\n";
    check("lsof", outside(device_outside_read(head + "blit-lsof\np412\ncminicom\nLu\nf3u\ntCHR\nn/dev/ttyACM0\np77\ncblit\nLu\nf9u\ntCHR\nn/dev/ttyUSB1\np500\ncopenocd\nLu\nf6u\ntCHR\nn/dev/bus/usb/001/005\n", two, {77})),
          "/dev/ttyACM0 minicom 412|at 1-1 openocd 500|");
    check("/proc", outside(device_outside_read(head + "blit-proc\nblit-fd\n/proc/412/fd/3 /dev/ttyACM0\n/proc/500/fd/6 /dev/bus/usb/001/005\n/proc/500/fd/1 /dev/null\nblit-ps\n  412 u minicom -D /dev/ttyACM0\n  500 u /usr/bin/openocd -f x.cfg\n", two, {})),
          "at 1-1 openocd 500|/dev/ttyACM0 minicom 412|");
    const std::vector<UsbDevice> mac = {usb(0x0483, 0x374e, "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "0x01100000", {{"/dev/cu.usbmodem1103", 1, ""}})};
    check("ioreg", outside(device_outside_read("blit-node /dev/cu.usbmodem1103 /dev/cu.usbmodem1103\nblit-ioreg\n    |   \"locationID\" = 17825792\n    |   \"UsbExclusiveOwner\" = \"pid 612, openocd\"\n    |   \"locationID\" = 34603008\nblit-lsof\n", mac, {})),
          "at 0x01100000 openocd 612|");
    // (macOS 27.2's own order: the ST-Link's owner after its place, a hub's before it. The owner is the
    // device's whose lines it is among, not the one's before.)
    const std::vector<UsbDevice> stlinks = {usb(0x0483, 0x3748, "STMicroelectronics", "STM32 STLink", "", "0x02144000", {}), usb(0x0483, 0x374b, "STMicroelectronics", "STM32 STLink", "", "0x02200000", {})};
    const std::string ioreg =
        "blit-ioreg\n  | | | +-o STM32 STLink@02144000  <class IOUSBHostDevice, id 0x100069e3e, registered, matched, active, busy 0 (50 ms), retain 30>\n"
        "  | | |       \"locationID\" = 34881536\n";
    const std::string second = "  | +-o STM32 STLink@02200000  <class IOUSBHostDevice>\n  |   |   \"UsbExclusiveOwner\" = \"pid 61125, openocd\"\n  |   |   \"locationID\" = 35651584\n";
    check("ioreg, an owner before its place", outside(device_outside_read(ioreg + second, stlinks, {})), "at 0x02200000 openocd 61125|");
    check("ioreg, an owner after its place", outside(device_outside_read(ioreg + "  | | |       \"UsbExclusiveOwner\" = \"pid 7, probe-rs\"\n" + second, stlinks, {})), "at 0x02144000 probe-rs 7|at 0x02200000 openocd 61125|");
    check("no answer", outside(device_outside_read("", two, {})), "");
    // An ST-LINK/V2 on a Mac has no serial port, and its place is no path of Linux's: ioreg is asked all the same.
    check("a probe with no port, on a Mac", device_outside_script({stlinks[0]}).find("ioreg -p IOUSB") != std::string::npos ? "asked" : "not asked", "asked");
    check("nothing to ask of", device_outside_script({here.usb[0]}), "");

    // What is not this user's to open: a probe's USB node, a cable's second
    // port, a serial bridge's port; the bridge's own node is nobody's business
    // (its ports are its driver's). Said on the tab's rows and in a picker.
    const std::string shut =
        "blit-node /dev/ttyACM0 /dev/ttyACM0\nblit-usb 1-1 /dev/bus/usb/001/005\nblit-shut usb root 1-1 /dev/bus/usb/001/005\nblit-shut port dialout /dev/ttyUSB1\n"
        "blit-shut port dialout /dev/ttyUSB2\nblit-shut usb root 1-5 /dev/bus/usb/001/009\nblit-shut usb\nblit-lsof\nblit-shut port x /dev/ttyACM1\n";
    std::string list;
    for (const DeviceShut& s : device_shut_read(shut)) list += (s.port.empty() ? "at " + s.location + " " + s.node : s.port) + " " + s.group + "|";
    check("what is shut, read", list, "at 1-1 /dev/bus/usb/001/005 root|/dev/ttyUSB1 dialout|/dev/ttyUSB2 dialout|at 1-5 /dev/bus/usb/001/009 root|");
    here.shut = device_shut_read(shut);
    here.fpga.clear();
    const std::vector<DeviceRow> closed = device_rows({here}, boards, claims);
    auto texts = [](const std::vector<DeviceRow>& v) {
        std::string s;
        for (const DeviceRow& r : v)
            if (!r.shut_text().empty()) s += r.name.substr(0, 12) + ": " + r.shut_text() + "|";
        return s;
    };
    check("on the rows", texts(closed), "ST-LINK V3E: not yours to open|Digilent FT2: ttyUSB1 not yours to open|CP210x seria: not yours to open|");
    const std::string closed_page = device_page({closed[0], closed[6]}, {here}, {}, [](const std::string&) { return std::string("this machine"); }).text;
    check("the page: who has it and that it is shut", closed_page.find("debugging fw \xC2\xB7 minicom (pid 401) \xC2\xB7 not yours to open") != std::string::npos ? "both" : closed_page, "both");
    const std::vector<ProbeRow> picks = probe_rows(here.usb);
    auto says = [&](const std::vector<DeviceRow>& v, const char* name) {
        for (const ProbeRow& pick : picks)
            if (pick.name.starts_with(name)) {
                const DeviceSays s = device_says(v, pick);
                return s.note + " / " + s.why;
            }
        return std::string("no such row");
    };
    check("a picker's row: the one held", says(rows, "ST-LINK"), "in use: debugging fw \xC2\xB7 minicom (pid 401) / Another program has it open: close it there first");
    check("held by blit alone: lent", says(device_rows({DeviceHost{.host = {}, .usb = here.usb, .fpga = {}, .outside = {}, .shut = {}, .why = {}}}, {}, {claims[0]}), "ST-LINK"),
          "in use: debugging fw / Lent to a flash or a debug session that needs it");
    DeviceClaim monitor = claims[0];
    monitor.part = DevicePart::kPort, monitor.what = "the serial monitor on ttyACM9";
    check("a debugger before a serial monitor, however they came", says(device_rows({DeviceHost{.host = {}, .usb = here.usb, .fpga = {}, .outside = {}, .shut = {}, .why = {}}}, {}, {monitor, claims[0]}), "ST-LINK"),
          "in use: debugging fw \xC2\xB7 the serial monitor on tt\xE2\x80\xA6 / Lent to a flash or a debug session that needs it");
    DeviceClaim measuring = claims[0];
    measuring.what = "recording", measuring.busy = "a recording would be cut short";
    check("one that is not lent", says(device_rows({DeviceHost{.host = {}, .usb = here.usb, .fpga = {}, .outside = {}, .shut = {}, .why = {}}}, {}, {measuring}), "ST-LINK"),
          "in use: recording / Not lent now: a recording would be cut short");
    check("one that is shut: that first, and the fix", says(closed, "ST-LINK"),
          "not yours to open \xC2\xB7 in use: debugging fw \xC2\xB7 mini\xE2\x80\xA6 / \"Check the probe and serial port permissions\" says how");
    check("free, and the user's own", says(device_rows({DeviceHost{.host = {}, .usb = here.usb, .fpga = {}, .outside = {}, .shut = {}, .why = {}}}, {}, {}), "ST-LINK"), " / ");
    DeviceRow there = closed[6];
    there.id.host = "box";
    check("another machine's port: its group there", device_shut_why(there), "Not yours to open on box (/dev/ttyUSB2, group dialout). There, run sudo usermod -aG dialout $USER, then log in again");
    check("in a picker", device_says(there).why, "There: sudo usermod -aG dialout $USER, then log in again");
    there = closed[0];
    check("this machine's: the command that says", device_shut_why(there), "Not yours to open (/dev/bus/usb/001/005, group root): \"Check the probe and serial port permissions\" says how");
    there.id.host = "box";
    check("another machine's probe: a rule there", device_shut_why(there),
          "Not yours to open on box (/dev/bus/usb/001/005, group root). There, a udev rule gives it to you: SUBSYSTEMS==\"usb\", ATTRS{idVendor}==\"0483\", TAG+=\"uaccess\", MODE=\"0660\"");

    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
