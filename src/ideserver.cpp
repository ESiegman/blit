#include "ideserver.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/random.h>  // (getentropy: macOS declares it here alone)
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>

#include "json.hpp"
#include "loopback.hpp"
#include "websocket.hpp"

namespace blit {

namespace {

std::atomic<u64> next_client{1};  // (every server's clients numbered apart: the app tells them apart by number alone)

constexpr u64 kHandshakeNs = 5'000'000'000ull;  // a connection has this long to say who it is

void nonblocking(int fd) {
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

void no_sigpipe([[maybe_unused]] int fd) {
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

ssize_t send_some(int fd, const char* p, size_t n) {
#ifdef MSG_NOSIGNAL
    return ::send(fd, p, n, MSG_NOSIGNAL);
#else
    return ::send(fd, p, n, 0);
#endif
}

bool random_fill(unsigned char* out, size_t n) {
#if defined(__APPLE__) || defined(__linux__)
    if (::getentropy(out, n) == 0) return true;
#endif
    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    size_t got = 0;
    while (got < n) {
        const ssize_t k = ::read(fd, out + got, n - got);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        got += static_cast<size_t>(k);
    }
    ::close(fd);
    return got == n;
}

}  // namespace

std::string ide_token() {
    unsigned char b[16];
    if (!random_fill(b, sizeof b)) return {};
    static const char d[] = "0123456789abcdef";
    std::string out;
    for (const unsigned char c : b) out += d[c >> 4], out += d[c & 15];
    return out;
}

std::string ide_lock_dir() {
    if (const char* c = std::getenv("CLAUDE_CONFIG_DIR"); c && *c) return std::string(c) + "/ide";
    const char* home = std::getenv("HOME");
    return std::string(home && *home ? home : "/tmp") + "/.claude/ide";
}

std::string ide_lock_json(long pid, const std::vector<std::string>& folders, const std::string& token) {
    json::Writer w;
    w.begin_object().member("pid", static_cast<i64>(pid)).key("workspaceFolders").begin_array();
    for (const std::string& f : folders) w.value(f);
    w.end_array().member("ideName", "blit").member("transport", "ws").member("runningInWindows", false).member("authToken", token).end_object();
    return w.out;
}

bool ide_lock_write(const std::string& dir, u16 port, const std::string& json, std::string* why) {
    // (The folders above it made as the user's own, and this one too.)
    for (size_t at = 1; at <= dir.size(); ++at) {
        if (at < dir.size() && dir[at] != '/') continue;
        const std::string part = dir.substr(0, at);
        if (::mkdir(part.c_str(), 0700) != 0 && errno != EEXIST) return *why = "cannot make " + part + ": " + std::strerror(errno), false;
    }
    const std::string path = dir + "/" + std::to_string(port) + ".lock";
    const std::string temp = path + ".new" + std::to_string(::getpid());
    ::unlink(temp.c_str());
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return *why = "cannot write " + temp + ": " + std::strerror(errno), false;
    size_t done = 0;
    while (done < json.size()) {
        const ssize_t k = ::write(fd, json.data() + done, json.size() - done);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        done += static_cast<size_t>(k);
    }
    const bool whole = done == json.size() && ::fchmod(fd, 0600) == 0;
    ::close(fd);
    if (!whole || ::rename(temp.c_str(), path.c_str()) != 0) {
        *why = "cannot write " + path + ": " + std::strerror(errno);
        ::unlink(temp.c_str());
        return false;
    }
    return true;
}

void ide_lock_remove(const std::string& dir, u16 port) { ::unlink((dir + "/" + std::to_string(port) + ".lock").c_str()); }

// ---------------------------------------------------------------- the server

struct IdeServer::Conn {
    int fd = -1;
    u64 id = 0;
    u64 since = 0;
    bool open = false;     // a WebSocket now (the handshake done, the token right)
    bool ending = false;   // closed once what is to go has gone
    std::string in, out;
    ws::Reader reader{IdeServer::kMost};
};

bool IdeServer::start(const std::string& token, Events events, std::string* why) {
    if (token.size() < 32) return *why = "no random token could be made", false;
    stop();
    u16 bound = 0;
    fd_ = loopback_listen(0, &bound, why);  // (127.0.0.1 alone: nothing from another machine reaches it)
    if (fd_ < 0) return false;
    if (::pipe(wake_) != 0) {
        *why = std::strerror(errno);
        ::close(fd_);
        fd_ = -1;
        return false;
    }
    nonblocking(wake_[0]);
    nonblocking(wake_[1]);
    nonblocking(fd_);
    port_ = bound;
    token_ = token;
    events_ = std::move(events);
    thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
    return true;
}

void IdeServer::stop() {
    if (fd_ < 0) return;
    thread_.request_stop();
    wake();
    if (thread_.joinable()) thread_.join();
    ::close(fd_);
    fd_ = -1;
    for (int& w : wake_) {
        if (w >= 0) ::close(w);
        w = -1;
    }
    port_ = 0;
    clients_ = 0;
    std::lock_guard lock(mu_);
    outbox_.clear();
    closing_.clear();
}

void IdeServer::wake() {
    if (wake_[1] >= 0 && ::write(wake_[1], "x", 1) < 0) {}  // (full: it is awake already)
}

void IdeServer::send(u64 client, std::string text) {
    {
        std::lock_guard lock(mu_);
        outbox_.push_back({client, ws::frame(ws::kText, text)});
    }
    wake();
}

void IdeServer::close(u64 client) {
    {
        std::lock_guard lock(mu_);
        closing_.push_back(client);
    }
    wake();
}

void IdeServer::run(std::stop_token stop) {
    std::map<u64, Conn> conns;
    auto drop = [&](Conn& c) {
        ::close(c.fd);
        const bool was_open = c.open;
        const u64 id = c.id;
        conns.erase(id);
        clients_ = conns.size();
        if (was_open && events_.closed) events_.closed(id);
    };
    auto flush = [&](Conn& c) {  // false: it went
        while (!c.out.empty()) {
            const ssize_t k = send_some(c.fd, c.out.data(), c.out.size());
            if (k < 0 && errno == EINTR) continue;
            if (k < 0 && errno == EAGAIN) return true;  // (EWOULDBLOCK is the same)
            if (k <= 0) return false;
            c.out.erase(0, static_cast<size_t>(k));
        }
        return !c.ending;
    };
    // What a connection has sent: its handshake, then its frames.
    auto take = [&](Conn& c) {  // false: it is to go
        if (!c.open) {
            ws::Request r;
            size_t length = 0;
            const int got = ws::parse_request(c.in, &r, &length);
            if (got == 0) return true;
            std::string why;
            if (got < 0 || !ws::is_upgrade(r, &why)) {
                c.out += ws::refusal(400, got < 0 ? "not an HTTP request" : why);
                c.ending = true;
                return true;
            }
            // (The token, compared in constant time: a connection without
            // it, or with another, is never a WebSocket: PROTOCOL.md,
            // "Authentication".)
            const std::string given = r.header("x-claude-code-ide-authorization");
            if (given.empty() || !ws::same_secret(given, token_)) {
                c.out += ws::refusal(401, given.empty() ? "no x-claude-code-ide-authorization" : "wrong x-claude-code-ide-authorization");
                c.ending = true;
                return true;
            }
            c.out += ws::upgrade_answer(r);
            c.in.erase(0, length);
            c.open = true;
            if (events_.opened) events_.opened(c.id);
        }
        for (;;) {
            ws::Frame f;
            const int got = c.reader.next(c.in, &f);
            if (got == 0) return true;
            if (got < 0) {  // (it broke the protocol, or sent more than a message may hold: 1002 or 1009, and gone)
                c.out += ws::frame(ws::kClose, std::string("\x03\xea", 2));
                c.ending = true;
                return true;
            }
            switch (f.op) {
                case ws::kText:
                    if (events_.message) events_.message(c.id, std::move(f.payload));
                    break;
                case ws::kPing: c.out += ws::frame(ws::kPong, f.payload); break;
                case ws::kClose:
                    c.out += ws::frame(ws::kClose, f.payload.substr(0, 2));
                    c.ending = true;
                    return true;
                default: break;  // (a pong; a binary message, which MCP never sends)
            }
        }
    };
    while (!stop.stop_requested()) {
        {  // (what the app has to send, and whom it has let go)
            std::vector<std::pair<u64, std::string>> out;
            std::vector<u64> closing;
            {
                std::lock_guard lock(mu_);
                out.swap(outbox_);
                closing.swap(closing_);
            }
            for (auto& [id, bytes] : out)
                if (auto it = conns.find(id); it != conns.end() && it->second.open && !it->second.ending) it->second.out += bytes;
            for (const u64 id : closing)
                if (auto it = conns.find(id); it != conns.end()) {
                    it->second.out += ws::frame(ws::kClose, std::string("\x03\xe8", 2));
                    it->second.ending = true;
                }
        }
        std::vector<pollfd> p;
        std::vector<u64> ids;
        p.push_back({fd_, POLLIN, 0});
        p.push_back({wake_[0], POLLIN, 0});
        const u64 now = now_ns();
        int wait_ms = -1;
        for (auto& [id, c] : conns) {
            p.push_back({c.fd, static_cast<short>(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0});
            ids.push_back(id);
            if (!c.open) {
                const u64 until = c.since + kHandshakeNs;
                const int ms = until > now ? static_cast<int>((until - now) / 1'000'000 + 1) : 0;
                wait_ms = wait_ms < 0 ? ms : std::min(wait_ms, ms);
            }
        }
        if (::poll(p.data(), static_cast<nfds_t>(p.size()), wait_ms) < 0 && errno != EINTR) return;
        if (p[1].revents) {
            char sink[64];
            while (::read(wake_[0], sink, sizeof sink) > 0) {}
        }
        if (p[0].revents & POLLIN)
            for (;;) {
                const int c = ::accept(fd_, nullptr, nullptr);
                if (c < 0) break;
                nonblocking(c);
                no_sigpipe(c);
                if (conns.size() >= kMostClients) {
                    ::close(c);
                    continue;
                }
                Conn conn;
                conn.fd = c;
                conn.id = next_client++;
                conn.since = now_ns();
                conns.emplace(conn.id, std::move(conn));
                clients_ = conns.size();
            }
        for (size_t i = 0; i < ids.size(); ++i) {
            auto it = conns.find(ids[i]);
            if (it == conns.end()) continue;
            Conn& c = it->second;
            const short ev = p[i + 2].revents;
            bool keep = true;
            if (ev & POLLIN) {
                char buf[65536];
                for (;;) {
                    const ssize_t k = ::read(c.fd, buf, sizeof buf);
                    if (k < 0 && errno == EINTR) continue;
                    if (k < 0) break;
                    if (k == 0) {
                        keep = false;
                        break;
                    }
                    c.in.append(buf, static_cast<size_t>(k));
                    if (c.in.size() > kMost + 64) break;
                }
                if (keep && !c.ending) keep = take(c);
            } else if (ev & (POLLERR | POLLHUP | POLLNVAL)) {
                keep = false;
            }
            if (keep && !c.open && !c.ending && now_ns() - c.since > kHandshakeNs) keep = false;  // (it never said who it is)
            if (keep) keep = flush(c);
            if (!keep) drop(c);
        }
    }
    for (auto& [id, c] : conns) ::close(c.fd);
}

}  // namespace blit
