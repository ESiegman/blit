// A forward's ports read (forwardspec.hpp): the ports ss and lsof list as
// listening, those a terminal printed, a URL made a forward's, a forward
// as typed (-L and -R).
#include <cstdio>
#include <cstdlib>
#include <string>

#include "forwardspec.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::string got;
    for (const ListeningPort& p : listening_ports("LISTEN 0 4096 127.0.0.1:8888 0.0.0.0:* users:((\"jupyter-lab\",pid=12,fd=5))\n"
                                                  "LISTEN 0 128 [::]:22 [::]:*\nLISTEN 0 128 0.0.0.0:22 0.0.0.0:* users:((\"sshd\",pid=1,fd=3))\n"))
        got += std::to_string(p.port) + " " + p.where + " " + p.program + "|";
    check("ss", got, "22 all sshd|8888 loopback jupyter-lab|");
    got.clear();
    for (const ListeningPort& p : listening_ports("COMMAND   PID USER FD TYPE DEVICE SIZE/OFF NODE NAME\n"
                                                  "Code\\x20H 77 me 30u IPv4 0x1 0t0 TCP 127.0.0.1:5000 (LISTEN)\n"))
        got += std::to_string(p.port) + " " + p.where + " " + p.program + "|";
    check("lsof", got, "5000 loopback Code H|");
    got.clear();
    for (const ListeningPort& p : listening_ports("\r\nAktive Verbindungen\r\n\r\n  Proto  Lokale Adresse         Remoteadresse          Status           PID\r\n"
                                                  "  TCP    0.0.0.0:135            0.0.0.0:0              ABH\xC3\x96REN         1234\r\n"
                                                  "  TCP    127.0.0.1:8000         0.0.0.0:0              ABH\xC3\x96REN         4242\r\n"
                                                  "  TCP    192.168.1.5:22         192.168.1.9:50110      HERGESTELLT     3000\r\n"
                                                  "  TCP    [::]:135               [::]:0                 ABH\xC3\x96REN         1234\r\n"
                                                  "  UDP    0.0.0.0:123            *:*                                    900\r\n"))
        got += std::to_string(p.port) + " " + p.where + " " + p.program + "|";
    check("Windows's netstat", got, "135 all process 1234|8000 loopback process 4242|");
    got.clear();
    for (const PrintedPort& p : ports_printed("  Local:   http://localhost:5173/  and listening on port 3000"))
        got += std::to_string(p.port) + " " + p.url + "|";
    check("printed", got, "5173 http://localhost:5173/|3000 |");
    check("a URL made the forward's", url_reached("http://0.0.0.0:8888/lab?token=x", 8889), "http://localhost:8889/lab?token=x");
    std::string target;
    u16 local = 0, there = 0;
    check("-L HOST:PORT", forward_spec_local("db:5432", &target, &local) ? target + " " + std::to_string(local) : "no", "db:5432 0");
    check("-L LOCAL:HOST:PORT", forward_spec_local("9000:host:8000", &target, &local) ? target + " " + std::to_string(local) : "no", "host:8000 9000");
    check("-L a port", forward_spec_local(" 8080 ", &target, &local) ? target : "no", "localhost:8080");
    check("-L no port", forward_spec_local("host", &target, &local) ? "yes" : "no", "no");
    check("-R PORT:PORT", forward_spec_remote("9000:3000", &there, &target) ? std::to_string(there) + " " + target : "no", "9000 localhost:3000");
    std::string typed = "-R 9000:host:3000";
    check("-R said", forward_spec_reverse(&typed) ? typed : "no", "9000:host:3000");
    // (Written as "Reach a port…" takes it, which reads the same port again.)
    check("written: the same port here as there", forward_spec_text(false, 8888, "localhost:8888"), "8888");
    check("written: another port here", forward_spec_text(false, 9000, "localhost:8888"), "9000:localhost:8888");
    check("written: a host as that machine names it", forward_spec_text(false, 5432, "db:5432"), "5432:db:5432");
    check("written: -R", forward_spec_text(true, 9000, "localhost:9000") + " | " + forward_spec_text(true, 9000, "localhost:3000") + " | " + forward_spec_text(true, 9000, "db:3000"),
          "-R 9000 | -R 9000:3000 | -R 9000:db:3000");
    for (const char* spec : {"8888", "9000:localhost:8888", "5432:db:5432"}) check("and read again", forward_spec_local(spec, &target, &local) ? forward_spec_text(false, local ? local : static_cast<u16>(std::atoi(target.c_str() + target.rfind(':') + 1)), target) : "no", spec);
    check("parses", std::string(forward_spec_parses("R 70000") ? "y" : "n") + (forward_spec_parses("L 8000") ? "y" : "n"), "ny");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("forwardspec: all passed\n");
    return failed ? 1 : 0;
}
