// The ways to the small program on a board that makes the logic's calls
// (calllink.hpp, probemem.hpp), with that program's own C
// (src/editor/hostlogic/blit_board.c, built here for this machine) at the
// other end: over a pseudo-terminal, bytes lost and changed on the way, and
// through the mailbox in its memory, which a gdb server and an OpenOCD made
// up here read and write. That each question is carried out once is counted
// by the calls it makes.
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include "calllink.hpp"
#include "gdbpacket.hpp"
#include "hostlogic/blit_board.h"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }

static std::string hex(std::string_view b) {
    std::string s;
    char x[3];
    for (const char c : b) std::snprintf(x, sizeof x, "%02x", static_cast<unsigned>(static_cast<u8>(c))), s += x;
    return s;
}

// ---- the board: call 0 adds one to each byte given it, and is counted

static std::mutex memory;  // (the probe stops the board for each access)
static std::atomic<int> made{0};
static std::atomic<int> takes_ms{0};
static std::atomic<bool> held{false};  // (a call goes on until this is false)
static std::atomic<u64> served{0};     // (how often the board has looked for a call, and answered what there was)
extern "C" const uint32_t blit_board_layer = 0x12345678;
extern "C" void blit_board_call(uint32_t call, blit_wire* in, blit_wire* out) {
    if (call) return blit_wrong(in, BLIT_NO_SUCH_CALL);
    ++made;
    if (takes_ms || held) {  // (its memory can be read meanwhile)
        memory.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(takes_ms));
        while (held) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        memory.lock();
    }
    while (in->at < in->end) blit_put_u8(out, static_cast<uint8_t>(blit_get_u8(in) + 1));
}

static std::atomic<bool> board_runs{true}, over{false};
static int port_master = -1;
static std::atomic<int> lose{0}, spoil{0};  // bytes of the board's answer lost, and changed, to come

