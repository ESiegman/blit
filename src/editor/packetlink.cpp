// The ways to a link (packetlink.hpp).
#include "packetlink.hpp"

#include <cstdio>
#include <cstdlib>

#include "can.hpp"
#include "devicelist.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// The program that holds a device Python has a package for. It says "ready",
// then does a line at a time: "send ID EXTENDED HEX" (CAN), "xfer HEX" (SPI,
// answered "rx HEX"); "sent" once it has, "error ..." where it could not.
constexpr const char* kHelper = R"py(
import sys, threading
kind, args = sys.argv[1], sys.argv[2:]
lock = threading.Lock()
def say(s):
    with lock:
        print(s, flush=True)
def need(name):
    try:
        return __import__(name, fromlist=["x"])
    except ImportError:
        sys.exit("No module named '%s'" % name)
if kind == "can":
    can = need("can")
    more = {"bitrate": int(args[2])} if int(args[2]) else {}
    bus = can.Bus(interface=args[0], channel=args[1], **more)
    def hear():
        while True:
            m = bus.recv()
            if m and not m.is_remote_frame and not m.is_error_frame:
                say("(%.6f) can %s%s" % (m.timestamp, ("%08X#" if m.is_extended_id else "%03X#") % m.arbitration_id, bytes(m.data).hex()))
    threading.Thread(target=hear, daemon=True).start()
    def do(w):
        data = bytes.fromhex(w[3] if len(w) > 3 else "")
        bus.send(can.Message(arbitration_id=int(w[1], 16), is_extended_id=w[2] == "1", is_fd=len(data) > 8, data=data))
elif kind == "spidev":
    spi = need("spidev").SpiDev()
    b, c = args[0].rsplit("spidev", 1)[1].split(".")
    spi.open(int(b), int(c))
    spi.max_speed_hz, spi.mode = int(args[1]), int(args[2])
    def do(w):
        say("rx " + bytes(spi.xfer2(list(bytes.fromhex(w[1])))).hex())
elif kind == "ftdi":
    ctl = need("pyftdi.spi").SpiController(cs_count=int(args[3]) + 1)
    ctl.configure(args[0])
    port = ctl.get_port(cs=int(args[3]), freq=int(args[1]), mode=int(args[2]))
    def do(w):
        out = bytes.fromhex(w[1])
        say("rx " + bytes(port.exchange(out, len(out), duplex=True)).hex())
say("ready")
for line in sys.stdin:
    try:
        do(line.split())
        say("sent")
    except Exception as e:
        say("error %s" % (str(e) or type(e).__name__))
)py";

struct SpiWay {
    std::string_view starts;  // how its devices are written
    const char* helper;       // kHelper's kind
    const char* module;       // what it needs of Python
    const char* package;      // and where that comes from
    const char* usb;          // the desk's kind of device, for one on USB (probes.cpp)
};
constexpr SpiWay kSpiWays[] = {
    {"/dev/spidev", "spidev", "spidev", "spidev", ""},
    {"ftdi://", "ftdi", "pyftdi.spi", "pyftdi", "ftdi"},
};

std::string bare_hex(std::string_view bytes) {
    std::string out;
    char b[4];
    for (const char c : bytes) std::snprintf(b, sizeof b, "%02X", static_cast<u8>(c)), out += b;
    return out;
}

std::string hz_words(u32 hz) {
    char b[32];
    std::snprintf(b, sizeof b, hz >= 1'000'000 ? "%g MHz" : "%g kHz", hz >= 1'000'000 ? hz / 1e6 : hz / 1e3);
    return b;
}

}  // namespace

bool packet_uses_python(const PacketLink& l) {
    std::string interface, channel;
    return l.kind == PacketLink::kCan ? can_python(l.at, &interface, &channel) : l.kind == PacketLink::kSpi && l.command.empty();
}

