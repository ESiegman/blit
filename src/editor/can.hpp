#pragma once

// CAN bus frames and the files that say what is in them (appcan.cpp): a
// DBC's messages and signals read (multiplexed ones, value tables, Intel and
// Motorola byte orders, signed, unsigned and floating point, factor and
// offset; a KCD file's into the same: cankcd.cpp), frames read from the
// lines candump, python-can's logger and Vector's ASC logs write, each
// decoded through it, a J1939 one by its parameter group (j1939.hpp); and a
// VCD of the bus written as it comes, for a wave tab. Nothing here runs
// anything.

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "seqtrace.hpp"

namespace blit {

struct DbcSignal {
    std::string name, unit;
    u32 start = 0, length = 0;
    bool intel = true, is_signed = false;  // (@1: Intel, little-endian; @0: Motorola)
    bool real = false;       // its bits are a float's (32) or a double's (64)
    double factor = 1, offset = 0, min = 0, max = 0;
    int mux = -1;            // (mN: only when the message's multiplexer is N)
    std::string mux_by;      // (that multiplexer's name, where a message has several; "": the message's one)
    bool multiplexer = false;  // (M: it is the multiplexer)
    std::map<i64, std::string> values;  // VAL_: a raw value's name
    std::vector<std::string> receivers;  // the nodes that read it (Vector__XXX: none)
};

struct DbcMessage {
    u32 id = 0;
    bool extended = false;
    bool j1939 = false;  // it is a J1939 parameter group: any frame of that group is it, whoever sends it
    std::string name, sender;
    u32 length = 0;
    std::vector<DbcSignal> signals;
};

struct Dbc {
    std::vector<DbcMessage> messages;
    bool j1939 = false;  // the bus is J1939's: every extended message is found by its group
    // The message a frame of that id is: the one of the very id, else (J1939)
    // the one of its parameter group.
    const DbcMessage* find(u32 id, bool extended) const;
    void index();  // (again, once messages has changed: what find looks in)

private:
    std::map<u64, size_t> by_id_, by_group_;  // -> messages; (an id's bit 32: extended)
};
// A DBC file's text read; what could not be read in errors ("line 12: ...").
Dbc dbc_read(std::string_view text, std::vector<std::string>* errors);

// A file's networks: a DBC has one, a KCD file (Kayak's XML) one for each Bus.
struct CanNetwork {
    std::string name;  // ("" a DBC's)
    Dbc dbc;
};
std::vector<CanNetwork> kcd_read(std::string_view text, std::vector<std::string>* errors);  // cankcd.cpp
// Either, by what the text is.
std::vector<CanNetwork> can_networks(std::string_view text, std::vector<std::string>* errors);

struct CanFrame {
    double time = 0;     // seconds (the log's own clock)
    u32 id = 0;
    bool extended = false, remote = false, fd = false;
    u8 fd_flags = 0;     // (CAN FD's: 1 its data at the faster rate, 2 the sender's error state)
    u8 asked = 0;        // (remote: how many bytes it asks for)
    u32 packets = 0;     // a J1939 message joined from that many frames (j1939.hpp); 0: a frame of the bus
    std::string data;    // (its bytes)
    std::string iface;
};
// A line of candump's (-L's "(1700000000.123456) can0 123#DEADBEEF", or its
// own "  can0  123   [4]  DE AD BE EF", -ta's time before it), python-can's logger's
// ("Timestamp: 1700000000.123456  ID: 00000123  X Rx  DL:  4  de ad be ef
// Channel: can0") or a Vector ASC log's ("   1.234567 1  123   Rx   d 4
// DE AD BE EF"). False: not a frame.
bool can_frame_read(std::string_view line, CanFrame* out);

// The programs that reach a bus: SocketCAN's candump and cansend for an
// interface by its name ("can0"), python-can for any other
// ("slcan:/dev/ttyACM0", "pcan:PCAN_USBBUS1").
bool can_python(const std::string& bus, std::string* interface, std::string* channel);
std::vector<std::string> can_watch_argv(const std::string& bus);
// Whether several programs can be on the bus at once through this machine
// (a SocketCAN interface, a network's), not only the one that opened it.
bool can_bus_shared(const std::string& bus);
// `frame` as it is typed ("123#DEADBEEF", "18FEF100#01", "123#R"); empty when it is none.
std::vector<std::string> can_send_argv(const std::string& bus, const std::string& frame);

struct CanValue {
    std::string name, unit, text;  // text: the value as shown ("1500 rpm", "Reverse")
    double value = 0;
    bool none = false;  // (J1939's "not available" and "error": value says nothing)
};
// The frame's signals through its message (those its multiplexer picks;
// j1939: its values that J1939 keeps for "not available" and "error" are
// said so, as a message that is a parameter group's always are).
std::vector<CanValue> can_decode(const DbcMessage& m, std::string_view data, bool j1939 = false);
// A signal's raw bits out of the data (no factor nor offset).
u64 can_raw(const DbcSignal& s, std::string_view data);
// The bits of the data a signal is in, each from 0 (byte 0's lowest) up.
std::vector<u32> can_signal_bits(const DbcSignal& s);

std::string can_id_text(u32 id, bool extended);  // "123", "18FEF100"

// Frames as a sequence diagram (seqtrace.hpp): each from its DBC message's
// sender ("?" when it has none) to each node that reads one of its
// signals, or to the bus (the frame's interface, else "bus") when none
// does; what it says is the message's name and its values decoded, or its
// id and bytes without a message. participants: the nodes in order of
// first use.
std::vector<SeqMessage> can_sequence(const std::vector<CanFrame>& frames, const Dbc& dbc, std::vector<std::string>* participants);

// A VCD of the bus: its header (each message's signals as reals, and the
// last frame's id, length and data, for frames no message has), then a
// frame's changes at its time.
class CanVcd {
public:
    explicit CanVcd(const Dbc& dbc);
    std::string header() const;
    std::string frame(const CanFrame& f);

private:
    const Dbc& dbc_;
    std::map<std::pair<u32, std::string>, std::string> codes_;  // (message id, signal) -> its VCD code
    std::string id_code_, len_code_, data_code_;
    double t0_ = -1;
    std::string decls_;
};

}  // namespace blit
