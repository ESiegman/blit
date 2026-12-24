#include "probemem.hpp"

#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "boardcmd.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "livewatch.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kAnswerMs = 2000;

// The bytes of each word the other way round (a word is said as a number).
std::string turned(std::string bytes) {
    for (size_t i = 0; i + 4 <= bytes.size(); i += 4) std::swap(bytes[i], bytes[i + 3]), std::swap(bytes[i + 1], bytes[i + 2]);
    return bytes;
}

class OpenOcdMemory : public ProbeMemory {
public:
    OpenOcdMemory(LoopbackEnd end, bool big, LoopbackDial dial) : link_("openocd", std::move(end), std::move(dial)), big_(big) {}
    bool read(u64 at, u32 n, std::string* out, std::string* why) override {
        if (!link_.read(at, n, out, why, kAnswerMs, 32)) return false;
        if (big_) *out = turned(std::move(*out));
        return true;
    }
    bool write(u64 at, std::string_view bytes, std::string* why) override { return link_.write(at, big_ ? turned(std::string(bytes)) : std::string(bytes), why, kAnswerMs, 32); }
    bool hold(std::string*) override { return true; }
    void go() override {}

private:
    LiveLink link_;
    bool big_;
};

int nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1; }

class GdbMemory : public ProbeMemory {
public:
    GdbMemory(LoopbackEnd end, LoopbackDial dial) : end_(std::move(end)), dial_(std::move(dial)) {}
    ~GdbMemory() override {
        // (Let go of: it runs on without this connection.)
        std::string no, answer;
        if (conn_.in >= 0 && stop(&no) && send(gdb_packet("D"), &no)) (void)packet(&answer, &no, 300);
        drop();
    }
    bool read(u64 at, u32 n, std::string* out, std::string* why) override {
        out->clear();
        const bool held = held_;
        if (!held && !hold(why)) return false;
        bool ok = true;
        while (ok && out->size() < n) {
            const u32 k = std::min<u32>(n - static_cast<u32>(out->size()), kMost);
            char req[64];
            std::snprintf(req, sizeof req, "m%llx,%x", static_cast<unsigned long long>(at + out->size()), k);
            std::string answer;
            ok = ask(req, &answer, why);
            if (!ok) break;
            if (answer.size() != 2 * static_cast<size_t>(k)) {
                ok = refused(at + out->size(), "read", why);
                break;
            }
            for (size_t i = 0; i + 1 < answer.size(); i += 2) *out += static_cast<char>(nibble(answer[i]) << 4 | (nibble(answer[i + 1]) & 15));
        }
        if (!held) go();
        return ok;
    }
    bool write(u64 at, std::string_view bytes, std::string* why) override {
        const bool held = held_;
        if (!held && !hold(why)) return false;
        bool ok = true;
        for (size_t i = 0; ok && i < bytes.size(); i += kMost) {
            const std::string_view part = bytes.substr(i, kMost);
            char req[64];
            std::snprintf(req, sizeof req, "M%llx,%zx:", static_cast<unsigned long long>(at + i), part.size());
            std::string body = req, answer;
            for (const char c : part) std::snprintf(req, sizeof req, "%02x", static_cast<u8>(c)), body += req;
            ok = ask(body, &answer, why);
            if (ok && answer != "OK") ok = refused(at + i, "written", why);
        }
        if (!held) go();
        return ok;
    }
    bool hold(std::string* why) override { return held_ = connect(why) && stop(why); }
    void go() override {
        std::string no;
        held_ = false;
        if (conn_.in >= 0 && !running_ && send(gdb_packet("c"), &no)) running_ = true;
    }

private:
    static constexpr u32 kMost = 512;  // bytes an access (a small server's packets are of a few hundred)

