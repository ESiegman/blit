// Bench instruments over SCPI (scpi.hpp): addresses, queries, numbers in
// answers; and a link to an instrument on a socket here (a thread that
// answers *IDN? and MEAS:VOLT?, and takes a command without answering).
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <thread>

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

int main() {
    check("a host", addr("192.168.1.50"), "socket 192.168.1.50 5025");
    check("a host and port", addr(" scope.lab:5555 "), "socket scope.lab 5555");
    check("VISA's socket", addr("TCPIP0::10.0.0.7::5025::SOCKET"), "socket 10.0.0.7 5025");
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
    // An instrument that closes the connection: the link is over.
    std::thread gone([&] {
        const int c = ::accept(srv, nullptr, nullptr);
        char buf[64];
        (void)!::read(c, buf, sizeof buf);
        ::close(c);
    });
    if (std::unique_ptr<ScpiLink> link = scpi_open(a, 2000, &why)) {
        std::string idn;
        const bool sent = link->send("*IDN?", &idn, &why);
        check("closed by the instrument", std::string(sent ? "answered" : "failed") + (link->closed() ? ", closed" : ", open"), "failed, closed");
    } else {
        check("opened again", why, "yes");
    }
    gone.join();
    ::close(srv);
    check("what the instrument heard", heard, "*IDN?;VOLT 3.3;MEAS:VOLT?;MEAS:VOLT?;WAV?;*IDN?;*IDN?;VOLT?X;");
    std::string refused;
    const std::string want = "could not connect to 127.0.0.1:" + std::to_string(ntohs(sa.sin_port)) + ":";
    check("nobody there", scpi_open(a, 500, &refused) ? "opened" : refused.substr(0, want.size()), want);
    if (!failed) std::printf("scpi: all passed\n");
    return failed ? 1 : 0;
}
