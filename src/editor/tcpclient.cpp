// A connection to any host (tcpclient.hpp).
#include "tcpclient.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <deque>
#include <mutex>
#include <thread>

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fsio.hpp"  // (errno_text)
#include "process.hpp"
#include "threadstart.hpp"
#include "tlsline.hpp"

namespace blit {

namespace {
// How much may have come and not been taken before the reading waits.
constexpr size_t kMostUnread = 1u << 20;
#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;  // (macOS: SO_NOSIGPIPE on the socket)
#endif
}  // namespace

struct TcpClient::Shared {
    std::string host;
    int port = 0, timeout_ms = 0;
    Kind kind = kTcp;
    int wake[2] = {-1, -1};  // (send, take and the end of it wake the thread)
    std::mutex mu;
    std::function<void()> notify;  // (mu) none once it was let go of
    State state = kConnecting;
    std::string why, in, out;
    size_t sent = 0;  // (of `out`: how much has gone)
    std::vector<std::string> in_grams;  // (kUdp's: in and out a datagram each)
    std::deque<std::string> out_grams;
    size_t in_size = 0;                 // of what has not been taken, either way
    bool leave = false, fresh = false;

    ~Shared() {
        for (const int fd : wake)
            if (fd >= 0) ::close(fd);
    }
    void poke() {
        if (wake[1] >= 0) (void)!::write(wake[1], "x", 1);
    }
    // (mu) Something is new: told once until news() has been asked.
    void tell() {
        if (!std::exchange(fresh, true) && notify) notify();
    }
    void closed(std::string reason) {
        std::lock_guard lock(mu);
        if (state == kClosed) return;
        state = kClosed;
        why = std::move(reason);
        out.clear(), sent = 0, out_grams.clear();
        tell();
    }
    // Waits for a descriptor and for wake-ups; false once it was let go of.
    bool wait(int fd, short events, int ms, short* got) {
        pollfd p[2] = {{fd, events, 0}, {wake[0], POLLIN, 0}};
        const int n = ::poll(p, 2, ms);
        if (n > 0 && p[1].revents) {
            char buf[256];
            while (::read(wake[0], buf, sizeof buf) == static_cast<ssize_t>(sizeof buf)) {}
        }
        *got = n > 0 ? p[0].revents : 0;
        std::lock_guard lock(mu);
        return !leave;
    }
};

TcpClient::TcpClient(std::string host, int port, int timeout_ms, std::function<void()> notify, Kind kind) : s_(std::make_shared<Shared>()) {
    s_->host = std::move(host);
    s_->kind = kind;
    s_->port = port;
    s_->timeout_ms = std::max(1, timeout_ms);
    s_->notify = std::move(notify);
    if (!pipe_cloexec(s_->wake)) {
        s_->closed("no pipe could be made: " + errno_text(errno));
        return;
    }
    for (const int fd : s_->wake) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    // (On its own: a name's lookup cannot be called off, and nobody waits for it.)
    thread_start([s = s_] { run(s); }).detach();
}

TcpClient::~TcpClient() {
    {
        std::lock_guard lock(s_->mu);
        s_->leave = true;
        s_->notify = nullptr;
    }
    s_->poke();
}

TcpClient::Look TcpClient::take() {
    Look l;
    bool full;
    {
        std::lock_guard lock(s_->mu);
        full = std::exchange(s_->in_size, 0) >= kMostUnread;
        l.state = s_->state;
        l.why = s_->why;
        l.data.swap(s_->in);
        l.datagrams.swap(s_->in_grams);
        l.unsent = s_->out.size() - s_->sent;
        for (const std::string& g : s_->out_grams) l.unsent += g.size() + 1;  // (an empty one has yet to go too)
    }
    if (full) s_->poke();  // (there is room again)
    return l;
}

void TcpClient::send(std::string_view bytes) {
    {
        std::lock_guard lock(s_->mu);
        if (s_->state == kClosed) return;
        if (s_->kind == kUdp) s_->out_grams.emplace_back(bytes);
        else s_->out.append(bytes);
    }
    s_->poke();
}

bool TcpClient::news() {
    std::lock_guard lock(s_->mu);
    return std::exchange(s_->fresh, false);
}

namespace {

// A socket connected, or -1 and why ("": it was let go of). `wait`: Shared::wait.
template <class Wait>
int connect_to(const std::string& host, int port, int timeout_ms, bool datagrams, Wait wait, std::string* why) {
    const u64 until = now_ns() + static_cast<u64>(timeout_ms) * 1'000'000;
    addrinfo hints{}, *found = nullptr;
    hints.ai_family = AF_UNSPEC, hints.ai_socktype = datagrams ? SOCK_DGRAM : SOCK_STREAM;
    if (const int r = ::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found); r != 0) return *why = host + ": " + ::gai_strerror(r), -1;
    int fd = -1;
    std::string last = "no address";
    short got = 0;
    for (const addrinfo* p = found; p && fd < 0; p = p->ai_next) {
        fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);  // (no SOCK_CLOEXEC on macOS: set after)
        if (fd < 0) {
            last = errno_text(errno);
            continue;
        }
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
        const int one = 1;
        if (!datagrams) ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);  // (a short request goes at once)
#if defined(SO_NOSIGPIPE)
        ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        int err = ::connect(fd, p->ai_addr, p->ai_addrlen) == 0 ? 0 : errno;
        if (err == EINPROGRESS) {
            got = 0;
            for (u64 now = now_ns(); !got && now < until; now = now_ns())
                if (!wait(fd, POLLOUT, static_cast<int>((until - now) / 1'000'000 + 1), &got)) {
                    ::close(fd);
                    ::freeaddrinfo(found);
                    return why->clear(), -1;
                }
            socklen_t len = sizeof err;
            if (!got) err = ETIMEDOUT;
            else if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) err = errno;
        }
        if (err) {
            last = err == ETIMEDOUT ? std::string("timed out") : errno_text(err);
            ::close(fd);
            fd = -1;
        }
    }
    ::freeaddrinfo(found);
    if (fd < 0) *why = last;
    return fd;
}

}  // namespace

