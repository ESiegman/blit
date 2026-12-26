#pragma once
// What a forward's ports are, read (forward.cpp makes the forwards,
// appforward.cpp offers them): the ports a machine listens on, those a
// terminal printed, a URL made the forward's, and a forward as typed.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A port listening on a machine (listening_ports: `ss -ltnpH`'s lines, or
// `lsof -nP -iTCP -sTCP:LISTEN`'s, or Windows's `netstat -ano`'s): its number,
// where it listens ("loopback", "all", or the address), and the program,
// where it is said (netstat says its number only).
struct ListeningPort {
    u16 port = 0;
    std::string where, program;
};
std::vector<ListeningPort> listening_ports(std::string_view text);
// What to run there (sh) for them.
inline constexpr std::string_view kListeningCommand =
    "if command -v ss >/dev/null 2>&1; then ss -ltnpH 2>/dev/null; elif command -v lsof >/dev/null 2>&1; then lsof -nP -iTCP -sTCP:LISTEN 2>/dev/null; else netstat.exe -ano 2>/dev/null; fi";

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

// What was typed for -L (a port there reached here): the target there, and
// the port here (0: none named).
bool forward_spec_local(std::string t, std::string* target, u16* local);

// And for -R (a port there reaching one here): "9000" (localhost:9000
// here), "9000:3000" (localhost:3000 here), "9000:host:3000".
bool forward_spec_remote(std::string t, u16* there, std::string* target);

// "-R ..." or "-L ..." (or "R ...", "L ..."): which, and the rest.
bool forward_spec_reverse(std::string* t);

// A forward as it would be typed, the shortest that means it: "8888",
// "9000:localhost:8888", "-R 9000:3000".
std::string forward_spec_text(bool reverse, u16 port, const std::string& target);

// Whether what was typed is a forward (-L or -R) the two above read.
bool forward_spec_parses(std::string t);

}  // namespace blit