static int get_byte() {
    unsigned char c;
    return ::read(port_master, &c, 1) == 1 ? c : -1;
}
static void put_byte(uint8_t c) {
    if (lose > 0 && c && lose-- > 0) return;
    if (spoil > 0 && c && spoil-- > 0) c ^= 0x41;
    (void)!::write(port_master, &c, 1);
}
static void board() {
    while (!over) {
        if (board_runs) {
            const std::lock_guard l(memory);
            blit_board_serve();
            ++served;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
}

static std::shared_ptr<HwGate> gate() {
    auto g = std::make_shared<HwGate>();
    g->arm(~u64{0});
    return g;
}

static std::atomic<bool> no_stop{false};
static std::string asked(CallLink& l, const std::string& body, int ms = 5000) {
    std::string told, why;
    return l.ask(body, &told, &why, ms, no_stop) ? hex(told) : "no: " + why;
}
// The layer's first call; what a call gives begins with 00.
static const std::string kCall = "\x02";

static void frames() {
    // (The usual examples of the stuffing, each with its CRC.)
    std::string came = "noise", bytes;
    check("noise alone", call_frame_next(&came, &bytes), false);
    for (const std::string& b : {std::string("\0", 1), std::string("\x11\x22\0\x33", 4), std::string(254, 'a'), std::string(255, 'b'), std::string(600, '\0'), std::string(254, 'c') + '\0'}) {
        const std::string f = call_frame(b);
        check("a frame begins and ends with 0", f.front() == '\0' && f.back() == '\0' && f.find('\0', 1) == f.size() - 1, true);
        came = "half a frame" + f;
        check("a frame after noise", call_frame_next(&came, &bytes), true);
        check("its bytes", hex(bytes), hex(b));
        check("nothing after it", static_cast<long long>(came.size()), 0);
    }
    std::string f = call_frame("hello");
    f[3] ^= 1;
    came = f + call_frame("again");
    check("a wrong frame passed over", call_frame_next(&came, &bytes) ? bytes : "none", "again");
    came = call_frame("cut").substr(0, 5) + call_frame("whole");
    check("a frame cut short passed over", call_frame_next(&came, &bytes) ? bytes : "none", "whole");
}

static void packets() {
    check("a packet", gdb_packet("m20000000,4"), "$m20000000,4#4f");
    std::string came = "+$OK#9a+$T05thread:1;#", body;
    check("the first", gdb_packet_next(&came, &body) ? body : "none", "OK");
    check("half of the second", gdb_packet_next(&came, &body), false);
    came += "07";
    check("the second", gdb_packet_next(&came, &body) ? body : "none", "T05thread:1;");
    came = "$0* #7a$}\x03]#00";
    check("a run", gdb_packet_next(&came, &body) ? body : "none", "0000");
    check("an escape", gdb_packet_next(&came, &body) ? body : "none", "#]");
    std::string kind;
    LoopbackEnd end;
    check("a server said", probe_server_named("gdb:localhost:3333", &kind, &end) ? kind + " " + end.text() : "none", "gdb 127.0.0.1:3333");
    check("a port alone", probe_server_named("openocd:6666", &kind, &end) ? kind + " " + end.text() : "none", "openocd 127.0.0.1:6666");
    for (const char* no : {"gdb", "gdb:", "gdb:host:70000", "other:1:2", "gdb:3a"}) check(no, probe_server_named(no, &kind, &end), false);
}

static void serial() {
    const int master = ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    ::grantpt(master), ::unlockpt(master);
    const std::string name = ::ptsname(master);
    const int slave = ::open(name.c_str(), O_RDWR | O_NOCTTY | O_CLOEXEC);  // (held open, so that the far end lasts)
    termios raw{};
    ::tcgetattr(slave, &raw), ::cfmakeraw(&raw), ::tcsetattr(slave, TCSANOW, &raw);
    ::fcntl(master, F_SETFL, O_NONBLOCK);
    {
        const std::lock_guard l(memory);  // (the board runs already)
        port_master = master;
        blit_board_serial(get_byte, put_byte);
    }
    {
        HwLinkSpec s;
        s.name = "board", s.port.path = name, s.gate = gate();
        const std::unique_ptr<CallLink> l = call_link_serial(std::move(s));
        l->open();
        // (Status, the layer's number in groups of seven bits, the room, a pointer's size.)
        check("what the board is", asked(*l, std::string(1, '\0')), "00" "f8acd19101" "8004" "08");
        check("the link was opened", l->opened_again(), true);
        check("and is the same since", l->opened_again(), false);
        check("the same bytes back", asked(*l, "\x01" + std::string("a\0b", 3)), "00610062");
        made = 0;
        check("a call", asked(*l, kCall + "abc"), "00626364");
        check("a call it does not have", asked(*l, "\x09"), "01");
        check("more than it has room for", asked(*l, "\x01" + std::string(700, 'x'), 1500), "no: the board does not answer");
        check("a call after that", asked(*l, kCall + "x"), "0079");
        made = 0;
        (void)!::write(master, "\rboot: a log line\r\n", 19);
        lose = 1;
        check("an answer with a byte lost, asked for again", asked(*l, kCall + "lost"), "006d707475");
        spoil = 2;
        check("one with bytes changed", asked(*l, kCall + "lost"), "006d707475");
        check("each carried out once", made, 2);
        takes_ms = 1300;
        check("a call that takes longer than a question waits", asked(*l, kCall + "s"), "0074");
        takes_ms = 0;
        check("carried out once too", made, 3);
        check("and the next is answered its own", asked(*l, kCall + "t"), "0075");
        // Lent: asked meanwhile, answered once it is back.
        std::atomic<bool> gone{false};
        l->let_go([&] { gone = true; });
        std::thread back([&] {
            while (!gone) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            l->open();
        });
        check("a call while the port is lent", asked(*l, kCall + "u", 200), "0076");
        back.join();
        check("opened again since", l->opened_again(), true);
        l->close("enough");
        check("closed", asked(*l, kCall + "u"), "no: enough");
    }
    ::close(slave);
    const std::lock_guard l(memory);
    blit_board_serial(nullptr, nullptr);
}

// ---- a gdb server and an OpenOCD, whose board is this process's memory

static bool send_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t n = ::write(fd, s.data(), s.size());
        if (n <= 0) return false;
        s.remove_prefix(static_cast<size_t>(n));
    }
    return true;
}
static std::string memory_hex(u64 at, size_t n) { return hex({reinterpret_cast<const char*>(at), n}); }
static std::atomic<int> refused{0};  // accesses asked for while the board ran
static std::atomic<bool> left_running{false};

static void gdb_server(int fd) {
    std::string in;
    board_runs = false;  // (it stops for whoever attaches)
    char b[4096];
    for (ssize_t n; (n = ::read(fd, b, sizeof b)) > 0;) {
        in.append(b, static_cast<size_t>(n));
        for (;;) {
            if (!in.empty() && in[0] == '\x03') {
                in.erase(0, 1);
                board_runs = false;
                send_all(fd, gdb_packet("T02thread:01;"));
                continue;
            }
            std::string body;
            if (in.empty() || !gdb_packet_next(&in, &body)) break;
            std::string answer;
            unsigned long long at = 0;
            unsigned size = 0;
            int data = 0;
            const std::lock_guard l(memory);
            send_all(fd, "+");
            if (body == "c") {
                board_runs = true;
                continue;
            }
            if (body == "?") answer = "T05";
            else if (body == "D") answer = "OK", left_running = board_runs = true;
            else if (body[0] == 'm' || body[0] == 'M') {
                if (board_runs) ++refused, answer = "E01";
                else if (std::sscanf(body.c_str() + 1, "%llx,%x:%n", &at, &size, &data) < 2) answer = "E02";
                else if (body[0] == 'm') answer = memory_hex(at, size);
                else {
                    for (unsigned i = 0; i < size; ++i) reinterpret_cast<volatile u8*>(at)[i] = static_cast<u8>(std::stoi(body.substr(1 + static_cast<size_t>(data) + 2 * i, 2), nullptr, 16));
                    answer = "OK";
                }
            }
            if (!send_all(fd, gdb_packet(answer))) return;
        }
    }
}
static void openocd(int fd) {
    std::string in;
    char b[4096];
    for (ssize_t n; (n = ::read(fd, b, sizeof b)) > 0;) {
        in.append(b, static_cast<size_t>(n));
        for (size_t end; (end = in.find('\x1a')) != std::string::npos; in.erase(0, end + 1)) {
            const std::string line = in.substr(0, end);
            std::string answer;
            unsigned long long at = 0;
            unsigned width = 0, count = 0;
            int data = 0;
            const std::lock_guard l(memory);
            if (const size_t r = line.find("read_memory "); r != std::string::npos && std::sscanf(line.c_str() + r, "read_memory %llx %u %u", &at, &width, &count) == 3 && width == 32) {
                for (unsigned i = 0; i < count; ++i) {
                    u32 v;
                    std::memcpy(&v, reinterpret_cast<const char*>(at) + 4 * static_cast<size_t>(i), 4);
                    char w[16];
                    std::snprintf(w, sizeof w, "%s0x%x", i ? " " : "", v);
                    answer += w;
                }
            } else if (const size_t w = line.find("write_memory "); w != std::string::npos && std::sscanf(line.c_str() + w, "write_memory %llx %u {%n", &at, &width, &data) == 2 && width == 32) {
                const char* p = line.c_str() + w + data;
                for (char* next; *p && *p != '}'; p = next, at += 4) {
                    const u32 v = static_cast<u32>(std::strtoul(p, &next, 0));
                    if (next == p) break;
                    std::memcpy(reinterpret_cast<char*>(at), &v, 4);
                }
            }
            if (!send_all(fd, answer + "\x1a")) return;
        }
    }
}

