// Bench instruments over SCPI (scpi.hpp): addresses, queries, numbers in
// answers; and a link to an instrument on a socket here (a thread that
// answers *IDN? and MEAS:VOLT?, and takes a command without answering).
#include <netinet/in.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "scpi.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string addr(const char* text) {
    std::string why;
    const ScpiAddress a = scpi_address(text, &why);
    switch (a.kind) {
        case ScpiAddress::kSocket: return "socket " + a.host + " " + std::to_string(a.port);
        case ScpiAddress::kDevice: return "device " + a.path;
        case ScpiAddress::kSerial: return "serial " + a.path + " " + std::to_string(a.baud);
        case ScpiAddress::kVisa: return "visa " + a.resource;
        default: return "none: " + why;
    }
}

static std::string number(const char* answer) {
    double v = 0;
    if (!scpi_number(answer, &v)) return "none";
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

// A server here for as many connections as come, each with a thread of its own.
struct Server {
    int fd = -1;
    std::string address;
    std::thread th;
    std::vector<std::thread> each;
    explicit Server(std::function<void(int)> serve) {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in sa{};
        sa.sin_family = AF_INET, sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK), sa.sin_port = 0;
        ::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa);
        ::listen(fd, 4);
        socklen_t len = sizeof sa;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&sa), &len);
        address = "127.0.0.1:" + std::to_string(ntohs(sa.sin_port));
        th = std::thread([this, serve = std::move(serve)] {
            for (int c; (c = ::accept(fd, nullptr, nullptr)) >= 0;) {
                char stop = 0;
                if (::recv(c, &stop, 1, MSG_PEEK) == 1 && stop == '!') return void(::close(c));  // (the destructor's)
                each.emplace_back([serve, c] {
                    serve(c);
                    ::close(c);
                });
            }
        });
    }
    ~Server() {
        std::string why;
        if (auto bye = scpi_open(scpi_address(address, &why), 2000, &why)) bye->send("!", nullptr, &why);
        th.join();
        for (std::thread& t : each) t.join();
        ::close(fd);
    }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
};

// An instrument that answers SLOW? after `late` ms, and anything else with its own words.
static void answers(int fd, int late) {
    std::string got;
    char buf[256];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n <= 0) return;
        got.append(buf, static_cast<size_t>(n));
        for (size_t nl; (nl = got.find('\n')) != std::string::npos; got.erase(0, nl + 1)) {
            const std::string l = got.substr(0, nl);
            if (l == "BYE") return;
            if (l == "SLOW?") std::this_thread::sleep_for(std::chrono::milliseconds(late));
            const std::string a = l == "TWO?" ? "one\ntwo\n" : "to " + l + "\n";
            if (l.ends_with('?')) (void)!::write(fd, a.data(), a.size());
        }
    }
}

// An answer that comes after its time is up belongs to nothing sent since.
static void late_answers() {
    std::string why, got;
    {
        Server srv([](int c) { answers(c, 600); });
        auto link = scpi_open(scpi_address(srv.address, &why), 400, &why);
        check("late: opened", link ? "yes" : why, "yes");
        if (!link) return;
        check("late: given up", link->send("SLOW?", &got, &why) ? got : why, "no answer in 400 ms");
        std::this_thread::sleep_for(std::chrono::milliseconds(400));  // (its answer comes meanwhile)
        check("late: the next one's answer is its own", link->send("VOLT?", &got, &why) ? got : why, "to VOLT?");
        check("an answer of two lines", link->send("TWO?", &got, &why) ? got : why, "one");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        check("its second line is not the next one's", link->send("CURR?", &got, &why) ? got : why, "to CURR?");
    }
    // A device file cannot be opened anew to be rid of it: waited for once more. (A pseudo-terminal's.)
    int master = -1, slave = -1;
    char name[128];
    if (::openpty(&master, &slave, name, nullptr, nullptr) != 0) return check("a pseudo-terminal", "no", "yes");
    termios raw{};
    ::tcgetattr(slave, &raw);
    ::cfmakeraw(&raw);
    ::tcsetattr(slave, TCSANOW, &raw);
    std::thread dev([master] { answers(master, 600); });
    ScpiAddress a;
    a.kind = ScpiAddress::kDevice, a.path = name;
    if (auto link = scpi_open(a, 400, &why)) {
        check("late on a device: given up", link->send("SLOW?", &got, &why) ? got : why, "no answer in 400 ms");
        check("late on a device: the next one's answer is its own", link->send("VOLT?", &got, &why) ? got : why, "to VOLT?");
        check("late on a device: said", link->send("BYE", nullptr, &why) ? "sent" : why, "sent");
    } else {
        check("a device opened", why, "");
        (void)!::write(slave, "BYE\n", 4);
    }
    dev.join();
    ::close(slave), ::close(master);
}