    bool refused(u64 at, const char* what, std::string* why) const {
        char b[80];
        std::snprintf(b, sizeof b, "the gdb server says 0x%llx cannot be %s", static_cast<unsigned long long>(at), what);
        *why = b;
        return false;
    }
    void drop() {
        if (conn_.out >= 0 && conn_.out != conn_.in) ::close(conn_.out);
        if (conn_.in >= 0) ::close(conn_.in);
        conn_ = {};
        came_.clear();
        running_ = held_ = false;
    }
    bool connect(std::string* why) {
        if (conn_.in >= 0) return true;
        conn_ = dial_ ? dial_(end_, why) : loopback_dial_tcp(end_, why);
        if (conn_.in < 0) {
            if (why->empty()) *why = "cannot reach " + end_.text();
            return false;
        }
        // (A server stops the processor for whoever attaches; "?" is answered once it has.)
        std::string answer;
        if (!ask("qSupported", &answer, why) || !ask("?", &answer, why)) return false;
        running_ = false;
        return true;
    }
    // The processor stopped, where it runs.
    bool stop(std::string* why) {
        if (!running_) return true;
        if (!send("\x03", why)) return false;
        std::string answer;
        do {
            if (!packet(&answer, why, kAnswerMs)) return false;
            if (!answer.empty() && (answer[0] == 'W' || answer[0] == 'X')) return *why = "the program the gdb server has ended", drop(), false;
        } while (answer.empty() || (answer[0] != 'T' && answer[0] != 'S'));  // (O...: what it prints)
        running_ = false;
        return true;
    }
    bool ask(std::string_view body, std::string* answer, std::string* why) {
        if (!send(gdb_packet(body), why)) return false;
        do {
            if (!packet(answer, why, kAnswerMs)) return false;
            // (Said late, that it had stopped, or what the program prints: no answer to this.)
        } while ((body[0] == 'm' || body[0] == 'M') && !answer->empty() && *answer != "OK" && std::strchr("TSO", (*answer)[0]));
        return true;
    }
    bool send(std::string_view bytes, std::string* why) {
        const int fd = conn_.out >= 0 ? conn_.out : conn_.in;
        const u64 until = now_ns() + static_cast<u64>(kAnswerMs) * 1'000'000;
        while (!bytes.empty()) {
            const ssize_t n = ::write(fd, bytes.data(), bytes.size());
            if (n > 0) {
                bytes.remove_prefix(static_cast<size_t>(n));
                continue;
            }
            pollfd p{fd, POLLOUT, 0};
            if ((n < 0 && errno != EAGAIN && errno != EINTR) || now_ns() > until) return *why = "the gdb server closed the connection", drop(), false;
            ::poll(&p, 1, 50);
        }
        return true;
    }
    // The next packet, acknowledged.
    bool packet(std::string* body, std::string* why, int ms) {
        const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;
        while (!gdb_packet_next(&came_, body)) {
            const u64 now = now_ns();
            pollfd p{conn_.in, POLLIN, 0};
            if (now >= until || ::poll(&p, 1, static_cast<int>((until - now) / 1'000'000) + 1) == 0) {
                if (now_ns() < until) continue;
                return *why = "the gdb server took too long to answer", drop(), false;
            }
            char b[4096];
            const ssize_t n = ::read(conn_.in, b, sizeof b);
            if (n > 0) came_.append(b, static_cast<size_t>(n));
            else if (n == 0 || (errno != EAGAIN && errno != EINTR)) return *why = "the gdb server closed the connection", drop(), false;
        }
        return send("+", why);
    }

    LoopbackEnd end_;
    LoopbackDial dial_;
    LoopbackConn conn_;
    std::string came_;
    bool running_ = false, held_ = false;
};

// The tools that serve a board's memory, a row each: started attached to
// what runs, neither reset nor left halted.
struct ServerTool {
    std::string_view preset, kind, tool;
    std::string (*command)(const Board& b, const std::string& port, std::string* why);
};
const ServerTool kServers[] = {
    {"openocd", "openocd", "openocd",
     [](const Board& b, const std::string& port, std::string* why) {
         const std::string start = openocd_start(b);
         if (start.empty()) return *why = "OpenOCD needs the probe's interface and the chip's target script (flash.interface, flash.target)", std::string();
         return board_run_of("openocd openocd-esp32", "openocd") + " -c 'gdb_port disabled' -c 'telnet_port disabled' -c 'tcl_port " + port + "'" + start;
     }},
    {"esp", "openocd", "openocd-esp32",
     [](const Board& b, const std::string& port, std::string* why) {
         const std::string start = openocd_start(b);
         if (start.empty()) return *why = "OpenOCD needs the board's chip, or flash.interface and flash.target", std::string();
         return board_run_of("openocd-esp32 openocd", "openocd-esp32") + " -c 'gdb_port disabled' -c 'telnet_port disabled' -c 'tcl_port " + port + "'" + start;
     }},
    {"probe-rs", "gdb", "probe-rs",
     [](const Board& b, const std::string& port, std::string* why) {
         if (b.chip.empty()) return *why = "probe-rs needs the board's chip", std::string();
         return board_run_of("probe-rs", "probe-rs") + " gdb" + probe_rs_options(b) + " --non-interactive --gdb-connection-string 127.0.0.1:" + port;
     }},
    {"pyocd", "gdb", "pyocd",
     [](const Board& b, const std::string& port, std::string* why) {
         if (b.chip.empty()) return *why = "pyOCD needs the board's chip (its target type)", std::string();
         return board_run_of("pyocd", "pyocd") + " gdbserver" + pyocd_options(b) + " -M attach --persist -p " + port + " -T 0";
     }},
    {"jlink", "gdb", "JLinkGDBServerCLExe",
     [](const Board& b, const std::string& port, std::string* why) {
         const std::string device = b.flash_device.empty() ? b.chip : b.flash_device;
         if (device.empty()) return *why = "The J-Link GDB Server needs the board's chip (its device), or flash.device", std::string();
         return board_run_of("JLinkGDBServerCLExe JLinkGDBServer", "JLinkGDBServerCLExe") + " -device " + sh_word(device) + " -if SWD -speed 4000 -nohalt -noir -nogui -port " + port +
                (b.probe.empty() ? std::string() : " -select " + sh_word("USB=" + b.probe));
     }},
};

}  // namespace