static void probe(const char* kind, void (*serve)(int)) {
    int listener = -1;
    u16 port = 0;
    std::string why;
    listener = loopback_listen(0, &port, &why);
    std::atomic<bool> ends{false};
    std::thread server([&] {
        while (!ends) {
            pollfd p{listener, POLLIN, 0};
            if (::poll(&p, 1, 20) <= 0) continue;
            const int fd = ::accept(listener, nullptr, nullptr);
            if (fd < 0) continue;
            ::fcntl(fd, F_SETFL, 0);
            serve(fd);
            ::close(fd);
        }
    });
    const std::string of = kind;
    const auto what = [&](const char* s) { return of + ": " + s; };
    {
        CallProbe p;
        const std::shared_ptr<HwGate> g = gate();
        p.server.gate = g, p.kind = kind, p.end.port = port;
        std::atomic<bool> known{false};
        p.box = [&](CallProbe::Box* b, std::string* no) { return b->at = reinterpret_cast<u64>(&blit_board_box), known ? true : (*no = "no ELF yet", false); };
        const std::unique_ptr<CallLink> l = call_link_probe(std::move(p));
        l->open();
        check(what("where the mailbox is, is not known").c_str(), asked(*l, kCall + "a", 300), "no: no ELF yet");
        known = true;
        check(what("what the board is").c_str(), asked(*l, std::string(1, '\0')), "00" "f8acd19101" "8004" "08");
        check(what("the link was opened").c_str(), l->opened_again(), true);
        made = 0;
        check(what("a call").c_str(), asked(*l, kCall + "abc"), "00626364");
        check(what("a long answer").c_str(), asked(*l, "\x01" + std::string(300, 'z')), "00" + hex(std::string(300, 'z')));
        check(what("a call it does not have").c_str(), asked(*l, "\x09"), "01");
        check(what("more than it has room for").c_str(), asked(*l, "\x01" + std::string(700, 'x')).substr(0, 40), "no: the board's program has room for 520");
        takes_ms = 40;
        check(what("a slow call").c_str(), asked(*l, kCall + "s"), "0074");
        takes_ms = 0;
        // (Its time is long enough for the call to reach the board on a slow
        // machine: the board has it, and answers only after that time.)
        held = true;
        check(what("one not answered in its time").c_str(), asked(*l, kCall + "s", 1000), "no: the board does not answer");
        const u64 before = served;
        held = false;
        while (served == before) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(what("the next is answered its own").c_str(), asked(*l, kCall + "t"), "0075");
        check(what("each carried out once").c_str(), made, 4);
        std::atomic<bool> gone{false};
        l->let_go([&] { gone = true; });
        l->rest();
        check(what("let go of").c_str(), gone && !l->held(), true);
        l->open();
        check(what("and had again").c_str(), asked(*l, kCall + "u"), "0076");
        check(what("which is said").c_str(), l->opened_again(), true);
        g->disarm();
        check(what("hardware not armed").c_str(), asked(*l, kCall + "u"), "no: hardware is not armed for scripts");
        check(what("nothing carried out then").c_str(), made, 5);
    }
    check(what("no access while it ran").c_str(), refused, 0);
    ends = true;
    server.join();
    ::close(listener);
}

int main() {
    std::signal(SIGPIPE, SIG_IGN);
    frames();
    packets();
    std::thread b(board);
    serial();
    probe("gdb", gdb_server);
    check("the board left running by its gdb server", left_running && board_runs, true);
    probe("openocd", openocd);
    over = true;
    b.join();
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
