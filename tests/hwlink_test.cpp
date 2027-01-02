// The devices scripts hold open (src/editor/hwlink.cpp), with a pseudo-
// terminal for a board's port, a socket here for an instrument and a shell
// for a meter's program: nothing opened or written while hardware is not
// armed, what is queued when it is disarmed not sent, let go of and opened
// again. And a PPK2's samples read as they come (src/editor/ppk2.cpp).
#include <arpa/inet.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <termios.h>
#include <thread>
#include <unistd.h>

#include "hwlink.hpp"
#include "missing.hpp"
#include "ppk2.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got, bool want = true) { check(what, std::string(got ? "true" : "false"), std::string(want ? "true" : "false")); }

static bool until(const std::function<bool()>& f, int ms = 10'000) {
    for (const u64 end = now_ns() + static_cast<u64>(ms) * 1'000'000ull; now_ns() < end;) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return f();
}

// What has come to a descriptor (waited for `ms`, none: "").
static std::string heard(int fd, int ms) {
    std::string s;
    pollfd p{fd, POLLIN, 0};
    while (::poll(&p, 1, ms) > 0) {
        char b[4096];
        const ssize_t n = ::read(fd, b, sizeof b);
        if (n <= 0) break;
        s.append(b, static_cast<size_t>(n));
        ms = 50;
    }
    return s;
}

static constexpr u64 kHour = 3'600'000'000'000ull;

