#include "probes.hpp"

#include "fpgaboards.hpp"
#include "mcuboards.hpp"

#include "json.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "zephyrproj.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

using enum ProbeRole;

// What each device is, by its ids: the first entry that matches. Each id
// is from a tool's own table or the vendor's firmware, named beside it
// (the tag and file; the line where it helps). Debug probes, then FPGA
// programmers, boot ROMs and serial bridges.
const ProbeKind kKinds[] = {
    // ST-LINK, 0483: probe-rs 0.32.0 probe-rs/src/probe/stlink/usb_interface.rs
    // USB_PID_EP_MAP (lines 22-31), and OpenOCD 0.12.0
    // src/jtag/drivers/stlink_usb.c (lines 78-86) and tcl/interface/stlink.cfg
    // (line 11, hla_vid_pid). Nucleo and Discovery boards carry a V2-1 or a
    // V3E, whose product string is the same as a stand-alone one's.
    {0x0483, 0x3744, 0xffff, "", "stlink", "ST-LINK V1", kProbe},
    {0x0483, 0x3748, 0xffff, "", "stlink", "ST-LINK V2", kProbe, "", nullptr, ProbeSerial::kBinary},
    {0x0483, 0x374b, 0xffff, "", "stlink", "ST-LINK V2-1", kProbe},
    {0x0483, 0x374a, 0xffff, "", "stlink", "ST-LINK V2-1", kProbe},  // (with audio, probe-rs)
    {0x0483, 0x3742, 0xffff, "", "stlink", "ST-LINK V2-1", kProbe},  // (no mass storage, probe-rs)
    {0x0483, 0x3752, 0xffff, "", "stlink", "ST-LINK V2-1", kProbe},  // (no mass storage, OpenOCD)
    {0x0483, 0x374e, 0xffff, "", "stlink", "ST-LINK V3E", kProbe},
    {0x0483, 0x374f, 0xffff, "", "stlink", "ST-LINK V3SET", kProbe},  // (OpenOCD's V3S; probe-rs's V3 with the bridge)
    {0x0483, 0x3753, 0xffff, "", "stlink", "ST-LINK V3", kProbe},     // (two virtual COM ports)
    {0x0483, 0x3754, 0xffff, "", "stlink", "ST-LINK V3E", kProbe},    // (no mass storage)
    {0x0483, 0x3757, 0xffff, "", "stlink", "STLINK-V3PWR", kProbe},   // (probe-rs)
    {0x0483, 0x374d, 0xffff, "", "stlink", "ST-LINK V3 boot loader", kBoot},  // (OpenOCD's STLINK_V3_USBLOADER_PID)
    // SEGGER J-Link, 1366: probe-rs 0.32.0 probe-rs/src/probe/jlink/mod.rs
    // (lines 1425-1452, from SEGGER's udev rules): the old ids 0101 to 0108
    // but 0106 (a serial port alone), and the new ones with bit 0x1000 and
    // bit 0x10 or 0x20 (a J-Link set to be a CMSIS-DAP, 1008, is neither:
    // its product string names it). openFPGALoader v1.2.0's --list-cables
    // has jlink_base 1366:0101, jlink 1366:0105 and jtrace_pro 1366:1020.
    {0x1366, 0x0101, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x0102, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x0103, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x0104, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x0105, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x0107, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x0108, 0xffff, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x1010, 0x1010, "", "jlink", "J-Link", kProbe},
    {0x1366, 0x1020, 0x1020, "", "jlink", "J-Link", kProbe},
    // The Raspberry Pi Debug Probe (a CMSIS-DAP): debugprobe-v2.3.1
    // src/usb_descriptors.c (line 50, 2e8a:000c; line 137, "Raspberry Pi");
    // the older Picoprobe, picotool 2.3.1
    // picoboot_connection/picoboot_connection.h (PRODUCT_ID_PICOPROBE).
    {0x2e8a, 0x000c, 0xffff, "", "cmsis-dap", "Raspberry Pi Debug Probe", kProbe},
    {0x2e8a, 0x0004, 0xffff, "", "cmsis-dap", "Picoprobe", kProbe},
    // Espressif's USB-Serial/JTAG, built into the ESP32-S3, C3, C6 and H2:
    // Espressif's OpenOCD v0.12.0-esp32-20260831
    // share/openocd/scripts/interface/esp_usb_jtag.cfg (line 8, adapter usb
    // vid_pid 0x303a 0x1001); openFPGALoader v1.2.0's --list-cables, esp32s3
    // 0x303a:1001. Its USB bridge firmware (on ESP-Prog-2 and others):
    // OpenOCD 0.12.0 tcl/interface/esp_usb_bridge.cfg (line 8, 303a:1002).
    {0x303a, 0x1001, 0xffff, "", "esp-usb-jtag", "Espressif USB-Serial/JTAG", kProbe},
    {0x303a, 0x1002, 0xffff, "", "esp-usb-bridge", "Espressif USB Bridge", kProbe},
    // Black Magic Probe: blackmagic v2.0.0 src/platforms/common/usb_descriptors.h
    // (lines 51-52, 1d50:6018; lines 423-427, "Black Magic Debug", "Black
    // Magic GDB Server", "Black Magic UART Port"); probe-rs 0.32.0
    // probe-rs/src/probe/blackmagic/mod.rs (lines 35-36).
    {0x1d50, 0x6018, 0xffff, "", "blackmagic", "Black Magic Probe", kProbe, "UART", "GDB"},
    // FTDI's chips, 0403: Linux v6.12 drivers/usb/serial/ftdi_sio_ids.h
    // (lines 22-27). Digilent's boards and cables say so in their product
    // string ("Digilent USB Device", "Digilent Adept USB Device": OpenOCD
    // 0.12.0 tcl/interface/ftdi/digilent_jtag_hs3.cfg line 9,
    // digilent-hs1.cfg line 7). openFPGALoader v1.2.0's --list-cables:
    // digilent 0x0403:6010 (interface A for JTAG; --list-boards gives
    // basys3 that cable), digilent_hs2 and digilent_hs3 0x0403:6014,
    // digilent_ft4232 0x0403:6011. The FT2232's channel B is the board's
    // UART, the last of its ports.
    {0x0403, 0x6010, 0xffff, "Digilent", "ftdi", "Digilent FT2232 (FPGA)", kFpga, "last"},
    {0x0403, 0x6011, 0xffff, "Digilent", "ftdi", "Digilent FT4232 (FPGA)", kFpga, "last"},
    {0x0403, 0x6014, 0xffff, "Digilent", "ftdi", "Digilent JTAG-HS2/HS3 (FPGA)", kFpga},
    {0x0403, 0x6010, 0xffff, "", "ftdi", "FTDI FT2232", kProbe, "last"},
    {0x0403, 0x6011, 0xffff, "", "ftdi", "FTDI FT4232", kProbe, "last"},
    {0x0403, 0x6014, 0xffff, "", "ftdi", "FTDI FT232H", kProbe},
    {0x0403, 0x6001, 0xffff, "", "ftdi-serial", "FTDI FT232R serial bridge", kSerial},
    {0x0403, 0x6015, 0xffff, "", "ftdi-serial", "FTDI FT-X serial bridge", kSerial},
    // The RP2040's and RP2350's boot ROMs (BOOTSEL), and the Pico SDK's
    // USB serial: picotool 2.3.1 picoboot_connection/picoboot_connection.h
    // (lines 19-25). Both are flashed with picotool (flash.cpp), which
    // finds the board by the SDK's serial number, its flash's unique ID.
    // (Seen on the owner's Pico through IOKit, 2026-11-23: 2e8a:000a
    // "Pico" A58565170D696C53 with /dev/cu.usbmodem1101 running blinky;
    // 2e8a:0003 "RP2 Boot" E0C9125B0D9B, no port, in BOOTSEL.)
    // (The RP2040's boot ROM's serial number is its version, the chip's git
    // reference and the ROM's, the same on every RP2040: boot ROM b2,
    // bootrom/usb_boot_device.c lines 428-429. It names no board.)
    {0x2e8a, 0x0003, 0xffff, "", "rp-boot", "RP2040 boot ROM", kBoot, "", nullptr, ProbeSerial::kNone, "RPI-RP2"},
    {0x2e8a, 0x000f, 0xffff, "", "rp-boot", "RP2350 boot ROM", kBoot, "", nullptr, ProbeSerial::kOwn, "RP2350"},
    {0x2e8a, 0x000a, 0xffff, "", "pico-serial", "Pico SDK USB serial (RP2040)", kSerial, "", nullptr, ProbeSerial::kOwn, "RPI-RP2"},
    {0x2e8a, 0x0009, 0xffff, "", "pico-serial", "Pico SDK USB serial", kSerial},
    // STM32's DfuSe boot ROM (system memory, BOOT0 high): dfu-util 0.11
    // doc/60-dfuse.rules (line 4). Flashed with dfu-util.
    // (Its serial number is the chip's IDCODE and more that changes:
    // probe_device.)
    {0x0483, 0xdf11, 0xffff, "", "dfu", "STM32 DFU boot ROM", kBoot, "", nullptr, ProbeSerial::kChanges},
    // WCH-Link: probe-rs 0.32.0's udev rules and wlink's src/usb.rs (8010,
    // its RISC-V mode; 8011 and 8012, its Arm modes, are CMSIS-DAPs and say
    // so); a WCH chip in its own boot loader: wchisp's README and udev rule.
    {0x1a86, 0x8010, 0xffff, "", "wch-link", "WCH-Link", kProbe},
    {0x4348, 0x55e0, 0xffff, "", "wch-isp", "WCH USB boot loader", kBoot, "", nullptr, ProbeSerial::kNone},
    {0x1a86, 0x55e0, 0xffff, "", "wch-isp", "WCH USB boot loader", kBoot, "", nullptr, ProbeSerial::kNone},
    // TI: the XDS110 on its LaunchPads (OpenOCD 0.12.0 contrib/60-openocd.rules;
    // a CMSIS-DAP too, its first port the board's UART), a Tiva LaunchPad's
    // ICDI (tcl/interface/ti-icdi.cfg), and an MSP430's: mspdebug's
    // util/usbutil.c, and the LaunchPads' eZ-FET lite.
    {0x0451, 0xbef3, 0xffff, "", "cmsis-dap", "TI XDS110", kProbe},
    {0x0451, 0xbef4, 0xffff, "", "cmsis-dap", "TI XDS110", kProbe},
    {0x1cbe, 0x02a5, 0xffff, "", "cmsis-dap", "TI XDS110", kProbe},
    {0x1cbe, 0x00fd, 0xffff, "", "ti-icdi", "TI Stellaris ICDI", kProbe},
    {0x2047, 0x0013, 0xffff, "", "msp-fet", "TI eZ-FET lite (MSP430)", kProbe, "last"},
    {0x2047, 0x0014, 0xffff, "", "msp-fet", "TI MSP-FET", kProbe, "last"},
    {0x2047, 0x0010, 0xffff, "", "msp-fet", "TI MSP-FET430UIF", kProbe},
    {0x0451, 0xf432, 0xffff, "", "ez430", "TI eZ430 (MSP430)", kProbe},
    // Nuvoton's Nu-Link and Cypress's older KitProg: OpenOCD 0.12.0
    // tcl/interface/nulink.cfg and kitprog.cfg. (KitProg3 is a CMSIS-DAP.)
    {0x0416, 0x511b, 0xffff, "", "nulink", "Nuvoton Nu-Link", kProbe},
    {0x0416, 0x511c, 0xffff, "", "nulink", "Nuvoton Nu-Link", kProbe},
    {0x0416, 0x511d, 0xffff, "", "nulink", "Nuvoton Nu-Link", kProbe},
    {0x0416, 0x5200, 0xffff, "", "nulink", "Nuvoton Nu-Link2", kProbe},
    {0x0416, 0x5201, 0xffff, "", "nulink", "Nuvoton Nu-Link2", kProbe},
    {0x04b4, 0xf139, 0xffff, "", "kitprog", "Cypress KitProg", kProbe},
    // AVR programmers that are no CMSIS-DAP: avrdude 8.1's avrdude.conf.
    {0x03eb, 0x2103, 0xffff, "", "avrisp", "Atmel JTAGICE mkII", kProbe},
    {0x03eb, 0x2104, 0xffff, "", "avrisp", "Atmel AVRISP mkII", kProbe},
    {0x03eb, 0x2106, 0xffff, "", "avrisp", "Atmel STK600", kProbe},
    {0x03eb, 0x2107, 0xffff, "", "avrisp", "AVR Dragon", kProbe},
    {0x03eb, 0x2110, 0xffff, "", "avrisp", "Atmel JTAGICE3", kProbe},
    {0x03eb, 0x2177, 0xffff, "", "avrisp", "MPLAB PICkit 4 (AVR mode)", kProbe},
    {0x03eb, 0x2180, 0xffff, "", "avrisp", "MPLAB SNAP (AVR mode)", kProbe},
    {0x04d8, 0x9012, 0xffff, "", "avrisp", "MPLAB PICkit 4", kProbe},
    {0x04d8, 0x9018, 0xffff, "", "avrisp", "MPLAB SNAP", kProbe},
    {0x04d8, 0x9036, 0xffff, "", "avrisp", "MPLAB PICkit 5", kProbe},
    {0x04d8, 0x9055, 0xffff, "", "avrisp", "MPLAB PICkit Basic", kProbe},
    {0x16c0, 0x05dc, 0xffff, "USBasp", "avrisp", "USBasp", kProbe},
    {0x1781, 0x0c9f, 0xffff, "", "avrisp", "USBtinyISP", kProbe},
    // A Teensy: teensy_loader_cli's own ids, 0478 its boot loader's (HalfKay).
    {0x16c0, 0x0478, 0xffff, "", "halfkay", "Teensy boot loader", kBoot, "", nullptr, ProbeSerial::kNone},
    // Silicon Labs CP210x: Linux v6.12 drivers/usb/serial/cp210x.c (lines
    // 170-174: ea60 the CP2102, CP2104 and CP2102N, ea70 the CP2105, ea71
    // the CP2108).
    {0x10c4, 0xea60, 0xffff, "", "cp210x", "CP210x serial bridge", kSerial},
    {0x10c4, 0xea70, 0xffff, "", "cp210x", "CP2105 serial bridge", kSerial},
    {0x10c4, 0xea71, 0xffff, "", "cp210x", "CP2108 serial bridge", kSerial},
    // WCH: Linux v6.12 drivers/usb/serial/ch341.c (lines 84-86: 5523,
    // 7522, 7523); the CH343 and CH9102, WCH's own ch343ser_linux driver
    // (commit b5515b9) driver/ch343.c (lines 2432, 2452).
    {0x1a86, 0x7523, 0xffff, "", "ch340", "CH340 serial bridge", kSerial},
    {0x1a86, 0x7522, 0xffff, "", "ch340", "CH340 serial bridge", kSerial},
    {0x1a86, 0x5523, 0xffff, "", "ch340", "CH341 serial bridge", kSerial},
    {0x1a86, 0x55d3, 0xffff, "", "ch340", "CH343 serial bridge", kSerial},
    {0x1a86, 0x55d4, 0xffff, "", "ch340", "CH9102 serial bridge", kSerial},
};

