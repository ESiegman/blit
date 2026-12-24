#pragma once
// A connection to any host (TCP, TLS over it, UDP), for the scripts
// (blit.tcp, luaapi_async.cpp) and the requests written as text
// (appnetpad.cpp): made, read and written on a thread of its own, which
// says when there is something new. Nothing here waits: what has come is
// taken when it is wanted (take), and the reading stops while much of it
// has not been. Letting go of one never waits either, not even for a name
// being looked up: its thread ends by itself.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class TcpClient {
public:
    // kTls: the server's certificate checked, by libcurl (tlsline.hpp).
    enum Kind : u8 { kTcp, kTls, kUdp };
    // Connects within timeout_ms. notify: something is new (on its thread).
    TcpClient(std::string host, int port, int timeout_ms, std::function<void()> notify, Kind kind = kTcp);
    ~TcpClient();
    TcpClient(const TcpClient&) = delete;
    TcpClient& operator=(const TcpClient&) = delete;

    enum State : u8 { kConnecting, kOpen, kClosed };
    struct Look {
        State state = kConnecting;
        std::string why;   // kClosed: "closed" (by the other end, in good order), or what went wrong
        std::string data;  // what has come since the last look
        std::vector<std::string> datagrams;  // (kUdp's, instead: each as it came)
        size_t unsent = 0; // bytes given to send() that have not gone yet
    };
    // How it stands, and what has come (which is then the caller's).
    Look take();
    // To be sent, in the order given (kUdp: a datagram).
    void send(std::string_view bytes);
    // Something new since this last said so.
    bool news();

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
    static void run(const std::shared_ptr<Shared>& s);
};

}  // namespace blit
