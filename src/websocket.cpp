#include "websocket.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace blit::ws {

namespace {

u32 rol(u32 x, int n) { return (x << n) | (x >> (32 - n)); }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Whether a comma-separated header names `token` (case aside): "keep-alive, Upgrade".
bool has_token(std::string_view list, std::string_view token) {
    while (!list.empty()) {
        const size_t comma = list.find(',');
        const std::string_view one = trim(list.substr(0, comma));
        if (lower(one) == lower(token)) return true;
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
    return false;
}

}  // namespace

// (FIPS 180-4's SHA-1: the handshake needs it, nothing secret is hashed.)
std::string sha1(std::string_view bytes) {
    u32 h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::string m(bytes);
    const u64 bits = static_cast<u64>(bytes.size()) * 8;
    m.push_back(static_cast<char>(0x80));
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; --i) m.push_back(static_cast<char>((bits >> (i * 8)) & 0xff));
    for (size_t at = 0; at < m.size(); at += 64) {
        u32 w[80];
        for (int i = 0; i < 16; ++i) {
            const auto* p = reinterpret_cast<const unsigned char*>(m.data() + at + static_cast<size_t>(i) * 4);
            w[i] = (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | u32(p[3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            u32 f, k;
            if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999u;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1u;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDCu;
            else f = b ^ c ^ d, k = 0xCA62C1D6u;
            const u32 t = rol(a, 5) + f + e + k + w[i];
            e = d, d = c, c = rol(b, 30), b = a, a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    }
    std::string out;
    for (const u32 v : h)
        for (int i = 3; i >= 0; --i) out.push_back(static_cast<char>((v >> (i * 8)) & 0xff));
    return out;
}

std::string base64(std::string_view bytes) {
    static const char* const kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3) {
        const u32 v = (u32(static_cast<u8>(bytes[i])) << 16) | (u32(static_cast<u8>(bytes[i + 1])) << 8) | u32(static_cast<u8>(bytes[i + 2]));
        for (int s = 18; s >= 0; s -= 6) out.push_back(kAlphabet[(v >> s) & 63]);
    }
    if (const size_t left = bytes.size() - i; left) {
        const u32 v = (u32(static_cast<u8>(bytes[i])) << 16) | (left > 1 ? u32(static_cast<u8>(bytes[i + 1])) << 8 : 0);
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
        out.push_back(left > 1 ? kAlphabet[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
    return out;
}

std::string accept_key(std::string_view key) { return base64(sha1(std::string(trim(key)) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")); }

std::string Request::header(std::string_view name) const {
    const auto it = headers.find(lower(name));
    return it == headers.end() ? std::string() : it->second;
}

int parse_request(std::string_view in, Request* out, size_t* length, size_t most) {
    size_t end = in.find("\r\n\r\n");
    size_t sep = 4;
    if (const size_t bare = in.find("\n\n"); bare != std::string_view::npos && (end == std::string_view::npos || bare < end)) end = bare, sep = 2;
    if (end == std::string_view::npos) return in.size() > most ? -1 : 0;
    if (end + sep > most) return -1;
    *out = Request();
    std::string_view head = in.substr(0, end);
    bool first = true;
    while (!head.empty()) {
        const size_t nl = head.find('\n');
        std::string_view line = head.substr(0, nl);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        head = nl == std::string_view::npos ? std::string_view() : head.substr(nl + 1);
        if (first) {
            first = false;
            const size_t a = line.find(' ');
            const size_t b = a == std::string_view::npos ? a : line.find(' ', a + 1);
            if (a == std::string_view::npos || b == std::string_view::npos || !line.substr(b + 1).starts_with("HTTP/1.")) return -1;
            out->method = std::string(line.substr(0, a));
            out->target = std::string(line.substr(a + 1, b - a - 1));
            continue;
        }
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) return -1;
        const std::string name = lower(trim(line.substr(0, colon)));
        const std::string value(trim(line.substr(colon + 1)));
        auto [it, fresh] = out->headers.emplace(name, value);
        if (!fresh) it->second += ", " + value;
    }
    if (first) return -1;
    *length = end + sep;
    return 1;
}

bool is_upgrade(const Request& r, std::string* why) {
    if (r.method != "GET") return *why = "not a GET", false;
    if (!has_token(r.header("upgrade"), "websocket")) return *why = "no Upgrade: websocket", false;
    if (!has_token(r.header("connection"), "upgrade")) return *why = "no Connection: Upgrade", false;
    if (r.header("sec-websocket-version") != "13") return *why = "not version 13", false;
    if (r.header("sec-websocket-key").empty()) return *why = "no Sec-WebSocket-Key", false;
    return true;
}

std::string upgrade_answer(const Request& r) {
    std::string out = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept_key(r.header("sec-websocket-key")) + "\r\n";
    if (const std::string asked = r.header("sec-websocket-protocol"); !asked.empty()) out += "Sec-WebSocket-Protocol: " + std::string(trim(std::string_view(asked).substr(0, asked.find(',')))) + "\r\n";
    return out + "\r\n";
}

std::string refusal(int status, std::string_view why) {
    const char* const name = status == 401 ? "Unauthorized" : status == 403 ? "Forbidden" : status == 413 ? "Payload Too Large" : "Bad Request";
    return "HTTP/1.1 " + std::to_string(status) + " " + name + "\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(why.size() + 1) + "\r\nConnection: close\r\n\r\n" + std::string(why) + "\n";
}

bool same_secret(std::string_view a, std::string_view b) {
    unsigned char diff = a.size() == b.size() ? 0 : 1;
    const size_t n = std::max(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) diff |= static_cast<unsigned char>((i < a.size() ? a[i] : 0) ^ (i < b.size() ? b[i] : 0));
    return diff == 0;
}

std::string frame(u8 op, std::string_view payload, bool fin, const char* mask) {
    std::string out;
    out.push_back(static_cast<char>((fin ? 0x80 : 0) | (op & 0x0f)));
    const u8 m = mask ? 0x80 : 0;
    const u64 n = payload.size();
    if (n < 126) {
        out.push_back(static_cast<char>(m | n));
    } else if (n <= 0xffff) {
        out.push_back(static_cast<char>(m | 126));
        out.push_back(static_cast<char>(n >> 8));
        out.push_back(static_cast<char>(n & 0xff));
    } else {
        out.push_back(static_cast<char>(m | 127));
        for (int i = 7; i >= 0; --i) out.push_back(static_cast<char>((n >> (i * 8)) & 0xff));
    }
    if (!mask) return out.append(payload);
    out.append(mask, 4);
    for (size_t i = 0; i < payload.size(); ++i) out.push_back(static_cast<char>(payload[i] ^ mask[i % 4]));
    return out;
}

int take_frame(std::string& in, Frame* out, bool masked, u64 most) {
    if (in.size() < 2) return 0;
    const u8 b0 = static_cast<u8>(in[0]), b1 = static_cast<u8>(in[1]);
    const u8 op = b0 & 0x0f;
    const bool fin = b0 & 0x80;
    if (b0 & 0x70) return -1;  // (no extension was agreed: its bits must be 0)
    if (op != kContinue && op != kText && op != kBinary && op != kClose && op != kPing && op != kPong) return -1;
    const bool has_mask = b1 & 0x80;
    if (masked && !has_mask) return -1;  // (a client's frames are masked, always: RFC 6455 5.1)
    u64 n = b1 & 0x7f;
    size_t at = 2;
    if (n == 126) {
        if (in.size() < 4) return 0;
        n = (u64(static_cast<u8>(in[2])) << 8) | u64(static_cast<u8>(in[3]));
        at = 4;
    } else if (n == 127) {
        if (in.size() < 10) return 0;
        n = 0;
        for (int i = 0; i < 8; ++i) n = (n << 8) | u64(static_cast<u8>(in[2 + static_cast<size_t>(i)]));
        if (n >> 63) return -1;
        at = 10;
    }
    if (op >= kClose && (n > 125 || !fin)) return -1;
    if (n > most) return -1;
    const size_t mask_at = at;
    if (has_mask) at += 4;
    if (in.size() < at + n) return 0;
    out->op = op, out->fin = fin;
    out->payload.assign(in, at, static_cast<size_t>(n));
    if (has_mask)
        for (size_t i = 0; i < out->payload.size(); ++i) out->payload[i] = static_cast<char>(out->payload[i] ^ in[mask_at + i % 4]);
    in.erase(0, at + static_cast<size_t>(n));
    return 1;
}

int Reader::next(std::string& in, Frame* out) {
    for (;;) {
        Frame f;
        const int got = take_frame(in, &f, true, most_);
        if (got <= 0) return got;
        if (f.op >= kClose) {  // (a control frame: may come between a message's parts)
            *out = std::move(f);
            return 1;
        }
        const bool last = f.fin;
        if (f.op == kContinue) {
            if (!partial_) return -1;
            if (message_.payload.size() + f.payload.size() > most_) return -1;
            message_.payload += f.payload;
        } else {
            if (partial_) return -1;  // (a new message before the last one ended)
            message_ = std::move(f);
        }
        partial_ = !last;
        if (last) {
            message_.fin = true;
            *out = std::move(message_);
            message_ = Frame();
            return 1;
        }
    }
}

}  // namespace blit::ws