std::unique_ptr<ProbeMemory> probe_memory(std::string_view kind, LoopbackEnd end, bool big, LoopbackDial dial) {
    if (kind == "openocd") return std::make_unique<OpenOcdMemory>(std::move(end), big, std::move(dial));
    return std::make_unique<GdbMemory>(std::move(end), std::move(dial));
}

ProbeServer probe_server(const Board& b, const std::string& preset, u16 free_port) {
    ProbeServer s;
    s.port = free_port;
    if (preset == "qemu" || preset == "renode") {  // (the simulator runs already, with its gdb port open)
        s.kind = "gdb";
        s.port = static_cast<u16>(std::atoi(!b.debug_port.empty() ? b.debug_port.c_str() : preset == "qemu" ? "1234" : "3333"));
        return s;
    }
    for (const ServerTool& t : kServers) {
        if (t.preset != preset) continue;
        s.kind = t.kind, s.tool = t.tool;
        s.command = t.command(b, std::to_string(free_port), &s.why);
        // (The tool in the shell's place, so that it is what ends when it is told to.)
        if (const size_t i = s.command.find("; \"$S\""); i != std::string::npos) s.command.insert(i + 2, "exec ");
        if (s.why.empty()) s.command = board_prelude(b) + s.command;
        return s;
    }
    s.why = (preset.empty() ? std::string("Nothing says which tool the board's probe is reached with (board.debug)") : "blit does not start a server for the " + preset + " preset") +
            ": start one, and say where it is (\"link\": \"gdb:127.0.0.1:3333\", or openocd: and its Tcl port)";
    return s;
}

bool probe_server_named(std::string_view text, std::string* kind, LoopbackEnd* end) {
    const size_t colon = text.find(':');
    if (colon == std::string_view::npos) return false;
    *kind = text.substr(0, colon);
    if (*kind != "gdb" && *kind != "openocd") return false;
    std::string_view at = text.substr(colon + 1);
    *end = {};
    if (const size_t c = at.rfind(':'); c != std::string_view::npos) {
        if (const std::string host(at.substr(0, c)); !host.empty() && host != "localhost") end->host = host;
        at.remove_prefix(c + 1);
    }
    const long port = std::strtol(std::string(at).c_str(), nullptr, 10);
    if (port < 1 || port > 65535 || at.find_first_not_of("0123456789") != std::string_view::npos) return false;
    end->port = static_cast<u16>(port);
    return true;
}

std::string gdb_packet(std::string_view body) {
    unsigned sum = 0;
    for (const char c : body) sum += static_cast<u8>(c);
    char b[8];
    std::snprintf(b, sizeof b, "#%02x", sum & 255);
    return "$" + std::string(body) + b;
}

bool gdb_packet_next(std::string* came, std::string* body) {
    const size_t from = came->find('$');
    if (from == std::string::npos) return came->clear(), false;
    const size_t hash = came->find('#', from);
    if (hash == std::string::npos || hash + 2 >= came->size()) return came->erase(0, from), false;
    // (Escapes, and runs: "0* " is 0 four times.)
    body->clear();
    for (size_t i = from + 1; i < hash; ++i) {
        const char c = (*came)[i];
        if (c == '}' && i + 1 < hash) *body += static_cast<char>((*came)[++i] ^ 0x20);
        else if (c == '*' && i + 1 < hash && !body->empty()) body->append(static_cast<size_t>(std::max(0, (*came)[++i] - 29)), body->back());
        else *body += c;
    }
    came->erase(0, hash + 3);
    return true;
}

}  // namespace blit