int main() {
    const auto gate = std::make_shared<HwGate>();
    check("not armed at first", gate->open(), false);
    gate->arm(now_ns() - 1);
    check("its time run out: shut", gate->open(), false);

    // A board's port.
    const int board = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (board < 0 || ::grantpt(board) || ::unlockpt(board)) return std::printf("no pseudo-terminal here\n"), 77;
    const std::string tty = ::ptsname(board);
    const int keep = ::open(tty.c_str(), O_RDWR | O_NOCTTY);  // (so that the far end stays while no link has it)
    termios raw{};
    ::tcgetattr(keep, &raw);
    ::cfmakeraw(&raw);
    ::tcsetattr(keep, TCSANOW, &raw);
    HwLinkSpec s;
    s.name = "board";
    s.port.path = tty;
    s.gate = gate;
    s.timeout_ms = 1000;
    {
        HwLink l(s);
        l.send("before");
        l.open();
        check("not armed: not opened", until([&] { return l.closed(); }));
        check("and why", l.take().why, "hardware is not armed for scripts");
        check("nothing written", heard(board, 100), "");
    }
    gate->arm(now_ns() + kHour);
    HwLink l(s);
    std::string data, refused;
    HwLink::State state = HwLink::kOpening;
    size_t unsent = 0;
    const auto look = [&] {
        HwLink::Look k = l.take();
        data += k.data, state = k.state, unsent = k.unsent;
        if (!k.refused.empty()) refused = k.refused;
    };
    l.open();
    check("armed: opened", until([&] { look(); return state == HwLink::kOpen; }));
    l.send("ping\n");
    check("written", heard(board, 5000), "ping\n");
    if (::write(board, "pong\r\n", 6) != 6) return 1;
    check("and read", until([&] { look(); return data == "pong\r\n"; }));
    // Disarmed while it is open: what is asked for then is not sent.
    gate->disarm();
    l.send("reboot\n");
    check("disarmed: refused", until([&] { look(); return !refused.empty(); }));
    check("said why", refused, "hardware is not armed for scripts");
    check("nothing written after it was disarmed", heard(board, 100), "");
    check("nor left to be", unsent == 0);
    if (::write(board, "still\n", 6) != 6) return 1;
    check("(what the board says is still read)", until([&] { look(); return data.ends_with("still\n"); }));
    // Disarmed with a long write on its way: what had not gone does not go.
    gate->arm(now_ns() + kHour);
    refused.clear();
    l.send(std::string(1u << 20, 'x'));
    check("a long write under way", until([&] { look(); return unsent < (1u << 20); }));
    gate->disarm();
    size_t came = heard(board, 1000).size();
    check("the rest given up", until([&] { look(); return !refused.empty() && unsent == 0; }));
    came += heard(board, 200).size();
    check("not all of it came", came < (1u << 20));
    // Let go of for a flash; opened again, or not, as hardware is armed then.
    gate->arm(now_ns() + kHour);
    std::atomic<bool> gone{false};
    l.let_go([&] { gone = true; });
    check("let go of", until([&] { return gone.load(); }));
    check("nobody has it", l.held(), false);
    l.send("after\n");
    check("what is queued meanwhile waits", heard(board, 100), "");
    l.open();
    check("and goes once it is back", heard(board, 5000), "after\n");
    gone = false;
    l.let_go([&] { gone = true; });
    until([&] { return gone.load(); });
    gate->disarm();
    l.open();
    check("not opened again once disarmed", until([&] { return l.closed(); }));
    gate->arm(now_ns() + kHour);
    {
        s.port.path = "/dev/blit-no-such-port";
        s.name = "nothing";
        s.timeout_ms = 100;
        HwLink none(s);
        none.open();
        check("a port that is not there: closed, and why", until([&] { return none.closed(); }) && !none.take().why.empty());
    }

    // An instrument on a socket.
    const int door = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof a;
    if (::bind(door, reinterpret_cast<sockaddr*>(&a), sizeof a) || ::listen(door, 1) || ::getsockname(door, reinterpret_cast<sockaddr*>(&a), &len)) return std::printf("no socket here\n"), 1;
    std::string asked;
    std::jthread supply([&] {
        const int c = ::accept(door, nullptr, nullptr);
        std::string line;
        char ch = 0;
        while (::read(c, &ch, 1) == 1) {
            if (ch != '\n') {
                line += ch;
                continue;
            }
            asked += line + ";";
            if (line == "MEAS:VOLT?" && ::write(c, "3.301\n", 6) != 6) break;
            line.clear();
        }
        ::close(c);
    });
    HwLinkSpec i;
    i.kind = HwLinkSpec::kInstrument;
    i.name = "supply";
    i.address.kind = ScpiAddress::kSocket;
    i.address.host = "127.0.0.1";
    i.address.port = ntohs(a.sin_port);
    i.gate = gate;
    {
        HwLink link(i);
        link.open();
        link.ask("OUTP ON", false);
        link.ask("MEAS:VOLT?", true);
        std::vector<HwLink::Answer> got;
        const auto more = [&] {
            for (HwLink::Answer& x : link.take().answers) got.push_back(std::move(x));
        };
        check("a command and a query answered in order", until([&] { more(); return got.size() == 2; }) && got[0].ok && got[1].ok ? got[1].text : "none", "3.301");
        gate->disarm();
        link.ask("OUTP OFF", false);
        check("disarmed: refused", until([&] { more(); return got.size() == 3; }) && !got[2].ok ? got[2].text : "sent", "hardware is not armed for scripts");
        link.close();
        until([&] { return !link.held(); });
    }
    supply.join();
    ::close(door);
    check("the instrument was told no more", asked, "OUTP ON;MEAS:VOLT?;");

    // A program that talks to a meter.
    HwLinkSpec m;
    m.kind = HwLinkSpec::kProgram;
    m.name = "meter";
    m.gate = gate;
    m.argv = {"sh", "-c", "echo ready; trap 'echo off; exit 0' TERM; while :; do sleep 0.05; done"};
    {
        HwLink link(m);
        link.open();
        check("not armed: not started", until([&] { return link.closed(); }) ? link.take().why : "started", "hardware is not armed for scripts");
    }
    gate->arm(now_ns() + kHour);
    {
        HwLink link(m);
        link.open();
        std::string said;
        check("armed: what it prints is read", until([&] { said += link.take().data; return said == "ready\n"; }));
        gone = false;
        link.let_go([&] { gone = true; });
        check("let go of: it has ended", until([&] { return gone.load(); }));
        m.argv = {"blit-no-such-program"};
        HwLink none(m);
        none.open();
        check("a program that is not there", until([&] { return none.closed(); }) ? none.take().why : "started", not_installed_quiet("blit-no-such-program", ""));
    }
    {
        // One that is written to: each line asked for by itself, and refused by itself.
        m.argv = {"sh", "-c", "echo ready; while read -r x; do echo \"got $x\"; done; echo end"};
        m.input = true;
        HwLink link(m);
        link.open();
        std::string said, no;
        const auto more = [&] {
            HwLink::Look k = link.take();
            said += k.data;
            if (!k.refused.empty()) no = k.refused;
        };
        link.send("one\n");
        link.send("two\n");
        check("a program written to", until([&] { more(); return said == "ready\ngot one\ngot two\n"; }));
        gate->disarm();
        link.send("three\n");
        check("disarmed: refused", until([&] { more(); return !no.empty(); }) ? no : "sent", "hardware is not armed for scripts");
        gate->arm(now_ns() + kHour);
        link.send("four\n");
        check("armed again: written, and only that", until([&] { more(); return said == "ready\ngot one\ngot two\ngot four\n"; }));
        m.argv = {"sh", "-c", "exec <&-; echo deaf; sleep 0.2"};
        HwLink deaf(m);
        deaf.open();
        until([&] { return deaf.take().data == "deaf\n"; });
        deaf.send(std::string(1u << 18, 'x'));
        check("one that has shut its input ends the link, not blit", until([&] { return deaf.closed(); }));
    }
    l.close();
    HwLink::settle(5000);

    // A PPK2's samples: 10 ms apart, each come 0.5 s (and up to 20 ms more)
    // after it was taken by its own clock.
    Ppk2Reader r;
    std::string vcd = "$timescale 1 us $end\n$var real 64 a current_uA $end\n$enddefinitions $end\n";
    r.feed(vcd, 100);
    check("no sample yet", r.begun(), false);
    for (int k = 0; k <= 300; ++k) {
        const double taken = k * 0.01, comes = 100 + taken + 0.5 + (k % 3) * 0.01;
        if (k == 100) r.begin(101.505);  // (1.005 by its clock)
        const double v = k <= 150 ? 1000 : 3000;
        char line[160];
        std::snprintf(line, sizeof line, "#%d\nr%g a\nr%g b\nr%g c\n", k * 10'000, v, v - 10, v + 10);
        const std::string all = line;
        r.feed(all.substr(0, 7), comes);  // (in pieces, as a pipe gives it)
        r.feed(all.substr(7), comes);
        if (k == 200) r.end(102.505), check("not done before the samples of its end have come", r.done(comes), k > 200);
    }
    check("done once later ones have", r.done(103.6));
    const PowerWindow w = r.take();
    char got[200];
    std::snprintf(got, sizeof got, "%llu samples, %.2f s, mean %.0f, %.0f to %.0f, %.0f uC, %zu times", static_cast<unsigned long long>(w.samples), w.seconds(), w.mean(), w.lowest, w.highest, w.charge, w.times.size() / 8);
    check("the stretch, by when each was taken", std::string(got), "100 samples, 1.00 s, mean 2005, 990 to 3010, 1995 uC, 100 times");
    ::close(keep), ::close(board);
    if (!failed) std::printf("all passed\n");
    return failed != 0;
}
