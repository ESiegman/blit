#pragma once

// The WebSocket protocol's server side, as far as blit needs it (RFC 6455):
// the opening handshake read and answered, and frames taken apart and made.
// No sockets here: ideserver.cpp reads and writes them, and the tests give
// it bytes (tests/websocket_test.cpp).

#include <map>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit::ws {

// SHA-1 (the handshake's Sec-WebSocket-Accept is one) and base64, both of
// bytes.
std::string sha1(std::string_view bytes);  // 20 bytes
std::string base64(std::string_view bytes);
// What a server answers a client's Sec-WebSocket-Key with.
std::string accept_key(std::string_view key);

// A request's first line and headers (names lowercased; a header given
// twice: its values joined with ", ").
struct Request {
    std::string method, target;
    std::map<std::string, std::string, std::less<>> headers;
    std::string header(std::string_view name) const;  // "" if not there
};
// The request at the start of `in`: 1 and its length (to the blank line
// after its headers) when it is whole, 0 when more is to come, -1 when it
// is not HTTP or is longer than `most` bytes.
int parse_request(std::string_view in, Request* out, size_t* length, size_t most = 16384);

// Whether a request asks to become a WebSocket (GET, Upgrade: websocket,
// Connection: Upgrade, version 13, a key); why not in words if not.
bool is_upgrade(const Request& r, std::string* why);
// The answer that makes it one, with the first subprotocol it asked for
// (Claude Code asks for "mcp"; a client that asked for one wants it named).
std::string upgrade_answer(const Request& r);
// An answer that refuses it: "HTTP/1.1 401 Unauthorized" and why.
std::string refusal(int status, std::string_view why);

// Two strings compared in a time that does not depend on where they differ
// (a secret checked: nothing learnt from how long a wrong one took).
bool same_secret(std::string_view a, std::string_view b);

enum Op : u8 { kContinue = 0, kText = 1, kBinary = 2, kClose = 8, kPing = 9, kPong = 10 };

struct Frame {
    u8 op = 0;
    bool fin = true;
    std::string payload;  // unmasked
};
// A frame made: a server's are not masked; a client's are (with `mask`'s
// four bytes: the tests' client).
std::string frame(u8 op, std::string_view payload, bool fin = true, const char* mask = nullptr);
// The first frame in `in`, taken off it: 1 when one was whole, 0 when more
// is to come, -1 when the bytes break the protocol (a client's frame not
// masked when `masked` says it must be, reserved bits set, a control frame
// over 125 bytes or in parts, an unknown opcode) or its payload is over
// `most` bytes.
int take_frame(std::string& in, Frame* out, bool masked, u64 most);

// A whole message from its frames, a text's or a binary's (control frames
// that come between its parts are given back as they come).
class Reader {
public:
    explicit Reader(u64 most) : most_(most) {}
    // Takes what can be taken from `in`: 1 with a message (op kText or
    // kBinary, or a control frame) in *out, 0 when more is to come, -1 when
    // the client broke the protocol or a message is over `most` bytes.
    int next(std::string& in, Frame* out);

private:
    u64 most_;
    bool partial_ = false;
    Frame message_;
};

}  // namespace blit::ws
