#pragma once
// A conversation with a server (a WebSocket, TCP, UDP) as nettext.hpp's
// request asks for it: what is to be sent and when, what came, and all of
// it as text; and an HTTP answer as text. No socket and no clock here:
// tcpclient.hpp's bytes go in and out, tested by tests/nettalk_test.cpp.
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "nettext.hpp"
#include "viewtext.hpp"
#include "wsframe.hpp"

namespace blit {

class NetTalk {
public:
    // now: ms, any clock's; random: 32 bits of it (a WebSocket's key and masks).
    NetTalk(NetAsk ask, i64 now, std::function<u32()> random);

    enum State : u8 { kConnecting, kOpen, kEnded };
    // What the connection did. (came: a datagram, or a part of the stream.)
    void connected(i64 now);
    void came(std::string_view bytes, i64 now);
    void ended(const std::string& why, i64 now);
    // More messages on it, while it is open (net_fill's: its secrets are hidden too).
    bool send(const NetAsk& more, i64 now);
    // Closed from here ("stopped"): a WebSocket's goodbye said first.
    void stop(const std::string& why, i64 now);

    // The bytes to be sent now, in order (UDP: a datagram each).
    std::vector<std::string> out();
    State state() const { return state_; }
    bool failed() const { return failed_; }
    // When nothing will have come for as long as is waited (0: it stays
    // open), and ended if that is now.
    i64 quiet_at() const;
    void quiet(i64 now);
    // "open, 2 sent, 3 received", "closed 1000", "Connection refused".
    std::string said() const;
    const NetAsk& ask() const { return ask_; }
    ViewText view() const;

private:
    struct Entry {
        enum Way : u8 { kSent, kCame, kNote } way = kNote;
        i64 ms = 0;
        bool hex = false;
        std::string bytes;
    };
    void add(Entry::Way way, bool hex, std::string bytes, i64 now);
    void put(const NetSend& s, i64 now);
    void go_on(i64 now);  // the messages whose turn it is
    void end(const std::string& why, bool failed, i64 now);
    void take_ws(i64 now);

    NetAsk ask_;
    i64 started_ = 0, last_ = 0;
    std::function<u32()> random_;
    State state_ = kConnecting;
    bool line_up_ = false, failed_ = false;  // (line_up_: connected, a WebSocket perhaps not open yet)
    std::string why_, key_, head_;
    WsReader ws_;
    size_t next_ = 0;         // of ask_.sends
    bool heard_ = false;      // something came since the last was sent
    u64 sent_ = 0, came_ = 0, dropped_ = 0;
    size_t kept_ = 0;         // bytes in entries_
    std::vector<std::string> out_;
    std::deque<Entry> entries_;
};

// An HTTP answer: its status, its headers, its body (JSON spread over
// lines, what is no text in hex); ms: how long it took.
ViewText net_reply_view(const NetAsk& ask, const HttpAnswer& a, i64 ms);
// "200 OK, 1.2 KB, 34 ms".
std::string net_reply_said(const HttpAnswer& a, i64 ms);

// JSON with a line for each thing in it, its numbers and strings as they
// were written ("": it is not JSON).
std::string json_spread(std::string_view text);
bool net_is_text(std::string_view bytes);

}  // namespace blit