bool has(std::string_view s, std::string_view part) { return !part.empty() && s.find(part) != std::string_view::npos; }

// probe-rs 0.32.0 probe-rs/src/probe/stlink/tools.rs read_serial_number:
// an ST-LINK V2's serial number is 12 bytes of binary, shorter than the 24
// characters of a later one's, and is written as its bytes in hex (as
// probe-rs's --probe takes it).
std::string stlink_serial(const std::string& s) {
    if (s.size() >= 24) return s;
    std::string out;
    char b[4];
    for (const char c : s) {
        std::snprintf(b, sizeof b, "%02X", static_cast<unsigned char>(c));
        out += b;
    }
    return out;
}

// Which port of a device the rule picks: "" the first, "last" the last,
// else the first whose interface's name has it in (skipping `not`).
const UsbPort* pick_port(const UsbDevice& d, const char* rule, const UsbPort* not_this = nullptr) {
    if (d.ports.empty() || !rule) return nullptr;
    const std::string_view r = rule;
    if (r == "last") return &d.ports.back();
    if (!r.empty())
        for (const UsbPort& p : d.ports)
            if (&p != not_this && has(p.name, r)) return &p;
    for (const UsbPort& p : d.ports)
        if (&p != not_this) return &p;
    return nullptr;
}

std::string hex4(u16 v) {
    char b[8];
    std::snprintf(b, sizeof b, "%04x", v);
    return b;
}

}  // namespace

