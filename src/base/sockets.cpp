#include "sockets.hpp"

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <utility>

namespace blit {

namespace {

// (A short request goes at once. A Unix socket has no such thing, and says so to nobody.)
void no_delay(int fd) {
    const int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
}

}  // namespace

void fd_nonblocking(int fd) { ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK); }

void socket_own(int fd) {
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

NetWait net_wait(std::function<bool()> stopped) {
    return [stopped = std::move(stopped)](int fd, short events, int ms, short* got) {
        if (stopped && stopped()) return false;
        pollfd p{fd, events, 0};
        *got = ::poll(&p, 1, stopped ? std::min(ms, 100) : ms) > 0 ? p.revents : short{0};
        return true;
    };
}

int net_connect(const std::string& host, int port, int ms, const NetWait& wait, NetFail* fail, bool datagrams) {
    *fail = {};
    addrinfo hints{}, *found = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = datagrams ? SOCK_DGRAM : SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;
    if (const int r = ::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found); r != 0) {
        fail->lookup = ::gai_strerror(r);
        return -1;
    }
    u64 left = 0;  // (addresses)
    for (const addrinfo* a = found; a; a = a->ai_next) ++left;
    const u64 end = now_ns() + static_cast<u64>(std::max(ms, 1)) * 1'000'000;
    int out = -1;
    for (const addrinfo* a = found; a && out < 0 && !fail->called_off; a = a->ai_next, --left) {
        const int fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) {
            fail->err = errno;
            continue;
        }
        socket_own(fd);
        fd_nonblocking(fd);
        if (!datagrams) no_delay(fd);
        int err = ::connect(fd, a->ai_addr, a->ai_addrlen) == 0 ? 0 : errno;
        if (err == EINPROGRESS) {
            const u64 from = now_ns(), until = from < end ? from + (end - from) / left : from;
            short got = 0;
            for (u64 now = from; !got && now < until && !fail->called_off; now = now_ns()) fail->called_off = !wait(fd, POLLOUT, static_cast<int>((until - now) / 1'000'000 + 1), &got);
            socklen_t len = sizeof err;
            if (!got) err = ETIMEDOUT;
            else if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) err = errno;
        }
        fail->err = err;
        if (err) ::close(fd);
        else out = fd;
    }
    ::freeaddrinfo(found);
    return out;
}

int net_listen(u16 port, bool lan, u16* bound, std::string* why) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        *why = std::strerror(errno);
        return -1;
    }
    socket_own(fd);
    fd_nonblocking(fd);
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(lan ? INADDR_ANY : INADDR_LOOPBACK);
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 || ::listen(fd, 4) != 0) {
        *why = errno == EADDRINUSE ? "port " + std::to_string(port) + " is in use" : std::string(std::strerror(errno));
        ::close(fd);
        return -1;
    }
    socklen_t len = sizeof a;
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
    if (bound) *bound = ntohs(a.sin_port);
    return fd;
}

int net_accept(int listener) {
    const int fd = ::accept(listener, nullptr, nullptr);
    if (fd < 0) return -1;
    socket_own(fd);
    fd_nonblocking(fd);
    no_delay(fd);
    return fd;
}

}  // namespace blit
