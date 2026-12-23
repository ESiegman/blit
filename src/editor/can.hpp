#pragma once

// CAN bus frames and DBC files (appcan.cpp): a DBC's messages and signals
// read (multiplexed ones, value tables, Intel and Motorola byte orders,
// signed and unsigned, factor and offset), frames read from the lines
// candump, python-can's logger and Vector's ASC logs write, each decoded
// through the DBC; and a VCD of the bus written as it comes, for a wave
// tab. Nothing here runs anything.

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
    double factor = 1, offset = 0, min = 0, max = 0;
    int mux = -1;            // (mN: only when the message's multiplexer is N)
    bool multiplexer = false;  // (M: it is the multiplexer)
    std::map<i64, std::string> values;  // VAL_: a raw value's name
    std::vector<std::string> receivers;  // the nodes that read it (Vector__XXX: none)
};

struct DbcMessage {
    u32 id = 0;
    bool extended = false;
    std::string name, sender;
    u32 length = 0;
    std::vector<DbcSignal> signals;
};

struct Dbc {
    std::vector<DbcMessage> messages;
    const DbcMessage* find(u32 id, bool extended) const;
};
// A DBC file's text read; what could not be read in errors ("line 12: ...").
Dbc dbc_read(std::string_view text, std::vector<std::string>* errors);

struct CanFrame {
    double time = 0;     // seconds (the log's own clock)
    u32 id = 0;
    bool extended = false, remote = false, fd = false;
    std::string data;    // (its bytes)
    std::string iface;
};
// A line of candump's (-L's "(1700000000.123456) can0 123#DEADBEEF", or its
// own "  can0  123   [4]  DE AD BE EF"), python-can's logger's
// ("Timestamp: 1700000000.123456  ID: 00000123  X Rx  DL:  4  de ad be ef
// Channel: can0") or a Vector ASC log's ("   1.234567 1  123   Rx   d 4
// DE AD BE EF"). False: not a frame.
bool can_frame_read(std::string_view line, CanFrame* out);

// The programs that reach a bus: SocketCAN's candump and cansend for an
// interface by its name ("can0"), python-can for any other
// ("slcan:/dev/ttyACM0", "pcan:PCAN_USBBUS1").
bool can_python(const std::string& bus, std::string* interface, std::string* channel);
std::vector<std::string> can_watch_argv(const std::string& bus);
// `frame` as it is typed ("123#DEADBEEF", "18FEF100#01", "123#R"); empty when it is none.
std::vector<std::string> can_send_argv(const std::string& bus, const std::string& frame);

struct CanValue {
    std::string name, unit, text;  // text: the value as shown ("1500 rpm", "Reverse")
    double value = 0;
};
// The frame's signals through its message (those its multiplexer picks).
std::vector<CanValue> can_decode(const DbcMessage& m, std::string_view data);
// A signal's raw bits out of the data (no factor nor offset).
u64 can_raw(const DbcSignal& s, std::string_view data);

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