const ProbeKind* probe_kind(const UsbDevice& d) {
    for (const ProbeKind& k : kKinds)
        if (d.vid == k.vid && (d.pid & k.mask) == k.pid && (!*k.says || has(d.manufacturer, k.says) || has(d.product, k.says))) return &k;
    // (CMSIS-DAP 2's specification: "The USB Device Product String must
    // contain CMSIS-DAP"; probe-rs 0.32.0 probe-rs/src/probe/cmsisdap/tools.rs
    // takes it from an interface's name too.)
    static const ProbeKind cmsis{0, 0, 0, "", "cmsis-dap", "", kProbe};
    bool says = has(d.product, "CMSIS-DAP");
    for (const std::string& i : d.interfaces) says |= has(i, "CMSIS-DAP");
    return says ? &cmsis : nullptr;
}

const ProbeKind* probe_kind(const Board& b) {
    if (b.probe_usb.size() != 9 || b.probe_usb[4] != ':') return nullptr;
    UsbDevice d;
    d.vid = static_cast<u16>(std::strtoul(b.probe_usb.substr(0, 4).c_str(), nullptr, 16));
    d.pid = static_cast<u16>(std::strtoul(b.probe_usb.substr(5).c_str(), nullptr, 16));
    return probe_kind(d);
}

