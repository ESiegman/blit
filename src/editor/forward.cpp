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

#include "hops.hpp"
#include "pump.hpp"
#include "remote.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

constexpr size_t kConnsMost = 32;  // connections joined at once, at most

}  // namespace

std::shared_ptr<Forward> Forward::open(const std::string& host, const std::string& target, u16 local, std::string* err) {
    std::shared_ptr<Forward> f(new Forward());
    f->host_ = host;
    f->target_ = target;
    if (!pump_listen_both(local, f->fds_)) {  // (127.0.0.1 and ::1: "localhost" may be either)
        *err = errno == EADDRINUSE ? "port " + std::to_string(local) + " is in use here" : std::string("cannot listen here: ") + std::strerror(errno);
        return nullptr;
    }
    f->port_ = pump_port_of(f->fds_[0] >= 0 ? f->fds_[0] : f->fds_[1]);
    Forward* raw = f.get();
    f->listener_ = jthread_start([raw](std::stop_token stop) { raw->listen_loop(stop); });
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
    const std::stop_callback woken(stop, [this] { waker_.poke(); });
    while (!stop.stop_requested()) {
        // (Until one connects, one has ended, or it is to stop.)
        pollfd p[3] = {{fds_[0], POLLIN, 0}, {fds_[1], POLLIN, 0}, {waker_.fd(), POLLIN, 0}};
        const int r = ::poll(p, 3, WakePipe::most(waker_.fd(), -1));
        if (r > 0 && p[2].revents) waker_.drain();
        conns_.remove_if([](const Conn& c) { return c.done.load(); });  // (those that have ended, let go of)
        if (r <= 0) continue;
        for (const pollfd& l : {p[0], p[1]}) {
            if (!(l.revents & POLLIN)) continue;
            const int s = ::accept(l.fd, nullptr, nullptr);
            if (s < 0) continue;
            if (conns_.size() >= kConnsMost) {  // (a port there that is this one, reached through itself, would make them without end)
                ::close(s);
                if (!refused_) error(address() + ": more than " + std::to_string(kConnsMost) + " connections at once; " + target_ + " on " + hop_label(host_) + " may be this port itself");
                refused_ = true;
                continue;
            }
            refused_ = false;
            ::fcntl(s, F_SETFD, FD_CLOEXEC);
            ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL) & ~O_NONBLOCK);
            const int one = 1;
            ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            Conn& c = conns_.emplace_back();
            c.thread = jthread_start([this, s, &c](std::stop_token st) {
                serve(s, st);
                c.done = true;
                waker_.poke();
            });
        }
    }
}

// One connection: the pump started there, the two joined until either ends.
void Forward::serve(int sock, std::stop_token stop) {
    const std::string root = remote_prefix(host_) + "/";
    std::shared_ptr<Remote> c;
    std::string there;
    c = remote_for(root, &there, kRemoteWaitMs, stop);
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
    {
        WakePipe waker;
        const std::stop_callback woken(stop, [&] { waker.poke(); });
        pump_join(j, [&] { return stop.stop_requested(); }, waker.fd());
    }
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
    c->end(p.id, 0, 3000);
    --live_;
}

LoopbackDial forward_dial(const std::string& host) {
    return [host](const LoopbackEnd& end, std::string* why, std::stop_token stop) -> LoopbackConn {
        const std::string root = remote_prefix(host) + "/";
        std::string there;
        std::shared_ptr<Remote> c;
        c = remote_for(root, &there, 1000, stop);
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
        for (const u64 until = now_ns() + 12'000'000'000ull; said.find('\n') == std::string::npos && now_ns() < until && !stop.stop_requested();) {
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
            thread_start([c, p, now] {
                if (now) {
                    ::close(p.in);
                    ::close(p.out);
                }
                char sink[512];
                while (::read(p.err, sink, sizeof sink) > 0) {}
                ::close(p.err);
                now ? c->end(p.id, 0, 3000) : c->wait(p.id);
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
            *why = w + " on " + hop_label(host);
            c->kill(p.id, SIGTERM);
            reap(true);
            return {};
        }
        reap(false);
        return {p.out, p.in};
    };
}

// ---------------------------------------------------------------- a port there reaching one here

std::shared_ptr<Reverse> Reverse::open(const std::string& host, u16 there, const std::string& target, std::function<void()> told) {
    std::shared_ptr<Reverse> r(new Reverse());
    r->host_ = host, r->there_ = there, r->target_ = target, r->told_ = std::move(told);
    Reverse* raw = r.get();
    r->thread_ = jthread_start([raw](std::stop_token stop) { raw->run(stop); });
    return r;
}

Reverse::~Reverse() {
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
}

std::string Reverse::address() const {
    const u16 b = bound_;
    return "localhost:" + std::to_string(b ? b : there_) + " on " + hop_label(host_);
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
    if (told_) told_();
}

void Reverse::set_state(const std::string& s) {
    {
        std::lock_guard lock(mu_);
        if (state_ == s) return;
        state_ = s;
    }
    if (told_) told_();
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
            c->end(p.id, 0, 3000);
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
        std::thread drain = thread_start([fd = p.err] {  // (what else it says: nothing it is asked for)
            char sink[512];
            while (::read(fd, sink, sizeof sink) > 0) {}
        });
        WakePipe waker;
        const std::stop_callback woken(stop, [&] { waker.poke(); });
        pump_mux(p.out, p.in, {}, [self = weak_from_this(), target = target_](u32) {  // (on a thread that may outlive this)
            std::string why;
            const int fd = pump_dial(target, &why);
            if (fd < 0)
                if (const std::shared_ptr<Reverse> r = self.lock()) r->error(r->address() + ": " + why + " here");
            return fd;
        }, [&] { return stop.stop_requested(); }, waker.fd());
        if (stop.stop_requested()) c->kill(p.id, SIGHUP);
        ::close(p.in);
        ::close(p.out);
        p.in = p.out = -1;
        c->end(p.id, 0, 3000);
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



}  // namespace blit
