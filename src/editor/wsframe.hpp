#pragma once
// A WebSocket's client (RFC 6455) as bytes: the request that opens one, the
// server's answer to it, and messages into frames and back. Pure, tested by
// tests/nettalk_test.cpp; nettalk.hpp talks with it.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// What Sec-WebSocket-Accept must say to a key.
std::string ws_accept(std::string_view key);
// The request (key: 16 random bytes in Base64). Headers of one's own come
// after blit's, or in their place.
std::string ws_request(const std::string& server, const std::string& path, const std::string& key, const std::vector<std::pair<std::string, std::string>>& headers);
// The server's answer read: false while it is not all here. *used: its
// bytes; *why: "" when it opened one, else what it said instead.
bool ws_answer(std::string_view got, const std::string& key, size_t* used, std::string* why);

enum class WsOp : u8 { kMore = 0, kText = 1, kBinary = 2, kClose = 8, kPing = 9, kPong = 10 };
// A message as one frame, masked as a client's must be.
std::string ws_frame(WsOp op, std::string_view payload, u32 mask);

struct WsMessage {
    WsOp op = WsOp::kText;
    std::string bytes;
};
// The server's frames, a message at a time, however they were cut up.
class WsReader {
public:
    void add(std::string_view bytes) { in_ += bytes; }
    std::optional<WsMessage> next();
    // What is wrong with what came ("": nothing): nothing more is read then.
    const std::string& fault() const { return fault_; }

private:
    std::string in_, whole_;
    WsOp op_ = WsOp::kMore;
    std::string fault_;
};
// A close's payload in words: "1000", "1011: the server broke".
std::string ws_close_said(std::string_view payload);

}  // namespace blit