ProbeSerial probe_serial(const Board& b) {
    const ProbeKind* k = probe_kind(b);
    return k ? k->serial : ProbeSerial::kOwn;
}

bool board_boot_rom(const Board& b) {
    if (const ProbeKind* k = probe_kind(b)) return k->role == kBoot;
    return b.probe_kind == "dfu" || b.probe_kind == "rp-boot";  // (one of ids not in the table, by the kind the board says)
}

bool board_dfuse(const Board& b) {
    const ProbeKind* k = probe_kind(b);
    return k && k->kind == std::string_view("dfu");
}

Board board_by_dfu(Board b) {
    const ProbeKind* k = probe_kind(b);
    const bool other = k ? k->role == kProbe : !b.probe_kind.empty() && b.probe_kind != "dfu";
    if (other) b.probe.clear(), b.probe_location.clear(), b.probe_usb.clear(), b.probe_kind.clear();
    if (b.probe.empty() && b.probe_location.empty() && b.probe_usb.empty() && b.probe_kind.empty() && str_lower(b.chip).starts_with("stm32")) b.probe_usb = "0483:df11", b.probe_kind = "dfu";
    return b;
}

std::vector<ProbeRow> probe_rows(const std::vector<UsbDevice>& devices, const std::string& host) {
    std::vector<ProbeRow> named, others;
    for (const UsbDevice& d : devices) {
        if (d.cls == 9) continue;  // (a hub)
        // (Some names begin with a space, or are nothing but spaces.)
        const std::string product(str_trim(d.product)), maker(str_trim(d.manufacturer));
        ProbeRow r;
        r.host = host;
        r.usb = hex4(d.vid) + ":" + hex4(d.pid);
        r.serial = d.serial;
        const ProbeKind* k = probe_kind(d);
        // (An FPGA board that says so itself: iCEBreaker's FT2232 is one of
        // many, but its product string is its own. A row for each board it
        // may be: an iCEstick and an HX8K Breakout say the same.)
        const auto boards = [&](const ProbeRow& as) {
            bool any = false;
            for (const FpgaBoard& b : fpga_boards()) {
                if (b.usb != as.usb || (!b.usb_words.empty() && !has(d.product, b.usb_words))) continue;
                ProbeRow one = as;
                one.role = kFpga;
                if (one.kind.empty()) one.kind = "fpga";
                one.name = b.name + " (" + b.part + ")";
                one.part = b.part;
                one.fpga_flash = b.load;
                named.push_back(std::move(one));
                any = true;
            }
            return any;
        };
        // (A microcontroller board that says which it is, by its own USB ids
        // or its DAPLink's serial number: named, with its chip, and what
        // loads it there. One with neither port nor probe is named only by
        // its boot loader's ids, for dfu-util.)
        const auto mcu = [&](ProbeRow& as) {
            bool boot = false;
            const McuBoard* b = mcu_board_on_usb(as.usb, d.serial, &boot);
            if (!b || (as.role != kProbe && as.port.empty() && !boot)) return false;
            as.name = b->name + " (" + b->chip + ")" + (boot ? ", in its boot loader" : "");
            as.chip = b->chip;
            if (as.role == kProbe) return true;
            as.role = as.port.empty() ? kBoot : kSerial;
            as.kind = as.port.empty() ? "dfu" : "serial";
            if (!as.port.empty()) as.load = b->load;
            return true;
        };
        if (k) {
            r.role = k->role;
            r.kind = k->kind;
            r.name = *k->name ? k->name : !product.empty() ? product : "CMSIS-DAP probe";
            if (r.kind == "stlink") r.serial = stlink_serial(d.serial);
            if (k->serial == ProbeSerial::kNone) r.serial.clear();
            const UsbPort* gdb = pick_port(d, k->gdb);
            if (const UsbPort* console = pick_port(d, k->console, gdb)) r.port = console->path;
            if (gdb) r.gdb = gdb->path;
            // (A bridge's own name for itself says which chip it is.)
            if (r.role == kSerial && !product.empty()) r.name += " (" + product + ")";
            if (boards(r)) continue;
            mcu(r);
            named.push_back(std::move(r));
            continue;
        }
        if (!d.ports.empty()) r.port = d.ports.front().path;
        if (boards(r)) continue;
        if (mcu(r)) {
            named.push_back(std::move(r));
            continue;
        }
        if (!d.ports.empty()) {
            r.role = kSerial;
            r.kind = "serial";
            r.name = !product.empty() ? product : !maker.empty() ? maker : "USB serial port";
            named.push_back(std::move(r));
            continue;
        }
        r.role = kOther;
        r.kind = "usb";
        r.name = !product.empty() ? product : !maker.empty() ? maker : "USB device";
        others.push_back(std::move(r));
    }
    std::vector<ProbeRow>& rows = named.empty() ? others : named;
    std::stable_sort(rows.begin(), rows.end(), [](const ProbeRow& a, const ProbeRow& b) {
        const int ra = a.role == kFpga ? 0 : static_cast<int>(a.role), rb = b.role == kFpga ? 0 : static_cast<int>(b.role);
        if (ra != rb) return ra < rb;
        if (a.name != b.name) return a.name < b.name;
        return a.serial < b.serial;
    });
    for (ProbeRow& r : rows) {
        r.text = r.name;
        if (!r.serial.empty()) r.text += "  " + r.serial;
        if (!r.port.empty()) r.text += "  " + r.port;
        if (!r.gdb.empty()) r.text += "  gdb " + r.gdb;
        if (r.role == kOther) r.text += "  " + r.usb;
        if (!r.host.empty()) r.text += "  on " + r.host;
    }
    return std::move(rows);
}

