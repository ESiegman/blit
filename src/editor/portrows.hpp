#pragma once
// The serial ports of the USB devices plugged in, as a picker lists them
// ("Open a serial port…", "Device images and updates…").
#include <string>
#include <vector>

#include "serial.hpp"
#include "usb.hpp"

namespace blit {

// A row of the picker: the port, and what it says.
struct PortRow {
    SerialPortId id;
    std::string text;
};

// Each port of each device (a worker's call: IOKit and sysfs are slow):
// "cu.usbmodem1101  Pico SDK USB serial (RP2040) (Pico)  A58565170D696C53",
// on Linux "ttyACM0  …  /dev/serial/by-id/usb-…", the device's name as the
// probe picker has it, and the interface's name where a device has more
// than one port (an FT2232's two channels). Those of another machine's
// devices (`host`) say so last, "  on box", and are opened at their paths
// there (found again by their serial numbers all the same).
std::vector<PortRow> port_rows(const std::vector<UsbDevice>& devices, const std::string& host);

}  // namespace blit
