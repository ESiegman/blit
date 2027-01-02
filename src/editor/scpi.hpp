#pragma once

// Bench instruments over SCPI (appscpi.cpp): an instrument's address read
// (a LAN one's socket, a USBTMC or serial device file, or a VISA resource
// PyVISA opens), and a link to it that sends a command and reads its
// answer, with a timeout. A link blocks: it is used on a thread of its own.

#include <atomic>
#include <memory>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct ScpiAddress {
    enum Kind { kNone, kSocket, kDevice, kSerial, kVisa } kind = kNone;
    std::string host, path, resource;
    int port = 5025, baud = 9600;
    std::string python;  // the project's, to run PyVISA with ("": the PATH's python3)
};
// "192.168.1.50", "192.168.1.50:5025", "TCPIP0::192.168.1.50::5025::SOCKET"
// (a socket); "/dev/usbtmc0" (a device file); "/dev/ttyUSB0@115200" (a
// serial port, 9600 baud unless said); any other VISA resource
// ("USB0::0x1AB1::0x04CE::DS1ZA1::INSTR", "TCPIP::host::INSTR", "GPIB0::5"),
// through PyVISA. An IPv6 host is "fe80::1%en0", or in brackets with a port
// ("[fe80::1%en0]:5555", "TCPIP0::[::1]::5025::SOCKET"). kNone (and why) if it is none of them.
ScpiAddress scpi_address(std::string_view text, std::string* why);
// A socket's host and port ("192.168.1.50:5025", "[::1]:5025").
std::string scpi_host_port(const ScpiAddress& a);

// A query is a command whose header ends with '?' ("*IDN?", "MEAS:VOLT? CH1"),
// or a line of several with one among them ("VOLT 3.3;VOLT?"): it is answered.
bool scpi_is_query(std::string_view cmd);

// The first number in an answer ("+1.23456E+00", "1.5,2.5", "VOLT 3.3"),
// false if there is none.
bool scpi_number(std::string_view answer, double* out);

// A block of bytes in an answer, as IEEE 488.2 has it ("#800001000" and 1000
// bytes): where its bytes begin in what has come so far, and how many there
// are. kMore: its head is not all there yet; kNone: the answer is a line of
// text instead (words in front of the #, as Siglent's scopes put, are passed over).
enum class ScpiBlock : u8 { kMore, kFound, kNone };
ScpiBlock scpi_block(std::string_view got, size_t* begin, size_t* size);

class ScpiLink {
public:
    virtual ~ScpiLink() = default;
    // Sends the command; with `answer`, reads a line back (its newline off).
    // False, and why, if it could not in the link's timeout. An answer that
    // comes after that is never taken for the next command's: the next send
    // brings the link in step first.
    virtual bool send(const std::string& cmd, std::string* answer, std::string* why) = 0;
    // Sends a query whose answer is a block of bytes (a scope's samples), and
    // reads them, however long that takes while they keep coming.
    virtual bool read_block(const std::string& cmd, std::string* bytes, std::string* why) = 0;
    // After a failure: the link as good as new (a socket opened again, a
    // serial port's late answer waited for once more and thrown away), or
    // false and why. At once when nothing had failed.
    virtual bool in_step(std::string* why) = 0;
    // The link is over (the instrument was switched off or unplugged, and
    // opening it again failed): nothing more can be sent. An answer that only
    // did not come in time leaves it open.
    virtual bool closed() const { return false; }
};
// The link opened (a connect, an open, PyVISA's helper started), or null and
// why. `quit`, if given: once it is set, what the link waits for is given up
// within a tenth of a second (blit is closing).
std::unique_ptr<ScpiLink> scpi_open(const ScpiAddress& a, int timeout_ms, std::string* why, const std::atomic<bool>* quit = nullptr);

}  // namespace blit