// ---------------------------------------------------------------- the board object

namespace {

// JSON text edited in place: a value's span found by skimming (strings,
// brackets), so that what is not changed stays as it was written. (blit's
// JSON writer writes whole documents: a run.json is the user's.)
size_t skip_space(std::string_view t, size_t i) {
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
    return i;
}

// The end of the value at i (after it), or npos.
size_t skip_value(std::string_view t, size_t i) {
    if (i >= t.size()) return std::string_view::npos;
    if (t[i] == '"') {
        for (++i; i < t.size(); ++i) {
            if (t[i] == '\\') ++i;
            else if (t[i] == '"') return i + 1;
        }
        return std::string_view::npos;
    }
    if (t[i] == '{' || t[i] == '[') {
        int depth = 0;
        for (; i < t.size(); ++i) {
            const char c = t[i];
            if (c == '"') {
                const size_t e = skip_value(t, i);
                if (e == std::string_view::npos) return e;
                i = e - 1;
            } else if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                if (--depth == 0) return i + 1;
            }
        }
        return std::string_view::npos;
    }
    while (i < t.size() && t[i] != ',' && t[i] != '}' && t[i] != ']' && t[i] != ' ' && t[i] != '\n' && t[i] != '\r' && t[i] != '\t') ++i;
    return i;
}

// A member of the object or an element of the array whose value is at
// [open, close]: where its key starts (its value, for an element), and its
// value's span.
struct Item {
    size_t key = 0, value = 0, end = 0;
    std::string name;  // (a member's key)
};

bool items_of(std::string_view t, size_t open, std::vector<Item>* out, size_t* close) {
    out->clear();
    const bool object = t[open] == '{';
    size_t i = skip_space(t, open + 1);
    if (i < t.size() && t[i] == (object ? '}' : ']')) return *close = i, true;
    for (;;) {
        Item it;
        it.key = i;
        if (object) {
            const size_t ke = skip_value(t, i);
            if (ke == std::string_view::npos || t[i] != '"') return false;
            json::Doc k;
            if (!k.parse(std::string(t.substr(i, ke - i)))) return false;
            it.name = std::string(k.root().str());
            i = skip_space(t, ke);
            if (i >= t.size() || t[i] != ':') return false;
            i = skip_space(t, i + 1);
        }
        it.value = i;
        it.end = skip_value(t, i);
        if (it.end == std::string_view::npos) return false;
        out->push_back(std::move(it));
        i = skip_space(t, out->back().end);
        if (i < t.size() && t[i] == ',') {
            i = skip_space(t, i + 1);
            continue;
        }
        if (i < t.size() && t[i] == (object ? '}' : ']')) return *close = i, true;
        return false;
    }
}

// The spaces before position i on its line (and whether only spaces are
// before it there).
std::string indent_at(std::string_view t, size_t i, bool* alone = nullptr) {
    size_t s = i;
    while (s > 0 && (t[s - 1] == ' ' || t[s - 1] == '\t')) --s;
    if (alone) *alone = s == 0 || t[s - 1] == '\n';
    return std::string(t.substr(s, i - s));
}

// Text in which each line after the first is moved in by `by`.
std::string moved_in(std::string_view v, const std::string& by) {
    std::string out;
    for (const char c : v) {
        out += c;
        if (c == '\n') out += by;
    }
    return out;
}

// The member `key` of the object at `open` set to `value` (JSON text: its
// lines after the first written at the member's depth), put in last if it
// is not there.
bool set_member(std::string& t, size_t open, std::string_view key, std::string_view value) {
    std::vector<Item> items;
    size_t close = 0;
    if (!items_of(t, open, &items, &close)) return false;
    for (const Item& it : items)
        if (it.name == key) {
            t.replace(it.value, it.end - it.value, moved_in(value, indent_at(t, it.key)));
            return true;
        }
    std::string k;
    json::quote(k, key);
    if (!items.empty()) {
        bool alone = false;
        const std::string ind = indent_at(t, items.front().key, &alone);
        const std::string member = alone ? ",\n" + ind + k + ": " + moved_in(value, ind) : ", " + k + ": " + std::string(value);
        t.insert(items.back().end, member);
        return true;
    }
    // (An empty object: its members a step further in than its own line.)
    std::string outer;
    size_t s = open;
    while (s > 0 && t[s - 1] != '\n') --s;
    while (s < t.size() && (t[s] == ' ' || t[s] == '\t')) outer += t[s++];
    const std::string ind = outer + "  ";
    t.replace(open + 1, close - open - 1, "\n" + ind + k + ": " + moved_in(value, ind) + "\n" + outer);
    return true;
}

