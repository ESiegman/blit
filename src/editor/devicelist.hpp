#pragma once
// The hardware on the desk as one list (the Devices tab, appdevices.cpp):
// debug probes, FPGA cables, boot ROMs, serial ports, meters, instruments,
// logic analyzers and CAN adapters, on this machine and on others, each with
// the boards of the run configurations it reaches and who is using it: what
// of blit's (devicedesk.hpp's claims), and which programs outside it
// (holders.hpp), and whether it is this user's to open. Made here, as rows and then as the tab's text, from what a
// worker read of each machine; nothing here runs a program.
#include <string>
#include <string_view>
#include <vector>

#include "devicedesk.hpp"
#include "holders.hpp"
#include "probes.hpp"
#include "scpi.hpp"

namespace blit {

enum class DeviceKind : u8 { kProbe, kFpga, kBoot, kMeter, kInstrument, kAnalyzer, kCan, kSerial, kBoard, kOther };
const char* device_kind_text(DeviceKind k);  // "Probe", "FPGA cable", ...

// A device that is neither a probe nor a serial bridge (probes.cpp's table
// has those), by its vendor id (pid 0: any of that vendor's) or by a word of
// its product string: a row of the table in devicelist.cpp for a new one.
struct BenchKind {
    u16 vid, pid;
    const char* says;  // in the product string ("" any)
    const char* name;  // "" its product string
    const char* kind;  // DeviceId::kind
    DeviceKind role;
};
const BenchKind* bench_kind(const UsbDevice& d);
// The device at an instrument's address (scpi.hpp): a serial port, a USB one
// (a VISA resource's ids and serial number, or /dev/usbtmcN's as Linux has
// them), else the address itself.
DeviceId scpi_device(const ScpiAddress& a);
// The claim on a CAN bus (can.hpp): its adapter by its serial port
// ("slcan:/dev/ttyACM0"), or an interface by its name.
DeviceClaim can_bus_claim(const std::string& bus);

// A program outside blit that has a device open.
struct DeviceOutside {
    std::string port;      // the port, by the path the list has ("": the device itself)
    std::string location;  // the device's (UsbDevice::location), for the device itself
    Holder who;
};

// A port, or the device itself, that this user may not open (Linux: its
// node's owner, group and mode, and any ACL udev gave it).
struct DeviceShut {
    std::string port;      // the port, by the path the list has ("": the device itself)
    std::string location;  // the device's (UsbDevice::location), for the device itself
    std::string node;      // the file that is shut ("/dev/bus/usb/001/005"), for the device itself
    std::string group;     // whose group has it ("dialout", "root")
};

// One machine, as its worker read it.
struct DeviceHost {
    std::string host;  // ("" this one)
    std::vector<UsbDevice> usb;
    std::vector<ProbeRow> fpga;  // the FPGA boards openFPGALoader sees there (boards.hpp)
    std::vector<DeviceOutside> outside;
    std::vector<DeviceShut> shut;
    std::string why;   // it could not be asked
};

// A run configuration's board.
struct DeviceBoard {
    std::string config;  // the configuration's name
    std::string chip;
    DeviceId device;
};

struct DeviceRow {
    DeviceKind kind = DeviceKind::kOther;
    std::string name;
    DeviceId id;
    std::string location;             // where it is plugged in ("" it is not on USB, or not there)
    bool there = true;                // false: a board's, which is not plugged in
    ProbeRow probe;                   // as the probe picker has it (kind "": it is none of its rows)
    std::vector<ProbeRow> fpga;       // the FPGA boards it may be the cable of
    std::vector<DeviceBoard> boards;  // the run configurations it is the board of
    std::vector<DeviceClaim> used;    // by blit
    std::vector<DeviceOutside> outside;  // by other programs (what holds a part blit itself has, a debugger's server, left out)
    // What it is used for, in words: "debugging fw · openocd (pid 412)"; "" when it is free.
    std::string users() const;
    std::vector<DeviceShut> shut;  // what of it is not this user's to open (the device itself only where blit's tools open that)
    // "not yours to open", "ttyACM0 not yours to open" where a probe's port alone is shut; "" when it is theirs.
    std::string shut_text() const;
};
// Every row, machine by machine in the order given, probes first; then the
// boards whose probe is not plugged in, and what is in use that no USB list
// has (an instrument on the network, a CAN interface, a port by its path).
std::vector<DeviceRow> device_rows(const std::vector<DeviceHost>& hosts, const std::vector<DeviceBoard>& boards, const std::vector<DeviceClaim>& claims);

// Why a device may not be had, for where one is chosen: a few words beside
// its row ("in use: debugging fw", "not yours to open"), and what to do about
// it, short enough for the line under a list. Both "" for one that is free and the user's own.
struct DeviceSays {
    std::string note, why;
};
DeviceSays device_says(const DeviceRow& r);
// The same of a probe picker's row, by the device of `rows` it is.
DeviceSays device_says(const std::vector<DeviceRow>& rows, const ProbeRow& p);
// How to be let open what is shut of it, in full ("" when nothing is): the
// command that checks this machine, or for another one's what to run there.
std::string device_shut_why(const DeviceRow& r);

// The tab's text: a heading for each machine and a line for each row,
// `row_of` the row on each line (-1: none). `machine`: a host's name as the
// user knows it. `looking`: the machines still being asked.
struct DevicePage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<int> row_of;
};
DevicePage device_page(const std::vector<DeviceRow>& rows, const std::vector<DeviceHost>& hosts, const std::vector<std::string>& looking, std::string (*machine)(const std::string& host));

// The script (sh) that asks a machine which programs have these devices
// open: its serial ports, and (Linux) their USB nodes, by lsof or /proc;
// and on macOS, the program that holds a USB device for itself, as
// IOKit's registry says it; and which of them this user may not open. What
// it printed, read. (BLIT_USB_ROOT and BLIT_USB_DEV, usb.hpp, hold there
// too.) `own`: the process ids
// that are blit's (its serial tabs'), left out.
std::string device_outside_script(const std::vector<UsbDevice>& devices);
std::vector<DeviceOutside> device_outside_read(std::string_view out, const std::vector<UsbDevice>& devices, const std::vector<i32>& own);
std::vector<DeviceShut> device_shut_read(std::string_view out);

}  // namespace blit
