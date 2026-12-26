// The loopback link (loopback.hpp): one the other end closes as soon as it
// opens tried again less and less often, one that lasts tried again soon,
// and one stopped while its connection is being made; and how a socket is
// made and given up on (sockets.hpp). And a port listened on
// for "localhost" (pump.hpp): 127.0.0.1 and ::1 together, or not at all.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "loopback.hpp"
#include "pump.hpp"
#include "sockets.hpp"

using namespace blit;
using Clock = std::chrono::steady_clock;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static int ms_since(Clock::time_point t) { return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count()); }

int main() {
    // ---- a peer that takes each connection and closes it
    {
        std::string why;
        u16 port = 0;
        const int fd = loopback_listen(0, &port, &why);
        std::atomic<int> taken = 0;
        std::jthread peer([&](std::stop_token stop) {
            while (!stop.stop_requested()) {
                pollfd p{fd, POLLIN, 0};
                if (::poll(&p, 1, 20) <= 0) continue;
                if (const int c = ::accept(fd, nullptr, nullptr); c >= 0) ::close(c), ++taken;
            }
        });
        Loopback::Options o;
        o.end.port = port;
        o.retry_ms = 100;
        Loopback link(o, {});
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        // (At 0, 100, 300, 700 ms and 1.5 s; a busy machine's may be fewer.)
        const int n = taken;
        check("closed as soon as it opens: tried again after a wait, each time a longer one", n >= 2 && n <= 5 ? "a few times" : std::to_string(n) + " times", "a few times");
        const auto asked = Clock::now();
        link.retry_now();
        while (taken == n && ms_since(asked) < 5000) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check("asked for now: not waited for", taken > n ? "tried" : "not", "tried");
        peer.request_stop();
        peer.join();
        ::close(fd);
    }

    // ---- a socket as blit's are: not handed to the programs it starts, never waited in, small writes gone at once
    {
        std::string why;
        u16 port = 0;
        const int listener = loopback_listen(0, &port, &why);
        const auto kind = [](int fd) {
            int quick = 0;
            socklen_t len = sizeof quick;
            ::getsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &quick, &len);
            return std::string(::fcntl(fd, F_GETFD) & FD_CLOEXEC ? "own" : "handed on") + (::fcntl(fd, F_GETFL) & O_NONBLOCK ? ", no waiting" : ", waits") + (quick ? ", quick" : "");
        };
        LoopbackEnd end;
        end.port = port;
        const LoopbackConn c = loopback_dial_tcp(end, &why);
        pollfd p{listener, POLLIN, 0};
        ::poll(&p, 1, 2000);
        const int taken = net_accept(listener);
        check("a port listened on", kind(listener), "own, no waiting");
        check("a connection made", kind(c.in), "own, no waiting, quick");
        check("one taken", kind(taken), "own, no waiting, quick");
        u16 other = 0;
        check("a port that is taken", loopback_listen(port, &other, &why) < 0 ? why : "had", "port " + std::to_string(port) + " is in use");
        for (const int fd : {listener, c.in, taken}) ::close(fd);
        check("nobody listens", loopback_dial_tcp(end, &why).in < 0 ? why : "connected", "connection refused");
    }

    // ---- a connection that is not answered: given up in time, or as soon as it is not wanted
    {
        // (A listener whose queue is full answers no more.)
        const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t len = sizeof a;
        ::bind(listener, reinterpret_cast<const sockaddr*>(&a), sizeof a);
        ::listen(listener, 0);
        ::getsockname(listener, reinterpret_cast<sockaddr*>(&a), &len);
        const int port = ntohs(a.sin_port);
        std::vector<int> queued;
        NetFail fail;
        for (int i = 0; i < 300; ++i) {
            const int fd = net_connect("127.0.0.1", port, 100, net_wait({}), &fail);
            if (fd < 0) break;
            queued.push_back(fd);
        }
        if (fail.err == ETIMEDOUT) {  // (a system that refuses them instead has nothing to wait for)
            const auto from = Clock::now();
            check("no answer", net_connect("127.0.0.1", port, 300, net_wait({}), &fail) < 0 && fail.err == ETIMEDOUT ? "timed out" : "not", "timed out");
            check("in the time it was given", ms_since(from) >= 250 && ms_since(from) < 3000 ? "yes" : std::to_string(ms_since(from)) + " ms", "yes");
            const auto again = Clock::now();
            check("not wanted any more", net_connect("127.0.0.1", port, 60'000, net_wait([&] { return ms_since(again) > 50; }), &fail) < 0 && fail.called_off ? "called off" : "not", "called off");
            check("which is soon heard", ms_since(again) < 5000 ? "soon" : "late", "soon");
        }
        for (const int fd : queued) ::close(fd);
        ::close(listener);
        check("a name with no address", net_connect("no such host", 1, 100, net_wait({}), &fail) < 0 && !fail.lookup.empty() ? "said" : "not", "said");
    }

    // ---- stopped while its connection is being made
    {
        std::atomic<bool> dialing = false;
        Loopback::Options o;
        o.dial = [&](const LoopbackEnd&, std::string*, std::stop_token stop) -> LoopbackConn {
            dialing = true;
            for (int i = 0; i < 500 && !stop.stop_requested(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            return {};
        };
        auto link = std::make_unique<Loopback>(o, Loopback::Events{});
        while (!dialing) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const auto t = Clock::now();
        link.reset();
        check("closed during a dial: not waited out", ms_since(t) < 5000 ? "soon" : std::to_string(ms_since(t)) + " ms", "soon");
    }

    // ---- 127.0.0.1 and ::1 at one port
    {
        int both[2] = {-1, -1};
        check("any port: had", pump_listen_both(0, both) ? "yes" : "no", "yes");
        if (both[0] >= 0 && both[1] >= 0) {
            const u16 port = pump_port_of(both[0]);
            check("the same number on both", std::to_string(pump_port_of(both[1])), std::to_string(port));
            for (const int other : {0, 1}) {  // (one of the two let go: the other is still another program's)
                ::close(both[other]);
                int again[2] = {-1, -1};
                errno = 0;
                const bool had = pump_listen_both(port, again);
                check(other ? "127.0.0.1 alone taken: in use" : "::1 alone taken: in use", had ? "had" : errno == EADDRINUSE ? "in use" : "another error", "in use");
                check("and nothing kept", again[0] < 0 && again[1] < 0 ? "none" : "kept", "none");
                both[other] = pump_listen(other == 1, port);
            }
        }
        for (const int fd : both)
            if (fd >= 0) ::close(fd);
    }
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