// The member `key` of the object at `open` taken out, with its comma.
bool remove_member(std::string& t, size_t open, std::string_view key) {
    std::vector<Item> items;
    size_t close = 0;
    if (!items_of(t, open, &items, &close)) return false;
    for (size_t n = 0; n < items.size(); ++n) {
        if (items[n].name != key) continue;
        if (n > 0) t.erase(items[n - 1].end, items[n].end - items[n - 1].end);
        else if (n + 1 < items.size()) t.erase(items[n].key, items[n + 1].key - items[n].key);
        else t.erase(open + 1, close - open - 1);
        return true;
    }
    return true;
}

// Where the value of member `key` of the object at `open` starts (npos: none).
size_t member_at(std::string_view t, size_t open, std::string_view key) {
    std::vector<Item> items;
    size_t close = 0;
    if (!items_of(t, open, &items, &close)) return std::string_view::npos;
    for (const Item& it : items)
        if (it.name == key) return it.value;
    return std::string_view::npos;
}

}  // namespace

bool board_set_probe(std::string& text, std::string_view config, const ProbeRow& row, std::string* why) {
    std::string t = text;
    const size_t root = skip_space(t, 0);
    if (root >= t.size() || t[root] != '{') return *why = "it is not a JSON object", false;
    const size_t list = member_at(t, root, "configurations");
    if (list == std::string::npos || t[list] != '[') return *why = "it has no \"configurations\" list", false;
    std::vector<Item> configs;
    size_t close = 0;
    if (!items_of(t, list, &configs, &close)) return *why = "it is not JSON", false;
    size_t at = std::string::npos;
    for (const Item& c : configs) {
        if (t[c.value] != '{') continue;
        const size_t name = member_at(t, c.value, "name");
        if (name == std::string::npos) continue;
        json::Doc d;
        if (d.parse(t.substr(name, skip_value(t, name) - name)) && d.root().str() == config) at = c.value;
    }
    if (at == std::string::npos) return *why = "it has no configuration called " + std::string(config), false;
    // The probe (a port alone has none, but for the Pico SDK's, which is
    // the board itself: picotool finds it by that serial number), and the
    // port; nothing else of the board changes.
    std::string probe;
    if ((row.role != ProbeRole::kSerial || row.kind == "pico-serial") && !row.kind.empty()) {
        probe = "{\"kind\": " + json::quoted(row.kind);
        if (!row.serial.empty()) probe += ", \"serial\": " + json::quoted(row.serial);
        probe += ", \"usb\": " + json::quoted(row.usb);
        if (!row.gdb.empty()) probe += ", \"gdb\": " + json::quoted(row.gdb);
        probe += "}";
    }
    // (A board of the Boards view's: flashed by openFPGALoader, as its board or on its cable.)
    std::string fpga;
    if (!row.fpga_flash.empty()) fpga = row.fpga_flash;
    else if (!row.fpga_board.empty()) fpga = "{\"tool\": \"openfpgaloader\", \"board\": " + json::quoted(row.fpga_board) + "}";
    else if (!row.fpga_cable.empty()) fpga = "{\"tool\": \"openfpgaloader\", \"cable\": " + json::quoted(row.fpga_cable) + "}";
    size_t board = member_at(t, at, "board");
    if (board == std::string::npos || t[board] != '{') {  // (made whole: a line a member where the configuration has its members so, else on one line)
        std::vector<Item> members;
        size_t end = 0;
        bool alone = false;
        if (items_of(t, at, &members, &end) && !members.empty()) indent_at(t, members.front().key, &alone);
        std::vector<std::string> parts;
        if (!probe.empty()) parts.push_back("\"probe\": " + probe);
        if (!row.port.empty()) parts.push_back("\"serial\": {\"port\": " + json::quoted(row.port) + "}");
        if (!row.chip.empty()) parts.push_back("\"chip\": " + json::quoted(row.chip));
        if (!fpga.empty() || !row.load.empty()) parts.push_back("\"flash\": " + (fpga.empty() ? row.load : fpga));
        std::string value = "{";
        for (size_t n = 0; n < parts.size(); ++n) value += (n ? (alone ? ",\n  " : ", ") : (alone ? "\n  " : "")) + parts[n];
        value += alone && !parts.empty() ? "\n}" : "}";
        if (!set_member(t, at, "board", value)) return *why = "it is not JSON", false;
        json::Doc check;
        if (!check.parse(t)) return *why = "it is not JSON", false;
        text = std::move(t);
        return true;
    }
    bool ok = probe.empty() ? remove_member(t, board, "probe") : set_member(t, board, "probe", probe);
    const size_t serial = member_at(t, board, "serial");
    if (serial != std::string::npos && t[serial] == '{') {  // (its baud, or whatever else it has, kept)
        // (A device with no port of its own, as a DFU boot ROM: the port
        // written there kept, the board's console through another cable.)
        if (!row.port.empty()) ok = ok && set_member(t, serial, "port", json::quoted(row.port));
    } else if (row.port.empty()) {
    } else {
        ok = ok && set_member(t, board, "serial", "{\"port\": " + json::quoted(row.port) + "}");
    }
    // (A microcontroller board known by its USB: its chip, and what loads it
    // there, where the board object says neither.)
    if (ok && !row.chip.empty() && member_at(t, board, "chip") == std::string::npos) ok = set_member(t, board, "chip", json::quoted(row.chip));
    if (ok && !row.load.empty() && member_at(t, board, "flash") == std::string::npos) ok = set_member(t, board, "flash", row.load);
    if (ok && !fpga.empty()) {
        const size_t flash = member_at(t, board, "flash");
        // (A board loaded through Vivado stays so: the picker's board and cable are openFPGALoader's words, which it leaves alone.)
        const size_t tool = flash != std::string::npos && t[flash] == '{' ? member_at(t, flash, "tool") : flash;
        const bool vivado = tool != std::string::npos && t.compare(tool, 8, "\"vivado\"") == 0;
        const size_t comma = fpga.find(',');
        if (vivado && t[flash] != '{') {
            if (comma != std::string::npos) ok = set_member(t, board, "flash", "{\"tool\": \"vivado\"" + fpga.substr(comma));
        } else if (flash != std::string::npos && t[flash] == '{' && !row.fpga_flash.empty()) {  // (a board known by its USB name: each member of its own object; the board and cable of another's gone)
            if (!vivado) {
                std::vector<Item> own;
                size_t end = 0;
                ok = remove_member(t, flash, "board") && remove_member(t, flash, "cable") && items_of(fpga, 0, &own, &end);
                for (const Item& it : own) ok = ok && set_member(t, flash, it.name, fpga.substr(it.value, it.end - it.value));
            }
        } else if (flash != std::string::npos && t[flash] == '{') {  // (its address, or whatever else it has, kept)
            if (!vivado) ok = set_member(t, flash, "tool", "\"openfpgaloader\"");
            ok = ok && (row.fpga_board.empty() ? remove_member(t, flash, "board") : set_member(t, flash, "board", json::quoted(row.fpga_board)));
            ok = ok && (!row.fpga_board.empty() ? remove_member(t, flash, "cable") : set_member(t, flash, "cable", json::quoted(row.fpga_cable)));
        } else {
            ok = set_member(t, board, "flash", fpga);
        }
    }
    json::Doc check;
    if (!ok || !check.parse(t)) return *why = "it is not JSON", false;
    text = std::move(t);
    return true;
}

