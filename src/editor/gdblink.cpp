#include "gdblink.hpp"

#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <utility>

#include "gdbpacket.hpp"

namespace blit {

namespace {

int nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1; }

}  // namespace

std::string gdb_hex(std::string_view bytes) {
    std::string out;
    for (const char c : bytes) out += "0123456789abcdef"[static_cast<u8>(c) >> 4], out += "0123456789abcdef"[static_cast<u8>(c) & 15];
    return out;
}

bool gdb_unhex(std::string_view hex, std::string* bytes) {
    bytes->clear();
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        const int high = nibble(hex[i]), low = nibble(hex[i + 1]);
        if (high < 0 || low < 0) return false;
        *bytes += static_cast<char>(high << 4 | low);
    }
    return hex.size() % 2 == 0;
}

void GdbLink::drop() {
    if (conn_.out >= 0 && conn_.out != conn_.in) ::close(conn_.out);
    if (conn_.in >= 0) ::close(conn_.in);
    conn_ = {};
    came_.clear();
}

bool GdbLink::dial(std::string* why) {
    drop();
    conn_ = dial_ ? dial_(end_, why, {}) : loopback_dial_tcp(end_, why);
    if (open()) return true;
    if (why->empty()) *why = "cannot reach " + end_.text();
    return false;
}

bool GdbLink::send(std::string_view bytes, std::string* why) {
    const int fd = conn_.out >= 0 ? conn_.out : conn_.in;
    const u64 until = now_ns() + static_cast<u64>(kAnswerMs) * 1'000'000;
    while (!bytes.empty()) {
        const ssize_t n = fd < 0 ? -1 : ::write(fd, bytes.data(), bytes.size());
        if (n > 0) {
            bytes.remove_prefix(static_cast<size_t>(n));
            continue;
        }
        pollfd p{fd, POLLOUT, 0};
        if (fd < 0 || (n < 0 && errno != EAGAIN && errno != EINTR) || now_ns() > until) return *why = "the gdb server closed the connection", drop(), false;
        ::poll(&p, 1, 50);
    }
    return true;
}

GdbLink::Got GdbLink::next(std::string* body, std::string* why, int ms) {
    const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;
    while (!gdb_packet_next(&came_, body)) {
        const u64 now = now_ns();
        pollfd p{conn_.in, POLLIN, 0};
        if (open() && (now >= until || ::poll(&p, 1, static_cast<int>((until - now) / 1'000'000) + 1) == 0)) {
            if (now_ns() < until) continue;
            return kNone;
        }
        char b[4096];
        const ssize_t n = open() ? ::read(conn_.in, b, sizeof b) : 0;
        if (n > 0) came_.append(b, static_cast<size_t>(n));
        else if (n == 0 || (errno != EAGAIN && errno != EINTR)) return *why = "the gdb server closed the connection", drop(), kLost;
    }
    return send("+", why) ? kPacket : kLost;
}

bool GdbLink::packet(std::string* body, std::string* why, int ms) {
    const Got got = next(body, why, ms);
    if (got == kNone) *why = "the gdb server took too long to answer", drop();
    return got == kPacket;
}

}  // namespace blit
