#pragma once

// Bench instruments over SCPI (appscpi.cpp): an instrument's address read
// (a LAN one's socket, a USBTMC or serial device file, or a VISA resource
// PyVISA opens), and a link to it that sends a command and reads its
// answer, with a timeout. A link blocks: it is used on a thread of its own.

#include <memory>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct ScpiAddress {
    enum Kind { kNone, kSocket, kDevice, kSerial, kVisa } kind = kNone;
    std::string host, path, resource;
    int port = 5025, baud = 9600;
};
// "192.168.1.50", "192.168.1.50:5025", "TCPIP0::192.168.1.50::5025::SOCKET"
// (a socket); "/dev/usbtmc0" (a device file); "/dev/ttyUSB0@115200" (a
// serial port, 9600 baud unless said); any other VISA resource
// ("USB0::0x1AB1::0x04CE::DS1ZA1::INSTR", "TCPIP::host::INSTR", "GPIB0::5"),
// through PyVISA. kNone (and why) if it is none of them.
ScpiAddress scpi_address(std::string_view text, std::string* why);

// A query is a command whose header ends with '?' ("*IDN?", "MEAS:VOLT? CH1").
bool scpi_is_query(std::string_view cmd);

// The first number in an answer ("+1.23456E+00", "1.5,2.5", "VOLT 3.3"),
// false if there is none.
bool scpi_number(std::string_view answer, double* out);

class ScpiLink {
public:
    virtual ~ScpiLink() = default;
    // Sends the command; with `answer`, reads a line back (its newline off).
    // False, and why, if it could not (and the link is no good after a
    // write that failed).
    virtual bool send(const std::string& cmd, std::string* answer, std::string* why) = 0;
};
// The link opened (a connect, an open, PyVISA's helper started), or null and why.
std::unique_ptr<ScpiLink> scpi_open(const ScpiAddress& a, int timeout_ms, std::string* why);

}  // namespace blit
