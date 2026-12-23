#pragma once
// A USB port's power switched, for a board (or anything) plugged into it: by
// a hub that can, through the program that knows it. A port is said as
// "TOOL:HUB:PORT" ("uhubctl:1-1.4:2", "ykush:YK12345:1"), which a new tool
// joins as a row of kUsbSwitches (usbpower.cpp); or, for any other hub or a
// relay, as the two commands that switch it ("on" and "off"). Nothing here
// runs anything.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct UsbSwitch {
    std::vector<std::string> on, off;  // the commands
    std::string name;                  // what is said of it ("port 2 of the hub 1-1.4")
};
// False, and why, for a port no row has.
bool usb_switch(std::string_view port, UsbSwitch* out, std::string* why);

}  // namespace blit
