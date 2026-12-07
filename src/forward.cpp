#include "forward.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "pump.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr size_t kConnsMost = 32;  // connections joined at once, at most

int listen_on(bool v6, u16 port) { return pump_listen(v6, port); }
u16 port_of(int fd) { return pump_port_of(fd); }

}  // namespace

std::shared_ptr<Forward> Forward::open(const std::string& host, const std::string& target, u16 local, std::string* err) {
    std::shared_ptr<Forward> f(new Forward());
    f->host_ = host;
    f->target_ = target;
    f->fds_[0] = listen_on(false, local);
    if (f->fds_[0] < 0) {
        *err = errno == EADDRINUSE ? "port " + std::to_string(local) + " is in use here" : std::string("cannot listen here: ") + std::strerror(errno);
        return nullptr;
    }
    f->port_ = port_of(f->fds_[0]);
    f->fds_[1] = listen_on(true, f->port_);  // (and on ::1 the same port, where there is one: "localhost" may be either)
    Forward* raw = f.get();
    f->listener_ = std::jthread([raw](std::stop_token stop) { raw->listen_loop(stop); });
    return f;
}

Forward::~Forward() {
    listener_.request_stop();
    if (listener_.joinable()) listener_.join();
    conns_.clear();  // (each asked to stop, and joined: its pump there ended)
    for (const int fd : fds_)
        if (fd >= 0) ::close(fd);
}

std::string Forward::address() const { return "localhost:" + std::to_string(port_); }

std::vector<std::string> Forward::take_errors() {
    std::lock_guard lock(mu_);
    return std::exchange(errors_, {});
}

void Forward::error(const std::string& why) {
    {
        std::lock_guard lock(mu_);
        errors_.push_back(why);
    }
    if (told) told();
}

void Forward::listen_loop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        pollfd p[2] = {{fds_[0], POLLIN, 0}, {fds_[1], POLLIN, 0}};
        const int r = ::poll(p, 2, 200);
        conns_.remove_if([](const Conn& c) { return c.done.load(); });  // (those that have ended, let go of)
        if (r <= 0) continue;
        for (const pollfd& l : p) {
            if (!(l.revents & POLLIN)) continue;
            const int s = ::accept(l.fd, nullptr, nullptr);
            if (s < 0) continue;
            if (conns_.size() >= kConnsMost) {  // (a port there that is this one, reached through itself, would make them without end)
                ::close(s);
                if (!refused_) error(address() + ": more than " + std::to_string(kConnsMost) + " connections at once; " + target_ + " on " + host_ + " may be this port itself");
                refused_ = true;
                continue;
            }
            refused_ = false;
            ::fcntl(s, F_SETFD, FD_CLOEXEC);
            ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL) & ~O_NONBLOCK);
            const int one = 1;
            ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            Conn& c = conns_.emplace_back();
            c.thread = std::jthread([this, s, &c](std::stop_token st) {
                serve(s, st);
                c.done = true;
            });
        }
    }
}

// One connection: the pump started there, the two joined until either ends.
void Forward::serve(int sock, std::stop_token stop) {
    const std::string root = remote_prefix(host_) + "/";
    std::shared_ptr<Remote> c;
    std::string there;
    for (int waited = 0; !c && waited < kRemoteWaitMs && !stop.stop_requested(); waited += 250) c = remote_for(root, &there, 250);
    if (!c) {
        if (!stop.stop_requested()) error(host_ + ": " + remote_error(root));
        ::close(sock);
        return;
    }
    if (c->agent_level() < 6) {  // (blit brings its own agent: an older one is met only when the agents kept were built from older sources)
        error("blit's agent on " + host_ + " is too old to reach a port there");
        ::close(sock);
        return;
    }
    RemoteProc p;
    std::string err;
    if (!c->spawn({c->agent_path(), "--connect", target_}, {}, {}, &p, &err)) {
        error("Cannot start blit's agent on " + host_ + ": " + err);
        ::close(sock);
        return;
    }
    ++live_;
    PumpJoin j{sock, sock, p.out, p.in};
    pump_join(j, [&] { return stop.stop_requested(); });
    if (stop.stop_requested()) c->kill(p.id, SIGHUP);
    // Why it ended, if it said (it could not connect there).
    std::string said;
    char buf[4096];
    for (int i = 0; i < 25; ++i) {
        pollfd e{p.err, POLLIN, 0};
        if (::poll(&e, 1, stop.stop_requested() ? 0 : 20) <= 0) break;
        const ssize_t k = ::read(p.err, buf, sizeof buf);
        if (k <= 0) break;
        said.append(buf, static_cast<size_t>(k));
    }
    if (said.starts_with("connected\n")) said.erase(0, 10);  // (it was: what follows, if anything, is why it ended)
    while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
    if (!said.empty()) error(host_ + ": " + said.substr(said.rfind('\n') + 1));
    ::close(sock);
    if (j.b_out >= 0) ::close(j.b_out);
    ::close(p.out);
    if (p.err >= 0) ::close(p.err);
    if (c->wait(p.id, 3000) == -2) {
        c->kill(p.id, SIGKILL);
        c->wait(p.id, 3000);
    }
    --live_;
}

