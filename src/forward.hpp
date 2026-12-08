#pragma once
// A TCP port on another machine reached as one on this machine, as ssh -L
// reaches one, but over blit's own connection to that machine: a socket
// listens on this machine's loopback (127.0.0.1 and ::1), and each
// connection made to it starts blit's agent there as a pump (blit-agent
// --connect HOST:PORT, pump.hpp), which connects to HOST:PORT from that
// machine; the two are joined, each way on its own (pump_join).
//
// The seam for what reaches a port beside a board on another machine
// (OpenOCD's gdb, telnet and RTT ports, J-Link's RTT telnet, probe-rs's
// DAP server, a Renode UART socket): forward_local gives the address to
// connect to here, for a port on whichever machine the project is on.
#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "common.hpp"
#include "loopback.hpp"

namespace blit {

class Forward {
public:
    // A port on `host` (an ssh host, as Remote has it), `target` as that
    // machine names it ("localhost:4444"), reached at `local` here (0: a
    // port of the system's choosing). Null, with why, when nothing can
    // listen there ("port 4444 is in use here").
    static std::shared_ptr<Forward> open(const std::string& host, const std::string& target, u16 local, std::string* err);
    ~Forward();  // no longer listening, and its connections ended
    Forward(const Forward&) = delete;
    Forward& operator=(const Forward&) = delete;

    const std::string& host() const { return host_; }
    const std::string& target() const { return target_; }
    u16 port() const { return port_; }
    std::string address() const;  // "localhost:PORT"
    int connections() const { return live_; }  // joined now
    // What went wrong with a connection since last asked ("box: Cannot
    // connect to localhost:4444: Connection refused"); `told` (set before
    // the first connection, called on a thread of the forward's) says when
    // there is something to take.
    std::vector<std::string> take_errors();
    std::function<void()> told;

private:
    Forward() = default;
    void listen_loop(std::stop_token stop);
    void serve(int sock, std::stop_token stop);
    void error(const std::string& why);

    std::string host_, target_;
    u16 port_ = 0;
    int fds_[2] = {-1, -1};  // listening: 127.0.0.1, ::1
    std::atomic<int> live_{0};
    std::mutex mu_;
    std::vector<std::string> errors_;  // (mu_)
    struct Conn {
        std::jthread thread;
        std::atomic<bool> done{false};
    };
    std::list<Conn> conns_;  // (the listener's own)
    bool refused_ = false;   // (the listener's: too many at once, said)
    std::jthread listener_;  // (last: stopped and joined first)
};

// A port on `host` listened on there (its loopback; `there`: the port, 0
// for one that machine gives), each connection made to it joined to
// `target` here ("localhost:3000"), as ssh -R joins them, over blit's own
// connection: blit's agent there run as a pump (blit-agent --accept), its
// connections carried as pump_mux's frames. Started again when the
// connection to the machine is made again, until it is let go of, or the
// port there cannot be listened on (said).
class Reverse {
public:
    static std::shared_ptr<Reverse> open(const std::string& host, u16 there, const std::string& target);
    ~Reverse();  // no longer listened on there, and its connections ended
    Reverse(const Reverse&) = delete;
    Reverse& operator=(const Reverse&) = delete;

    const std::string& host() const { return host_; }
    const std::string& target() const { return target_; }
    u16 there() const { return there_; }       // as asked for
    u16 bound() const { return bound_; }       // as the agent listens on it (0: not now)
    std::string address() const;               // "localhost:PORT on HOST"
    std::string state() const;                 // "waiting for HOST", "listening", "failed"
    std::vector<std::string> take_errors();    // as Forward's
    std::function<void()> told;                // (set before the first word: a thread of its own calls it)
    bool said = false;                         // (the main thread's: its listening said)

private:
    Reverse() = default;
    void run(std::stop_token stop);
    void error(const std::string& why);
    void set_state(const std::string& s);

    std::string host_, target_;
    u16 there_ = 0;
    std::atomic<u16> bound_{0};
    mutable std::mutex mu_;
    std::string state_;                // (mu_)
    std::vector<std::string> errors_;  // (mu_)
    std::jthread thread_;              // (last: stopped and joined first)
};

// A port listening on a machine (listening_ports: `ss -ltnpH`'s lines, or
// `lsof -nP -iTCP -sTCP:LISTEN`'s): its number, where it listens
// ("loopback", "all", or the address), and the program, where it is said.
struct ListeningPort {
    u16 port = 0;
    std::string where, program;
};
std::vector<ListeningPort> listening_ports(std::string_view text);

// A server's address printed in a terminal (a web app's, a notebook's): the
// port, and the address to open where one was printed whole ("" where only
// the port was said). Read from a line of output, its escapes taken out:
// http(s)://localhost:PORT, 127.0.0.1, 0.0.0.0, [::1] (Jupyter's with its
// ?token=), a bare 0.0.0.0:PORT or 127.0.0.1:PORT or localhost:PORT, and
// "listening on port N" (or "serving", "running", in any case). Each port once.
struct PrintedPort {
    u16 port = 0;
    std::string url;
};
std::vector<PrintedPort> ports_printed(std::string_view line);
// The URL with its host and port made those a forward listens on here
// (http://0.0.0.0:8888/lab?token=x, 8889: http://localhost:8889/lab?token=x).
std::string url_reached(const std::string& url, u16 port);

// The loopback module's way of connecting (loopback.hpp) to a port on
// `host`, the end as that machine names it ("127.0.0.1:19021"): blit's
// agent there started as a pump (blit-agent --connect), its pipes handed
// back as the link's, once it says it is connected (or why it could not:
// "127.0.0.1:19021: connection refused on box"), and reaped once the link
// closes them. What a board's RTT and semihosting tabs on another machine
// connect with (apprtt.cpp).
LoopbackDial forward_dial(const std::string& host);

// An address here ("localhost:4444") for a TCP port `target` on the machine
// `root` is on (a project's folder; ssh://host/... for another machine).
// On this machine it is the target itself, with nothing in between; on
// another, a Forward of its own, kept for as long as *keep is (the tab that
// reads it holds it). False, with why, when it cannot be had.
bool forward_local(const std::string& root, const std::string& target, std::shared_ptr<Forward>* keep, std::string* address, std::string* err);

}  // namespace blit
