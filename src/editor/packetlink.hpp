#pragma once
// How packets reach a link of .blit/packets.json (packet.hpp): the device
// its HwLink holds, what is written to it for a packet, and what comes back
// read. A serial port is blit's own; a CAN bus is can-utils' two programs,
// or python-can for an adapter; an SPI device is Linux's spidev or an FTDI
// cable, each through its Python package, or a program of one's own. A way
// to reach an SPI device is a row of kSpiWays (packetlink.cpp), told by how it
// is written. Runs nothing itself.
#include <string>
#include <string_view>
#include <vector>

#include "devicedesk.hpp"
#include "hwlink.hpp"
#include "packet.hpp"

namespace blit {

struct PacketFrame {
    std::string bytes;
    u32 id = 0;  // (CAN's)
    bool extended = false;
};

struct PacketWay {
    HwLinkSpec link;       // what is held open (none: `holds` is false)
    DeviceClaim claim;
    bool holds = true;
    std::string module;       // the Python module its program needs ("": it is not one of Python's), and the package that has it
    std::string package;
    bool says_ready = false;  // its program says "ready" once it is
    int settle_ms = 0;     // else how long after it is open before it hears everything
    bool echoes = false;   // what is sent comes back as a frame that came
    bool runs = false;     // a packet is sent by a program run for it (packet_run_argv), not written to the link
    std::string what;      // "SPI /dev/spidev0.0, 1 MHz, mode 0"
};
// Whether a link is spoken to by a program of blit's that needs a Python package.
bool packet_uses_python(const PacketLink& link);
// False, and why, for a device written as none that is known.
bool packet_way(const PacketLink& link, const SerialPortId& port, const SerialConfig& serial, PacketWay* out, std::string* why);

// What is written to an open link for a packet's bytes; or the program that sends them.
std::string packet_wire(const PacketLink& link, const PacketFrame& f);
std::vector<std::string> packet_run_argv(const PacketLink& link, const PacketFrame& f);
// What cannot go over the link ("" it can): 9 bytes in a CAN frame.
std::string packet_refused(const PacketLink& link, const PacketFrame& f);

// What came, taken off the front of *text as whole as it is (a serial
// port's as it is; the others a line each). `why`: what the program said
// went wrong.
struct PacketCame {
    std::vector<PacketFrame> frames;
    bool ready = false;
    int sent = 0;  // how many of what was asked for it says it has done
    std::string why;
};
PacketCame packet_came(const PacketLink& link, std::string* text);

}  // namespace blit