LoopbackDial forward_dial(const std::string& host) {
    return [host](const LoopbackEnd& end, std::string* why) -> LoopbackConn {
        const std::string root = remote_prefix(host) + "/";
        std::string there;
        const std::shared_ptr<Remote> c = remote_for(root, &there, 1000);
        if (!c) {
            *why = remote_error(root);
            return {};
        }
        if (c->agent_level() < 6) {  // (blit brings its own agent: an older one is met only when the agents kept were built from older sources)
            *why = "blit's agent on " + host + " is too old to reach a port there";
            return {};
        }
        RemoteProc p;
        std::string err;
        if (!c->spawn({c->agent_path(), "--connect", end.text()}, {}, {}, &p, &err)) {
            *why = "cannot start blit's agent on " + host + ": " + err;
            return {};
        }
        // Its first line: "connected", or why not (it then ends).
        std::string said;
        char buf[512];
        for (const u64 until = now_ns() + 12'000'000'000ull; said.find('\n') == std::string::npos && now_ns() < until;) {
            pollfd e{p.err, POLLIN, 0};
            if (::poll(&e, 1, 100) <= 0) continue;
            const ssize_t k = ::read(p.err, buf, sizeof buf);
            if (k <= 0) break;
            said.append(buf, static_cast<size_t>(k));
        }
        const std::string first = said.substr(0, said.find('\n'));
        // (Reaped on a thread of its own once it ends: when the link closes
        // its pipes, or now, when it could not connect.)
        auto reap = [c, p](bool now) {
            std::thread([c, p, now] {
                if (now) {
                    ::close(p.in);
                    ::close(p.out);
                }
                char sink[512];
                while (::read(p.err, sink, sizeof sink) > 0) {}
                ::close(p.err);
                if (c->wait(p.id, now ? 3000 : -1) == -2) {
                    c->kill(p.id, SIGKILL);
                    c->wait(p.id, 3000);
                }
            }).detach();
        };
        if (first != "connected") {
            // (In a link's words here, loopback.cpp's: "connection refused on box".)
            std::string w = first;
            if (const std::string pre = "Cannot connect to " + end.text() + ": "; w.starts_with(pre)) w.erase(0, pre.size());
            std::string low;
            for (const char ch : w) low += static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
            if (first.empty()) w = "no answer";
            else if (low == "connection refused") w = "connection refused";
            else if (low == "connection timed out" || low == "operation timed out") w = "no answer";
            else if (low == "no route to host" || low == "network is unreachable") w = "unreachable";
            *why = w + " on " + host;
            c->kill(p.id, SIGTERM);
            reap(true);
            return {};
        }
        reap(false);
        return {p.out, p.in};
    };
}

// ---------------------------------------------------------------- a port there reaching one here

std::shared_ptr<Reverse> Reverse::open(const std::string& host, u16 there, const std::string& target) {
    std::shared_ptr<Reverse> r(new Reverse());
    r->host_ = host, r->there_ = there, r->target_ = target;
    Reverse* raw = r.get();
    r->thread_ = std::jthread([raw](std::stop_token stop) { raw->run(stop); });
    return r;
}