// One that takes nothing: a send ends too, by the timeout or as blit closes.
static void stuck() {
    std::string why;
    std::atomic<bool> over = false, quit = false;
    Server srv([&over](int) {
        while (!over) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });
    const std::string much(size_t{64} << 20, 'x');
    const auto ms = [](auto since) { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count(); };
    if (auto link = scpi_open(scpi_address(srv.address, &why), 300, &why)) check("nothing taken: said", link->send(much, nullptr, &why) ? "sent" : why, "it took nothing sent to it for 300 ms");
    else check("stuck: opened", why, "");
    if (auto link = scpi_open(scpi_address(srv.address, &why), 60'000, &why, &quit)) {
        const auto t = std::chrono::steady_clock::now();
        std::thread closing([&quit] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            quit = true;
        });
        const bool sent = link->send(much, nullptr, &why);
        check("blit closing: the send given up", !sent && ms(t) < 10'000 ? "yes" : "no", "yes");
        closing.join();
    }
    over = true;
}

int main() {
    std::signal(SIGPIPE, SIG_IGN);  // (an answer to one who has gone)
    check("a host", addr("192.168.1.50"), "socket 192.168.1.50 5025");
    check("a host and port", addr(" scope.lab:5555 "), "socket scope.lab 5555");
    check("VISA's socket", addr("TCPIP0::10.0.0.7::5025::SOCKET"), "socket 10.0.0.7 5025");
    check("IPv6", addr("::1") + ", " + addr("fe80::1:2%en0") + ", " + addr("[fe80::1]"), "socket ::1 5025, socket fe80::1:2%en0 5025, socket fe80::1 5025");
    check("IPv6 and a port", addr("[fe80::1%en0]:5555"), "socket fe80::1%en0 5555");
    check("IPv6, VISA's socket", addr("TCPIP0::[fe80::1]::5025::SOCKET") + ", " + addr("TCPIP::::1::5555::SOCKET"), "socket fe80::1 5025, socket ::1 5555");
    check("IPv6, VISA's INSTR", addr("TCPIP::[fe80::1]::INSTR"), "visa TCPIP::[fe80::1]::INSTR");
    check("no IPv6", addr("[fe80:zz]:5025").substr(0, 21) + ", " + addr("a:b:1").substr(0, 21), "none: not an address:, none: not an address:");
    check("a port that is none", addr("TCPIP0::10.0.0.7::scope::SOCKET").substr(0, 21), "none: not an address:");
    ScpiAddress shown;
    shown.host = "::1";
    check("shown with its port", scpi_host_port(shown), "[::1]:5025");
    shown.host = "scope.lab";
    check("a name shown with its port", scpi_host_port(shown), "scope.lab:5025");
    check("VISA's INSTR", addr("TCPIP::10.0.0.7::INSTR"), "visa TCPIP::10.0.0.7::INSTR");
    check("USB through VISA", addr("USB0::0x1AB1::0x04CE::DS1ZA1::INSTR"), "visa USB0::0x1AB1::0x04CE::DS1ZA1::INSTR");
    check("USBTMC", addr("/dev/usbtmc0"), "device /dev/usbtmc0");
    check("serial", addr("/dev/ttyUSB0@115200"), "serial /dev/ttyUSB0 115200");
    check("serial, its speed left out", addr("/dev/ttyUSB0"), "serial /dev/ttyUSB0 9600");
    check("nothing", addr("  "), "none: no address");
    check("not one", addr("my scope"), "none: not an address: a host (and :port), /dev/usbtmc0, /dev/ttyUSB0@9600, or a VISA resource (USB0::...::INSTR)");
    check("queries", std::string(scpi_is_query("*IDN?") ? "q" : "c") + (scpi_is_query("MEAS:VOLT? CH1") ? "q" : "c") + (scpi_is_query("VOLT 3.3") ? "q" : "c") +
                         (scpi_is_query("SYST:ERR? ") ? "q" : "c"),
          "qqcq");
    std::string several;
    for (const char* c : {"VOLT 3.3;VOLT?", "*CLS;*IDN? ;OUTP ON", "DISP:TEXT \"on?;off?\"", "VOLT 3.3;OUTP ON", "DISP:TEXT 'a;b'; MEAS:CURR? CH1", ""}) several += scpi_is_query(c) ? "q" : "c";
    check("queries, in lines of several commands", several, "qqccqc");
    check("a number", number("+1.23456E+00"), "1.23456");
    check("the first of several", number("1.5,2.5"), "1.5");
    check("after a word", number("VOLT -3.3"), "-3.3");
    check("none", number("ON"), "none");
    const auto block = [](const char* got) {
        size_t begin = 0, size = 0;
        const ScpiBlock b = scpi_block(got, &begin, &size);
        return b == ScpiBlock::kMore ? std::string("more") : b == ScpiBlock::kNone ? "none" : std::to_string(begin) + "+" + std::to_string(size);
    };
    check("a block's head", block("#800001000x") + " " + block("DAT2,#15") + " " + block("") + " " + block("#") + " " + block("#41") + " " + block("OFF\n") + " " + block("#0ab"), "10+1000 8+5 more more more none none");
    check("a sign alone is not one", number("- 7"), "7");

    const int srv = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in sa{};
    sa.sin_family = AF_INET, sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK), sa.sin_port = 0;
    ::bind(srv, reinterpret_cast<sockaddr*>(&sa), sizeof sa);
    ::listen(srv, 1);
    socklen_t len = sizeof sa;
    ::getsockname(srv, reinterpret_cast<sockaddr*>(&sa), &len);
    std::string heard;
    std::thread inst([srv, &heard] {
        const int c = ::accept(srv, nullptr, nullptr);
        std::string got;
        char buf[256];
        int volts = 0;
        for (;;) {
            const ssize_t n = ::read(c, buf, sizeof buf);
            if (n <= 0) break;
            got.append(buf, static_cast<size_t>(n));
            for (size_t nl; (nl = got.find('\n')) != std::string::npos;) {
                const std::string l = got.substr(0, nl);
                got.erase(0, nl + 1);
                heard += l + ";";
                std::string a;
                if (l == "*IDN?") a = "BLIT,FAKE-PSU,0001,1.0\r\n";
                else if (l == "MEAS:VOLT?") a = std::to_string(++volts) + ".500\n";
                else if (l == "WAV?") a = "C1:WF DAT2,#9000000005\n1#\n2\n\n";
                if (!a.empty()) (void)!::write(c, a.data(), a.size());
            }
        }
        ::close(c);
    });
    std::string why;
    const ScpiAddress a = scpi_address("127.0.0.1:" + std::to_string(ntohs(sa.sin_port)), &why);
    {
        std::unique_ptr<ScpiLink> link = scpi_open(a, 2000, &why);
        check("opened", link ? "yes" : why, "yes");
        if (link) {
            std::string idn, v1, v2;
            link->send("*IDN?", &idn, &why);
            link->send("VOLT 3.3", nullptr, &why);
            link->send("MEAS:VOLT?", &v1, &why);
            link->send("MEAS:VOLT?", &v2, &why);
            check("answers (a \\r\\n's \\r off)", idn + " | " + v1 + " | " + v2, "BLIT,FAKE-PSU,0001,1.0 | 1.500 | 2.500");
            std::string samples;
            link->read_block("WAV?", &samples, &why);
            link->send("*IDN?", &idn, &why);
            check("a block with newlines in it, and the answer after it", samples + " | " + idn, "\n1#\n2 | BLIT,FAKE-PSU,0001,1.0");
            check("a line where a block is due", link->read_block("*IDN?", &samples, &why) ? "read" : why, "it answered *IDN? with \"BLIT,FAKE-PSU,0001,1.0\", not a block of samples");
            std::string none;
            check("open still", link->closed() ? "closed" : "open", "open");
            check("a command with no answer, asked as a query: the timeout", link->send("VOLT?X", &none, &why) ? "answered" : why, "no answer in 2 s");
        }
    }
    inst.join();
    // An instrument that closes the connection, then cannot be reached: the link is over.
    std::thread gone([&] {
        const int c = ::accept(srv, nullptr, nullptr);
        char buf[64];
        (void)!::read(c, buf, sizeof buf);
        ::close(c);
    });
    std::unique_ptr<ScpiLink> cut = scpi_open(a, 2000, &why);
    if (!cut) check("opened again", why, "yes");
    std::string idn;
    const auto asked = [&] {
        const bool sent = cut && cut->send("*IDN?", &idn, &why);
        return std::string(sent ? "answered" : "failed") + (!cut || cut->closed() ? ", closed" : ", open");
    };
    check("closed by the instrument", asked(), "failed, open");
    gone.join();
    ::close(srv);
    check("and not there to open again", asked(), "failed, closed");
    cut.reset();
    check("what the instrument heard", heard, "*IDN?;VOLT 3.3;MEAS:VOLT?;MEAS:VOLT?;WAV?;*IDN?;*IDN?;VOLT?X;");
    std::string refused;
    const std::string want = "could not connect to 127.0.0.1:" + std::to_string(ntohs(sa.sin_port)) + ":";
    check("nobody there", scpi_open(a, 500, &refused) ? "opened" : refused.substr(0, want.size()), want);
    late_answers();
    stuck();
    if (!failed) std::printf("scpi: all passed\n");
    return failed ? 1 : 0;
}