void TcpClient::run(const std::shared_ptr<Shared>& s) {
    const bool grams = s->kind == kUdp;
    std::unique_ptr<TlsLine> tls;
    int fd = -1;
    std::string why;
    if (s->kind == kTls) {
        tls = TlsLine::open(s->host, s->port, s->timeout_ms, &why);
        if (tls) fd = tls->fd();
    } else {
        fd = connect_to(s->host, s->port, s->timeout_ms, grams, [&](int f, short events, int ms, short* got) { return s->wait(f, events, ms, got); }, &why);
        if (fd < 0 && why.empty()) return;
    }
    if (fd < 0) return s->closed(why);
    {
        std::lock_guard lock(s->mu);
        s->state = kOpen;
        s->tell();
    }
    const auto failed = [&] { return tls && errno == EIO && !tls->why().empty() ? tls->why() : errno_text(errno); };
    std::string buf(65536, '\0');
    bool more = false;  // (TLS: there may be bytes read already, which poll does not know of)
    short got = 0;
    while (true) {
        short events = 0;
        bool room;
        {
            std::lock_guard lock(s->mu);
            room = s->in_size < kMostUnread;
            if (room) events |= POLLIN;
            if (!s->out.empty() || !s->out_grams.empty()) events |= POLLOUT;
        }
        if (!s->wait(fd, events, more && room ? 0 : -1, &got)) break;
        if (got & POLLOUT) {
            std::string part;  // (sent with no lock held; a piece at a time)
            {
                std::lock_guard lock(s->mu);
                part = grams ? s->out_grams.front() : s->out.substr(s->sent, 256u << 10);
            }
            const ssize_t n = tls ? tls->send(part.data(), part.size()) : ::send(fd, part.data(), part.size(), kSendFlags);
            if (n < 0 && errno != EAGAIN && errno != EINTR) {
                s->closed(failed());
                break;
            }
            if (n >= 0) {
                std::lock_guard lock(s->mu);
                if (grams) {
                    s->out_grams.pop_front();
                    if (s->out_grams.empty()) s->tell();
                } else if ((s->sent += static_cast<size_t>(n)) == s->out.size()) {
                    s->out.clear(), s->sent = 0;
                    s->tell();
                }
            }
        }
        // (An end or an error is heard while the reading waits too: poll says it unasked. It is read then, past the most.)
        if (got & (POLLIN | POLLHUP | POLLERR) || (more && room)) {
            const ssize_t n = tls ? tls->recv(buf.data(), buf.size()) : ::recv(fd, buf.data(), buf.size(), 0);
            more = tls && n > 0;
            if (n == 0 && !grams) {
                s->closed("closed");
                break;
            }
            if (n < 0 && errno != EAGAIN && errno != EINTR) {
                s->closed(failed());
                break;
            }
            if (n >= 0) {
                std::lock_guard lock(s->mu);
                if (grams) s->in_grams.emplace_back(buf.data(), static_cast<size_t>(n)), s->in_size += static_cast<size_t>(n) + 1;
                else s->in.append(buf.data(), static_cast<size_t>(n)), s->in_size += static_cast<size_t>(n);
                s->tell();
            }
        }
    }
    if (!tls) ::close(fd);
}

}  // namespace blit
