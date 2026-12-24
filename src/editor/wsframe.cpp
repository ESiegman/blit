// A WebSocket's client as bytes (wsframe.hpp).
#include "wsframe.hpp"

#include <algorithm>
#include <cctype>

#include "base64.hpp"
#include "checksum.hpp"

namespace blit {

namespace {

constexpr u64 kMostMessage = 32u << 20;
constexpr size_t kMostHead = 64u << 10;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::string ws_accept(std::string_view key) { return to_base64(check_work(*check_kind("SHA-1"), std::string(key) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")); }

std::string ws_request(const std::string& server, const std::string& path, const std::string& key, const std::vector<std::pair<std::string, std::string>>& headers) {
    std::string out = "GET " + path + " HTTP/1.1\r\n";
    for (const auto& [name, value] : {std::pair<std::string, std::string>{"Host", server}, {"Upgrade", "websocket"}, {"Connection", "Upgrade"}, {"Sec-WebSocket-Key", key}, {"Sec-WebSocket-Version", "13"}})
        if (name == "Sec-WebSocket-Key" || std::ranges::none_of(headers, [&](const auto& h) { return lower(h.first) == lower(name); })) out += name + ": " + value + "\r\n";
    for (const auto& [name, value] : headers)
        if (lower(name) != "sec-websocket-key") out += name + ": " + value + "\r\n";
    return out + "\r\n";
}

bool ws_answer(std::string_view got, const std::string& key, size_t* used, std::string* why) {
    why->clear();
    const size_t end = got.find("\r\n\r\n");
    if (end == std::string_view::npos) {
        if (got.size() > kMostHead || (got.size() >= 5 && !got.starts_with("HTTP/"))) return *used = got.size(), *why = "the answer is not HTTP", true;
        return false;
    }
    *used = end + 4;
    const std::string_view head = got.substr(0, end);
    const std::string_view first = head.substr(0, head.find("\r\n"));
    const size_t sp = first.find(' ');
    const std::string_view status = sp == std::string_view::npos ? std::string_view() : first.substr(sp + 1);
    if (!status.starts_with("101")) return *why = "the server opened no WebSocket: " + std::string(status), true;
    for (size_t at = first.size(); at < head.size();) {
        at += 2;
        const size_t nl = std::min(head.find("\r\n", at), head.size());
        const std::string_view line = head.substr(at, nl - at);
        at = nl;
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || lower(line.substr(0, colon)) != "sec-websocket-accept") continue;
        std::string_view v = line.substr(colon + 1);
        while (v.starts_with(' ')) v.remove_prefix(1);
        while (v.ends_with(' ')) v.remove_suffix(1);
        if (v == ws_accept(key)) return true;
        break;
    }
    return *why = "the server's answer is not to this request (Sec-WebSocket-Accept)", true;
}

std::string ws_frame(WsOp op, std::string_view payload, u32 mask) {
    std::string out(1, static_cast<char>(0x80 | static_cast<u8>(op)));
    const u64 n = payload.size();
    const auto size = [&](int bytes) {
        for (int i = bytes - 1; i >= 0; --i) out += static_cast<char>(n >> (8 * i) & 0xFF);
    };
    if (n < 126) out += static_cast<char>(0x80 | n);
    else if (n < 65536) out += static_cast<char>(0x80 | 126), size(2);
    else out += static_cast<char>(0x80 | 127), size(8);
    char m[4];
    for (int i = 0; i < 4; ++i) out += m[i] = static_cast<char>(mask >> (24 - 8 * i) & 0xFF);
    for (size_t i = 0; i < payload.size(); ++i) out += static_cast<char>(payload[i] ^ m[i % 4]);
    return out;
}

std::optional<WsMessage> WsReader::next() {
    while (fault_.empty() && in_.size() >= 2) {
        const u8 b0 = static_cast<u8>(in_[0]), b1 = static_cast<u8>(in_[1]);
        const WsOp op = static_cast<WsOp>(b0 & 15);
        const bool last = b0 & 0x80, control = (b0 & 8) != 0;
        u64 n = b1 & 127;
        size_t head = 2;
        if (const size_t more = n == 126 ? 2 : n == 127 ? 8 : 0; more) {
            if (in_.size() < head + more) return {};
            n = 0;
            for (size_t i = 0; i < more; ++i) n = n << 8 | static_cast<u8>(in_[head + i]);
            head += more;
        }
        const bool known = op == WsOp::kMore || op == WsOp::kText || op == WsOp::kBinary || op == WsOp::kClose || op == WsOp::kPing || op == WsOp::kPong;
        if (b0 & 0x70 || !known || b1 & 0x80 || (control && (n > 125 || !last))) return fault_ = "the server sent what is no WebSocket frame", std::nullopt;
        if (!control && (op == WsOp::kMore) == (op_ == WsOp::kMore)) return fault_ = "the server's message is out of order", std::nullopt;
        if (n > kMostMessage || whole_.size() + n > kMostMessage) return fault_ = "a message of more than 32 MB", std::nullopt;
        if (in_.size() - head < n) return {};
        std::string bytes = in_.substr(head, n);
        in_.erase(0, head + n);
        if (control) return WsMessage{op, std::move(bytes)};
        if (op != WsOp::kMore) op_ = op;
        whole_ += bytes;
        if (last) return WsMessage{std::exchange(op_, WsOp::kMore), std::exchange(whole_, {})};
    }
    return {};
}

std::string ws_close_said(std::string_view payload) {
    if (payload.size() < 2) return {};
    const int code = static_cast<u8>(payload[0]) << 8 | static_cast<u8>(payload[1]);
    return std::to_string(code) + (payload.size() > 2 ? ": " + std::string(payload.substr(2)) : "");
}

}  // namespace blit