Reverse::~Reverse() {
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
}

std::string Reverse::address() const {
    const u16 b = bound_;
    return "localhost:" + std::to_string(b ? b : there_) + " on " + host_;
}

std::string Reverse::state() const {
    std::lock_guard lock(mu_);
    return state_;
}

std::vector<std::string> Reverse::take_errors() {
    std::lock_guard lock(mu_);
    return std::exchange(errors_, {});
}

void Reverse::error(const std::string& why) {
    {
        std::lock_guard lock(mu_);
        errors_.push_back(why);
    }
    if (told) told();
}

void Reverse::set_state(const std::string& s) {
    {
        std::lock_guard lock(mu_);
        if (state_ == s) return;
        state_ = s;
    }
    if (told) told();
}

// The agent there listening (blit-agent --accept), its connections joined
// to the target here; made again when the connection to the machine is,
// until stopped, or until the port there cannot be listened on.
void Reverse::run(std::stop_token stop) {
    const std::string root = remote_prefix(host_) + "/";
    while (!stop.stop_requested()) {
        std::shared_ptr<Remote> c;
        std::string there;
        set_state("waiting for " + host_);
        while (!c && !stop.stop_requested()) c = remote_for(root, &there, 250);
        if (!c) return;
        if (c->agent_level() < 9) {  // (blit brings its own agent: an older one is met only when the agents kept were built from older sources)
            set_state("failed");
            return error("blit's agent on " + host_ + " is too old to listen on a port there");
        }
        RemoteProc p;
        std::string err;
        if (!c->spawn({c->agent_path(), "--accept", std::to_string(there_)}, {}, {}, &p, &err)) {
            for (int i = 0; i < 20 && !stop.stop_requested(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));  // (the connection went meanwhile: tried again once it is back)
            continue;
        }
        // Its first line: "listening PORT", or why not (it then ends).
        std::string line;
        char buf[512];
        for (const u64 until = now_ns() + 12'000'000'000ull; line.find('\n') == std::string::npos && now_ns() < until && !stop.stop_requested();) {
            pollfd e{p.err, POLLIN, 0};
            if (::poll(&e, 1, 100) <= 0) continue;
            const ssize_t k = ::read(p.err, buf, sizeof buf);
            if (k <= 0) break;
            line.append(buf, static_cast<size_t>(k));
        }
        const std::string first = line.substr(0, line.find('\n'));
        auto reap = [&] {
            ::close(p.in);
            ::close(p.out);
            if (p.err >= 0) ::close(p.err);
            if (c->wait(p.id, 3000) == -2) {
                c->kill(p.id, SIGKILL);
                c->wait(p.id, 3000);
            }
        };
        if (!first.starts_with("listening ")) {
            c->kill(p.id, SIGTERM);
            reap();
            if (stop.stop_requested()) return;
            set_state("failed");
            return error(host_ + ": " + (first.empty() ? std::string("blit's agent did not say it was listening") : first));
        }
        bound_ = static_cast<u16>(std::atoi(first.c_str() + 10));
        set_state("listening");
        std::thread drain([fd = p.err] {  // (what else it says: nothing it is asked for)
            char sink[512];
            while (::read(fd, sink, sizeof sink) > 0) {}
        });
        pump_mux(p.out, p.in, {}, [this](u32) {
            std::string why;
            const int fd = pump_dial(target_, &why);
            if (fd < 0) error(address() + ": " + why + " here");
            return fd;
        }, [&] { return stop.stop_requested(); });
        if (stop.stop_requested()) c->kill(p.id, SIGHUP);
        ::close(p.in);
        ::close(p.out);
        p.in = p.out = -1;
        if (c->wait(p.id, 3000) == -2) {
            c->kill(p.id, SIGKILL);
            c->wait(p.id, 3000);
        }
        drain.join();
        ::close(p.err);
        bound_ = 0;
    }
}