bool packet_way(const PacketLink& l, const SerialPortId& port, const SerialConfig& serial, PacketWay* out, std::string* why) {
    PacketWay w;
    w.link.name = l.at.substr(l.at.rfind('/') + 1);
    switch (l.kind) {
        case PacketLink::kSerial:
            w.link.kind = HwLinkSpec::kSerial;
            w.link.port = port, w.link.config = serial;
            w.link.name = port.path.empty() ? "the board's port" : port.path.substr(port.path.rfind('/') + 1);
            if (!port.path.empty()) {
                w.claim.device.ports = {port.path};
                if (const std::string dev = serial_device(port.path); dev != port.path) w.claim.device.ports.push_back(dev);
            }
            w.claim.device.serial = port.serial;
            w.claim.part = DevicePart::kPort;
            w.what = "serial " + w.link.name + ", " + serial_text(serial);
            break;
        case PacketLink::kCan: {
            w.link.kind = HwLinkSpec::kProgram;
            w.link.name = l.at;
            w.claim = can_bus_claim(l.at);
            std::string interface, channel;
            if (can_python(l.at, &interface, &channel)) {
                w.link.argv = {"python3", "-u", "-c", kHelper, "can", interface, channel, std::to_string(l.hz)};
                w.module = "can", w.package = "python-can";
                w.link.input = w.says_ready = true;
            } else {
                w.link.argv = can_watch_argv(l.at);
                w.settle_ms = 100;  // (candump says nothing once it listens)
                w.runs = w.echoes = true;
            }
            w.what = "CAN " + l.at + (l.hz ? ", " + hz_words(l.hz) : "");
            break;
        }
        case PacketLink::kSpi: {
            w.link.kind = HwLinkSpec::kProgram;
            w.what = "SPI " + (l.command.empty() ? l.at + ", " + hz_words(l.hz) + ", mode " + std::to_string(l.mode) : "through " + l.command.front());
            w.claim.device.address = l.command.empty() ? l.at : l.command.front();
            if (!l.command.empty()) {
                w.holds = false, w.runs = true;
                break;
            }
            const SpiWay* way = nullptr;
            for (const SpiWay& k : kSpiWays)
                if (l.at.starts_with(k.starts)) way = &k;
            if (!way) return *why = l.name + ": an SPI device is /dev/spidevB.C, ftdi://... or {\"command\": [...]}, not " + l.at, false;
            w.claim.device.kind = way->usb;
            w.link.argv = {"python3", "-u", "-c", kHelper, way->helper, l.at, std::to_string(l.hz), std::to_string(l.mode), std::to_string(l.cs)};
            w.module = way->module, w.package = way->package;
            w.link.input = w.says_ready = true;
            break;
        }
    }
    w.claim.what = "the packets tab's " + w.link.name;
    *out = std::move(w);
    return true;
}

std::string packet_refused(const PacketLink& l, const PacketFrame& f) {
    if (l.kind != PacketLink::kCan) return {};
    const size_t n = f.bytes.size();
    if (n <= 8 || n == 12 || n == 16 || n == 20 || n == 24 || n == 32 || n == 48 || n == 64) return {};
    return std::to_string(n) + " bytes do not make a CAN frame (up to 8, or CAN FD's 12, 16, 20, 24, 32, 48 or 64)";
}

std::string packet_wire(const PacketLink& l, const PacketFrame& f) {
    if (l.kind == PacketLink::kSerial) return f.bytes;
    if (l.kind == PacketLink::kSpi) return "xfer " + bare_hex(f.bytes) + "\n";
    return "send " + can_id_text(f.id, f.extended) + (f.extended ? " 1 " : " 0 ") + bare_hex(f.bytes) + "\n";
}

std::vector<std::string> packet_run_argv(const PacketLink& l, const PacketFrame& f) {
    if (l.kind == PacketLink::kCan) return can_send_argv(l.at, can_id_text(f.id, f.extended) + (f.bytes.size() > 8 ? "##1" : "#") + bare_hex(f.bytes));
    std::vector<std::string> argv = l.command;
    argv.push_back(bare_hex(f.bytes));
    return argv;
}

PacketCame packet_came(const PacketLink& l, std::string* text) {
    PacketCame c;
    if (l.kind == PacketLink::kSerial) {
        if (!text->empty()) c.frames.push_back({std::exchange(*text, {}), 0, false});
        return c;
    }
    size_t at = 0;
    for (size_t nl; (nl = text->find('\n', at)) != std::string::npos; at = nl + 1) {
        const std::string_view line = str_trim(std::string_view(*text).substr(at, nl - at), " \t\r");
        if (line == "ready") c.ready = true;
        else if (line == "sent") ++c.sent;
        else if (line.starts_with("error ")) c.why = std::string(line.substr(6));
        else if (l.kind == PacketLink::kSpi) {
            PacketFrame f;
            if (hex_bytes(line.starts_with("rx ") ? line.substr(3) : line, &f.bytes)) c.frames.push_back(std::move(f));
        } else if (CanFrame f; can_frame_read(line, &f) && !f.remote) {
            c.frames.push_back({std::move(f.data), f.id, f.extended});
        }
    }
    text->erase(0, at);
    return c;
}

}  // namespace blit