bool board_set_text(std::string& text, std::string_view config, std::string_view key, const std::string& value, std::string* why) {
    std::string t = text;
    const size_t root = skip_space(t, 0);
    if (root >= t.size() || t[root] != '{') return *why = "it is not a JSON object", false;
    const size_t list = member_at(t, root, "configurations");
    if (list == std::string::npos || t[list] != '[') return *why = "it has no \"configurations\" list", false;
    std::vector<Item> configs;
    size_t close = 0;
    if (!items_of(t, list, &configs, &close)) return *why = "it is not JSON", false;
    size_t at = std::string::npos;
    for (const Item& c : configs) {
        if (t[c.value] != '{') continue;
        const size_t name = member_at(t, c.value, "name");
        if (name == std::string::npos) continue;
        json::Doc d;
        if (d.parse(t.substr(name, skip_value(t, name) - name)) && d.root().str() == config) at = c.value;
    }
    if (at == std::string::npos) return *why = "it has no configuration called " + std::string(config), false;
    const size_t board = member_at(t, at, "board");
    const std::string member = std::string(key);
    const bool ok = board == std::string::npos || t[board] != '{' ? set_member(t, at, "board", "{" + json::quoted(member) + ": " + json::quoted(value) + "}")
                                                                  : set_member(t, board, member, json::quoted(value));
    json::Doc check;
    if (!ok || !check.parse(t)) return *why = "it is not JSON", false;
    text = std::move(t);
    return true;
}

namespace {

// What the boards of a chip's makers carry, by how the chip's name starts.
constexpr std::pair<std::string_view, std::string_view> kCarried[] = {
    {"stm32", "stlink"}, {"nrf", "jlink"}, {"rp2", "cmsis-dap rp-boot pico-serial"}, {"esp32", "esp-usb-jtag esp-usb-bridge"}, {"efr32", "jlink"}, {"efm32", "jlink"},
    {"lpc", "cmsis-dap"}, {"mimx", "cmsis-dap"}, {"mk", "cmsis-dap"}, {"mcx", "cmsis-dap"}, {"atsam", "cmsis-dap"}, {"sam", "cmsis-dap"}, {"max32", "cmsis-dap"},
    {"ch32", "wch-link wch-isp"}, {"tm4c", "ti-icdi"}, {"mspm0", "cmsis-dap"}, {"cc13", "cmsis-dap"}, {"cc26", "cmsis-dap"}, {"cc23", "cmsis-dap"}, {"msp430", "msp-fet ez430"},
    {"r7fa", "jlink cmsis-dap"}, {"cy8c", "cmsis-dap kitprog"}, {"xmc", "jlink"}, {"nuc", "nulink"}, {"atmega", "avrisp cmsis-dap"}, {"attiny", "avrisp cmsis-dap"}, {"avr", "avrisp cmsis-dap"},
};
// Those that drive a core of any maker's.
constexpr std::string_view kAnyCore = "jlink cmsis-dap stlink blackmagic";

bool has_kind(std::string_view list, std::string_view kind) {
    for (const std::string_view w : str_split(list, ' '))
        if (!w.empty() && w == kind) return true;
    return false;
}

}  // namespace

std::vector<ProbeRow> probes_for(const Board& b, const std::vector<ProbeRow>& rows) {
    const std::string key = str_lower(b.chip);
    const bool west = b.flash == "west";
    if (key.empty() && !west) return {};
    std::string_view carried;
    for (const auto& [chip, kinds] : kCarried)
        if (key.starts_with(chip)) {
            carried = kinds;
            break;
        }
    std::vector<ProbeRow> best;
    int most = 0;
    for (const ProbeRow& r : rows) {
        if (r.role != ProbeRole::kProbe && r.role != ProbeRole::kBoot && r.kind != "pico-serial") continue;
        int score = has_kind(carried, r.kind) ? 2 : r.role == ProbeRole::kProbe && has_kind(kAnyCore, r.kind) && !key.starts_with("esp32") && !avr_chip(key) && !msp430_chip(key) ? 1 : 0;
        if (west) {
            const bool driven = std::ranges::any_of(b.west.runners, [&](const std::string& n) {
                const ZephyrRunner* k = zephyr_runner(n);
                return k && has_kind(k->probes, r.kind);
            });
            score = !driven ? 0 : std::max(score, 1);
        }
        if (score == 0 || score < most) continue;
        if (score > most) best.clear(), most = score;
        best.push_back(r);
    }
    return best;
}