bool forward_local(const std::string& root, const std::string& target, std::shared_ptr<Forward>* keep, std::string* address, std::string* err) {
    std::string host, there;
    if (!split_remote(root, &host, &there)) {
        keep->reset();
        *address = target;
        return true;
    }
    std::shared_ptr<Forward> f = Forward::open(host, target, 0, err);
    if (!f) return false;
    *address = f->address();
    *keep = std::move(f);
    return true;
}


namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The port at `at` (digits, 1 to 65535; 0: none there).
u16 port_at(std::string_view s, size_t at, size_t* end) {
    size_t e = at;
    while (e < s.size() && e - at < 6 && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
    if (e == at || e - at > 5 || (e < s.size() && word_char(s[e]))) return 0;
    const long n = std::strtol(std::string(s.substr(at, e - at)).c_str(), nullptr, 10);
    if (end) *end = e;
    return n > 0 && n < 65536 ? static_cast<u16>(n) : 0;
}

}  // namespace

std::vector<PrintedPort> ports_printed(std::string_view line) {
    std::vector<PrintedPort> out;
    auto add = [&](u16 port, std::string url) {
        if (!port) return;
        for (PrintedPort& p : out)
            if (p.port == port) {
                if (p.url.empty()) p.url = std::move(url);
                return;
            }
        out.push_back({port, std::move(url)});
    };
    static constexpr std::string_view kHosts[] = {"localhost:", "127.0.0.1:", "0.0.0.0:", "[::1]:", "[::]:"};
    // Whole addresses, and bare host:port, in the order the line has them.
    struct Hit {
        size_t at;
        std::string_view host;
    };
    std::vector<Hit> hits;
    for (const std::string_view h : kHosts)
        for (size_t at = line.find(h); at != std::string_view::npos; at = line.find(h, at + 1)) hits.push_back({at, h});
    std::ranges::sort(hits, {}, &Hit::at);
    for (const auto& [at, h] : hits) {
        if (at > 0 && (word_char(line[at - 1]) || line[at - 1] == '.')) continue;  // (not my.localhost:, 10.0.0.0:)
        size_t end = 0;
        const u16 port = port_at(line, at + h.size(), &end);
        if (!port) continue;
        std::string url;
        for (const std::string_view scheme : {std::string_view("http://"), std::string_view("https://")})
            if (at >= scheme.size() && line.substr(at - scheme.size(), scheme.size()) == scheme) {
                size_t stop = end;
                while (stop < line.size() && !std::isspace(static_cast<unsigned char>(line[stop])) && line[stop] != '"' && line[stop] != '\'' && line[stop] != '>' && line[stop] != ')') ++stop;
                url = std::string(line.substr(at - scheme.size(), stop - (at - scheme.size())));
                while (!url.empty() && (url.back() == '.' || url.back() == ',')) url.pop_back();
            }
        add(port, std::move(url));
    }
    // "listening on port 8000", "Serving on port 5000", "running on port: 3000".
    std::string low(line);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const std::string_view w : {std::string_view("listening"), std::string_view("serving"), std::string_view("running"), std::string_view("started"), std::string_view("listens")})
        for (size_t at = low.find(w); at != std::string::npos; at = low.find(w, at + 1)) {
            const size_t p = low.find("port", at + w.size());
            if (p == std::string::npos || p - at > 24) continue;
            size_t n = p + 4;
            while (n < low.size() && (low[n] == ' ' || low[n] == ':' || low[n] == '=' || low[n] == '#')) ++n;
            add(port_at(low, n, nullptr), {});
        }
    return out;
}

std::string url_reached(const std::string& url, u16 port) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return "http://localhost:" + std::to_string(port) + "/";
    const size_t host = scheme + 3;
    size_t colon = url[host] == '[' ? url.find("]:", host) : url.find(':', host);
    if (colon == std::string::npos) return url;
    if (url[host] == '[') ++colon;
    size_t end = colon + 1;
    while (end < url.size() && std::isdigit(static_cast<unsigned char>(url[end]))) ++end;
    return url.substr(0, host) + "localhost:" + std::to_string(port) + url.substr(end);
}

}  // namespace blit
