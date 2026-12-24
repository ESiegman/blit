// A TCP connection for the scripts (tcpclient.hpp) to a server of the
// test's own on this machine: bytes both ways, a large answer taken in
// pieces, the other end closing, a port nobody listens on, and one let go
// of while it is open; and datagrams both ways (UDP).
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>

#include "tcpclient.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Until `done` says so, 10 s at most; what comes meanwhile put after `in`.
template <class F>
static TcpClient::Look until(TcpClient& c, std::string* in, F done) {
    TcpClient::Look l;
    for (int i = 0; i < 10'000; ++i) {
        l = c.take();
        *in += l.data;
        if (done(l)) break;
        ::usleep(1000);
    }
    return l;
}

int main() {
    const int server = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof a;
    if (::bind(server, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(server, 4) != 0 || ::getsockname(server, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
        std::puts("tcpclient: no port on this machine to listen on");
        return 1;
    }
    const int port = ntohs(a.sin_port);
    std::atomic<int> told{0};
    const auto notify = [&told] { ++told; };
    std::string in;
    {
        TcpClient c("127.0.0.1", port, 5000, notify);
        const int there = ::accept(server, nullptr, nullptr);
        const auto open = until(c, &in, [](const auto& l) { return l.state != TcpClient::kConnecting; });
        check("open", std::to_string(open.state) + open.why, "1");
        check("it said so", told > 0 && c.news() ? "yes" : "no", "yes");
        c.send("one ");
        c.send("two");
        char buf[64] = {};
        size_t got = 0;
        while (got < 7) {
            const ssize_t n = ::recv(there, buf + got, sizeof buf - got, 0);
            if (n <= 0) break;
            got += static_cast<size_t>(n);
        }
        check("sent, in order", std::string(buf, got), "one two");
        check("all of it gone", std::to_string(until(c, &in, [](const auto& l) { return l.unsent == 0; }).unsent), "0");
        // 8 MB, more than it reads ahead: each byte arrives, in order.
        std::string big(8u << 20, 'x');
        for (size_t i = 0; i < big.size(); i += 4096) big[i] = static_cast<char>('a' + i / 4096 % 26);
        std::thread writer([&] {
            for (size_t at = 0; at < big.size();) {
                const ssize_t n = ::send(there, big.data() + at, big.size() - at, 0);
                if (n <= 0) break;
                at += static_cast<size_t>(n);
            }
            ::close(there);
        });
        in.clear();
        ::usleep(50'000);  // (nobody reads for a while: it does not take all of it in)
        const size_t first = c.take().data.size();
        check("it reads only so far ahead", first > 0 && first <= (1u << 20) + 65536 ? "yes" : std::to_string(first), "yes");
        in = big.substr(0, first);
        const auto end = until(c, &in, [](const auto& l) { return l.state == TcpClient::kClosed && l.data.empty(); });
        writer.join();
        check("closed by the other end", end.why, "closed");
        check("all that was sent", in == big ? "all" : std::to_string(in.size()) + " bytes", "all");
    }
    {
        TcpClient c("127.0.0.1", port, 5000, notify);
        const int there = ::accept(server, nullptr, nullptr);
        (void)until(c, &in, [](const auto& l) { return l.state != TcpClient::kConnecting; });
        {
            const TcpClient gone("127.0.0.1", port, 5000, notify);  // (let go of at once)
        }
        pollfd p{there, POLLIN, 0};
        check("still open", ::poll(&p, 1, 20) == 0 ? "yes" : "no", "yes");
        ::close(there);
    }
    {
        const int udp = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in u{}, from{};
        u.sin_family = AF_INET;
        u.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t ulen = sizeof u, flen = sizeof from;
        check("a UDP port", ::bind(udp, reinterpret_cast<sockaddr*>(&u), sizeof u) == 0 && ::getsockname(udp, reinterpret_cast<sockaddr*>(&u), &ulen) == 0 ? "yes" : "no", "yes");
        TcpClient c("127.0.0.1", ntohs(u.sin_port), 5000, notify, TcpClient::kUdp);
        c.send("one"), c.send("two");
        char buf[64];
        std::string got;
        for (int i = 0; i < 2; ++i)
            if (const ssize_t n = ::recvfrom(udp, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &flen); n > 0) got += std::string(buf, static_cast<size_t>(n)) + "|";
        check("a datagram each", got, "one|two|");
        for (const std::string_view back : {"a", "", "bc"}) (void)::sendto(udp, back.data(), back.size(), 0, reinterpret_cast<sockaddr*>(&from), flen);
        got.clear();
        size_t came = 0;
        for (int i = 0; i < 10'000 && came < 3; ++i, ::usleep(1000))
            for (const std::string& g : c.take().datagrams) got += g + "|", ++came;
        check("each as it came, an empty one too", got, "a||bc|");
        ::close(udp);
        c.send("x");
        check("nobody there", until(c, &in, [](const auto& l) { return l.state == TcpClient::kClosed; }).why, "Connection refused");
    }
    int left = -1;
    {
        TcpClient c("127.0.0.1", port, 5000, notify);
        // (The one let go of above may have come first: the last one that connects is this.)
        for (pollfd p{server, POLLIN, 0}; ::poll(&p, 1, left < 0 ? 5000 : 100) == 1;) {
            if (left >= 0) ::close(left);
            left = ::accept(server, nullptr, nullptr);
        }
        (void)until(c, &in, [](const auto& l) { return l.state != TcpClient::kConnecting; });
    }
    char byte;
    check("let go of: closed", ::recv(left, &byte, 1, 0) == 0 ? "yes" : "no", "yes");
    ::close(left);
    ::close(server);
    {
        TcpClient c("127.0.0.1", port, 5000, notify);
        const auto l = until(c, &in, [](const auto& x) { return x.state == TcpClient::kClosed; });
        check("nobody listens", l.state == TcpClient::kClosed && !l.why.empty() && l.why != "closed" ? "said" : l.why, "said");
        c.send("into nothing");
        check("nothing kept to send", std::to_string(c.take().unsent), "0");
    }
    if (failed) return 1;
    std::puts("tcpclient: ok");
    return 0;
}
