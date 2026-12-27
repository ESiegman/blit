#pragma once
// What a USB device is, to someone who works on boards: a debug probe
// (ST-LINK, J-Link, CMSIS-DAP, Espressif's USB-Serial/JTAG, Black Magic),
// an FPGA's programmer (an FTDI chip, Digilent's), a chip's boot ROM, or a
// serial bridge; named from a table of vendor and product ids (data, in
// probes.cpp, each id with where it comes from). "Choose the probe…"
// (appprobe.cpp) lists them as rows, a probe and its serial port as one,
// and writes the one chosen into the run configuration's `board` object.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "json.hpp"
#include "usb.hpp"

namespace blit {

// What a row is: a debug probe, an FPGA's programmer, a boot ROM, a serial
// port alone, or (only when there is nothing else) some other device.
enum class ProbeRole : u8 { kProbe, kFpga, kBoot, kSerial, kOther };

// What a device's serial number is worth: its own; its own, but 12 bytes of
// binary that each tool writes in its way (an ST-LINK V2's: probe_location);
// one that changes from one plugging in to the next; or the same on every one.
enum class ProbeSerial : u8 { kOwn, kBinary, kChanges, kNone };

// An entry of the table: a device whose ids are vid and pid (pid's bits in
// mask: 0xffff, that pid alone), and, where it is set, whose manufacturer
// or product string has `says` in it.
struct ProbeKind {
    u16 vid, pid, mask;
    const char* says;  // "" for any
    const char* kind;  // the board object's probe.kind: "stlink", "jlink", "cmsis-dap", "esp-usb-jtag", "blackmagic", "ftdi", ...
    const char* name;  // what the row calls it: "ST-LINK V3E"
    ProbeRole role;
    // Which of its serial ports is the console: "" the first, "last" the
    // last (an FT2232's channel B), else the one whose interface's name has
    // it in; and the one that is the probe's GDB server, by the same rule.
    const char* console = "";
    const char* gdb = nullptr;
    ProbeSerial serial = ProbeSerial::kOwn;
    const char* volume = "";  // the volume a boot ROM shows to copy a .uf2 to
};

// The entry a device is, or null: the first that matches in the table;
// then any device whose product or an interface's name says "CMSIS-DAP"
// (which the CMSIS-DAP specification asks a probe's product string to
// have), as an entry of kind "cmsis-dap" named by its product string.
const ProbeKind* probe_kind(const UsbDevice& d);
// The entry a board's probe is by its ids (a board keeps no product string:
// a Digilent's chip is the plain chip), or null. What of a probe differs from
// the others' is a field of its entry, never its ids compared somewhere.
const ProbeKind* probe_kind(const Board& b);
// The board's probe's: whose serial number says which one it is.
ProbeSerial probe_serial(const Board& b);
// Whether the board is reached through its chip's boot ROM (which has no
// serial port, and is gone once the program runs); and whether that is ST's
// DfuSe, which writes at an address and erases.
bool board_boot_rom(const Board& b);
bool board_dfuse(const Board& b);
// The board as dfu-util reaches it, whose probe may be another device: an
// STM32's debugged by an ST-LINK (or with none named) by its boot ROM's ids,
// another chip's by none (dfu-util takes the one DFU device there is).
Board board_by_dfu(Board b);

// A row of the picker: a device, named, with its serial number and its
// serial port (the console; for Black Magic, the UART port, with its GDB
// server's port in `gdb`).
struct ProbeRow {
    ProbeRole role = ProbeRole::kOther;
    std::string kind;    // as ProbeKind::kind; "serial" for a port alone, "usb" for another device
    std::string name;    // "ST-LINK V3", "CP210x serial bridge (Silicon Labs CP2102N USB to UART Bridge Controller)"
    std::string serial;  // as the tools take it (an ST-LINK V2's binary one in hex, as probe-rs has it)
    std::string usb;     // "0483:374e"
    std::string port;    // its console's path, if it has one
    std::string gdb;     // Black Magic's GDB server port
    std::string host;    // the machine it is on ("" here)
    std::string text;    // the row as the picker shows it
    // A row of the Boards view (flash.cpp, from openFPGALoader): the board
    // it names (-b) or the cable it is on (-c), written into the board's
    // flash object with the tool.
    std::string fpga_board, fpga_cable;
    std::string fpga_flash;  // or its whole flash object (fpgaboards.hpp's `load`), for a board known by its USB name
    // A microcontroller board known by its USB (mcuboards.hpp): its chip,
    // and run.json's flash object for it there ("": its probe loads it).
    std::string chip, load;
    std::string part;  // the part on that board ("xc7a35tcpg236-1"), where the board is known
};

// The rows for these devices: each device the table names, and each other
// device with a serial port; the rest (keyboards, cameras: hubs never)
// only when there is nothing else. Probes and programmers first, then boot
// ROMs, then ports alone; by name and serial number within each. `host`:
// the machine they are on, which each row says ("" here).
std::vector<ProbeRow> probe_rows(const std::vector<UsbDevice>& devices, const std::string& host = {});

// The USB devices of the machine `root` is on: this one's (usb_list), or
// on another machine its agent's (blit-agent --usb), waiting for its
// connection. False, with why ("Cannot list the USB devices on box"), when
// they cannot be had. A worker's call.
bool usb_list_at(const std::string& root, std::vector<UsbDevice>* out, std::string* why);

// Where a board's probe is plugged in, as OpenOCD's `adapter usb location`
// takes it ("6-3"; libusb's bus-port.port), for a probe OpenOCD cannot be
// trusted to find by its serial number: an ST-LINK V2, whose serial number
// is 12 bytes of binary that OpenOCD reads in a language of its own (the
// lab box's clone answers it with another serial number than the
// system's, 2026-11-24: "37FF6706..." to OpenOCD, "6068C3BF..." as
// written). Of these devices, the one whose ids and serial number (as the
// picker writes it) are the board's; "" for another probe, or none found.
// And ST's DFU boot ROM, whose serial number is not its own (dfu-util's -p):
// the one plugged in, else the one with the board's serial number. An
// ST-LINK V2 whose serial number matches none, the one plugged in: a
// clone gives another at another plugging in.
std::string probe_location(const Board& b, const std::vector<UsbDevice>& devices);
// The same, the devices listed where the folder is (usb_list_at): into
// b->probe_location, for OpenOCD (openocd_adapter) and dfu-util; an
// ST-LINK V2's serial number as it is now into b->probe, for probe-rs.
void probe_locate(Board* b, const std::string& root);
// Whether that looks at the devices at all: another probe is known by its
// own serial number. (On another machine the listing is waited for: a
// worker's, probe_located in deviceaccess.hpp.)
bool probe_moves(const Board& b);


// The configuration named `config` in a .blit/run.json's text with its
// board's probe and port set to the row's (probe.kind, probe.serial,
// probe.usb, probe.gdb; serial.port; a serial port alone has no probe,
// but for a Pico SDK's, the board itself), each member of the board the row has
// nothing for removed and the rest of the file kept as it was written:
// its other configurations, members, order, spacing and comments-free
// layout. A board object is made if it has none. A microcontroller board
// blit knows by its USB sets its chip and flash tool where the board says
// neither. A row of the Boards view
// sets the flash tool too ("openfpgaloader", with its board or cable; the
// flash object's other members kept). False (and why) when the text is not
// such a file or has no such configuration.
bool board_set_probe(std::string& text, std::string_view config, const ProbeRow& row, std::string* why);
// A string member of the board of the configuration called `config` in a
// run.json's text set (the board made if it has none): "svd" to a pack's.
bool board_set_text(std::string& text, std::string_view config, std::string_view key, const std::string& value, std::string* why);

// The probes plugged in that go with a board that names none, the best
// alone: those of the kind its chip's own boards carry (an STM32's
// ST-LINK, an nRF's J-Link), else any that can drive it; of a Zephyr
// build's, only those one of its runners drives. One: it is the board's.
// Several: which is not known. None for a board whose chip is not known.
std::vector<ProbeRow> probes_for(const Board& b, const std::vector<ProbeRow>& rows);
// A row's probe (and its console, where the board names none) made the board's.
void board_on(Board* b, const ProbeRow& row);

// Whether a board is a microcontroller's, as far as it says: flashed with no
// FPGA's tool, board or cable, and naming a chip, a probe that is no FTDI cable, or a tool.
bool board_mcu(const Board& b);

// What a board's probe is called (the table's name for its ids, else its
// kind) and its serial number; "" when it has no probe.
std::string board_probe_text(const Board& b);

}  // namespace blit
