#include "simlink.hpp"

#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "loopback.hpp"
#include "process.hpp"

namespace blit {

void SimLink::close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    in.clear();
}

bool SimLink::dial_unix(const std::string& path, int ms, const std::function<bool()>& alive) {
    close();
    sockaddr_un a{};
    if (path.size() >= sizeof a.sun_path) return false;
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
    for (const i64 until = process_now_ms() + ms;;) {
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return false;
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0) {
            ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
            fd_ = fd;
            return true;
        }
        ::close(fd);
        if (process_now_ms() > until || !alive()) return false;
        ::poll(nullptr, 0, 5);
    }
}

bool SimLink::dial_port(u16 port, int ms, const std::function<bool()>& alive) {
    close();
    for (const i64 until = process_now_ms() + ms;;) {
        std::string why;
        LoopbackEnd end;
        end.port = port;
        if (const LoopbackConn c = loopback_dial_tcp(end, &why); c.in >= 0) {
            fd_ = c.in;
            return true;
        }
        if (process_now_ms() > until || !alive()) return false;
        ::poll(nullptr, 0, 20);
    }
}

namespace {

ssize_t put(int fd, std::string_view bytes) {
#ifdef MSG_NOSIGNAL
    return ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
#else
    return ::send(fd, bytes.data(), bytes.size(), 0);  // (main ignores SIGPIPE)
#endif
}

}  // namespace

bool SimLink::send(std::string_view bytes) {
    while (!bytes.empty()) {
        if (fd_ < 0) return false;
        const ssize_t n = put(fd_, bytes);
        if (n > 0) {
            bytes.remove_prefix(static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno != EAGAIN) return false;
        pollfd p{fd_, POLLOUT, 0};
        if (::poll(&p, 1, 2000) <= 0) return false;
    }
    return true;
}

void SimLink::post(std::string_view bytes) {
    out_.append(bytes.substr(0, kMost - std::min(kMost, out_.size())));
    flush();
}

void SimLink::flush() {
    while (fd_ >= 0 && !out_.empty()) {
        const ssize_t n = put(fd_, out_);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        out_.erase(0, static_cast<size_t>(n));
    }
}

bool SimLink::fill() {
    if (fd_ < 0) return false;
    char b[16384];
    for (;;) {
        const ssize_t n = ::recv(fd_, b, sizeof b, 0);
        if (n > 0) {
            in.append(b, static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        return n < 0 && errno == EAGAIN;
    }
}

bool SimLink::wait(int ms) {
    if (fd_ < 0) return false;
    pollfd p{fd_, POLLIN, 0};
    return ::poll(&p, 1, ms) > 0;
}

}  // namespace blit