void board_on(Board* b, const ProbeRow& row) {
    if (row.role != ProbeRole::kSerial) {
        b->probe = row.serial;
        b->probe_kind = row.kind;
        b->probe_usb = row.usb;
        b->probe_gdb = row.gdb;
    }
    if (b->port.empty()) b->port = row.port;
}


bool board_mcu(const Board& b) {
    if (!b.flash_board.empty() || !b.flash_cable.empty()) return false;  // (openFPGALoader's words, whatever the tool)
    static constexpr std::string_view kFpgas[] = {"openfpgaloader", "vivado", "pgrcmd", "xsdb", "quartus", "iceprog", "ecpprog", "icesprog", "tinyprog"};
    return !std::ranges::contains(kFpgas, b.flash) && b.probe_kind != "fpga" && (!b.chip.empty() || (!b.probe_kind.empty() && b.probe_kind != "ftdi") || !b.flash.empty());
}

std::string board_probe_text(const Board& b) {
    if (b.probe.empty() && b.probe_kind.empty()) return {};
    std::string name = b.probe_kind;
    // (Without the product string, which the board does not keep, a
    // Digilent board's chip is named as the plain chip.)
    if (const ProbeKind* k = probe_kind(b); k && *k->name) name = k->name;
    if (name.empty()) name = "Probe";
    return b.probe.empty() ? name : name + " " + b.probe;
}

namespace {

// The board's probe among these devices, for a probe whose serial number
// is not to be trusted (probe_location): an ST-LINK V2 by its serial
// number as the picker wrote it, else, when that matches none, the one
// plugged in (a clone gives another serial number at another plugging
// in: the lab box's, "6068C3BF..." one time and "37C3BF67..." the next,
// 2026-11-24); ST's DFU boot ROM, whose serial number is the chip's IDCODE
// and more that changes ("200364500000" as the system read it, "...0070"
// to dfu-util a minute on), the one plugged in, else the one with the
// board's serial number. Null for another probe, or none.
const UsbDevice* probe_device(const Board& b, const std::vector<UsbDevice>& devices) {
    const ProbeKind* k = probe_kind(b);
    const bool v2 = k && k->serial == ProbeSerial::kBinary, rom = k && k->serial == ProbeSerial::kChanges;
    if (!v2 && !rom) return nullptr;
    const UsbDevice *match = nullptr, *only = nullptr;
    int count = 0;
    for (const UsbDevice& d : devices) {
        if (probe_kind(d) != k) continue;
        ++count, only = &d;
        if (!match && !b.probe.empty() && (v2 ? stlink_serial(d.serial) : d.serial) == b.probe) match = &d;
    }
    if (v2) return match ? match : count == 1 ? only : nullptr;
    return count == 1 ? only : match;
}

}  // namespace

std::string probe_location(const Board& b, const std::vector<UsbDevice>& devices) {
    const UsbDevice* d = probe_device(b, devices);
    if (!d) return {};
    // (Linux's sysfs name is libusb's; macOS's locationID has the bus in
    // its top byte and a port in each nibble after, to the first 0, as
    // libusb's darwin_usb.c reads it.)
    if (!d->location.starts_with("0x")) return d->location;
    const unsigned long id = std::strtoul(d->location.c_str() + 2, nullptr, 16);
    std::string out = std::to_string((id >> 24) & 0xff);
    for (int shift = 20; shift >= 0; shift -= 4) {
        const unsigned long port = (id >> shift) & 0xf;
        if (!port) break;
        out += (shift == 20 ? "-" : ".") + std::to_string(port);
    }
    return out;
}

bool probe_moves(const Board& b) {
    const ProbeSerial serial = probe_serial(b);
    return serial == ProbeSerial::kBinary || serial == ProbeSerial::kChanges;
}

void probe_locate(Board* b, const std::string& root) {
    if (!probe_moves(*b)) return;
    std::vector<UsbDevice> devices;
    std::string why;
    if (!usb_list_at(root, &devices, &why)) return;
    const UsbDevice* d = probe_device(*b, devices);
    if (!d) return;
    b->probe_location = probe_location(*b, devices);
    // (An ST-LINK V2 found other than by its serial number: probe-rs is
    // given the one it has now, as probe-rs reads it.)
    if (probe_serial(*b) == ProbeSerial::kBinary) b->probe = stlink_serial(d->serial);
}

bool usb_list_at(const std::string& root, std::vector<UsbDevice>* out, std::string* why) {
    std::string host, there;
    if (!split_remote(root, &host, &there)) {
        *out = usb_list();
        return true;
    }
    const std::shared_ptr<Remote> r = remote_for(root, &there, kRemoteWaitMs);
    const std::string agent = r ? r->agent_path() : std::string();
    if (agent.empty()) {
        *why = "No connection to " + host + ": its USB devices cannot be listed";
        return false;
    }
    std::string text;
    if (!fs_run(root, sh_word(agent) + " --usb", &text, 20'000) || !usb_parse(text, out)) {
        *why = "Cannot list the USB devices on " + host;
        return false;
    }
    return true;
}

}  // namespace blit
