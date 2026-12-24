#include "probemem.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "gdblink.hpp"
#include "gdbpacket.hpp"
#include "livewatch.hpp"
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

class GdbMemory : public ProbeMemory {
public:
    GdbMemory(LoopbackEnd end, LoopbackDial dial) : link_(std::move(end), std::move(dial)) {}
    ~GdbMemory() override {
        // (Let go of: it runs on without this connection.)
        std::string no, answer;
        if (link_.open() && stop(&no) && link_.send(gdb_packet("D"), &no)) (void)link_.packet(&answer, &no, 300);
    }
    bool read(u64 at, u32 n, std::string* out, std::string* why) override {
        out->clear();
        const bool held = held_ && link_.open();
        if (!held && !hold(why)) return false;
        bool ok = true;
        while (ok && out->size() < n) {
            const u32 k = std::min<u32>(n - static_cast<u32>(out->size()), kMost);
            char req[64];
            std::snprintf(req, sizeof req, "m%llx,%x", static_cast<unsigned long long>(at + out->size()), k);
            std::string answer;
            ok = ask(req, &answer, why);
            if (!ok) break;
            std::string bytes;
            if (!gdb_unhex(answer, &bytes) || bytes.size() != k) {
                ok = refused(at + out->size(), "read", why);
                break;
            }
            *out += bytes;
        }
        if (!held) go();
        return ok;
    }
    bool write(u64 at, std::string_view bytes, std::string* why) override {
        const bool held = held_ && link_.open();
        if (!held && !hold(why)) return false;
        bool ok = true;
        for (size_t i = 0; ok && i < bytes.size(); i += kMost) {
            const std::string_view part = bytes.substr(i, kMost);
            char req[64];
            std::snprintf(req, sizeof req, "M%llx,%zx:", static_cast<unsigned long long>(at + i), part.size());
            std::string answer;
            ok = ask(req + gdb_hex(part), &answer, why);
            if (ok && answer != "OK") ok = refused(at + i, "written", why);
        }
        if (!held) go();
        return ok;
    }
    bool hold(std::string* why) override { return held_ = connect(why) && stop(why); }
    void go() override {
        std::string no;
        held_ = false;
        if (link_.open() && !running_ && link_.send(gdb_packet("c"), &no)) running_ = true;
    }

private:
    static constexpr u32 kMost = 512;  // bytes an access (a small server's packets are of a few hundred)

    bool refused(u64 at, const char* what, std::string* why) const {
        char b[80];
        std::snprintf(b, sizeof b, "the gdb server says 0x%llx cannot be %s", static_cast<unsigned long long>(at), what);
        *why = b;
        return false;
    }
    bool connect(std::string* why) {
        if (link_.open()) return true;
        running_ = false;
        if (!link_.dial(why)) return false;
        // (A server stops the processor for whoever attaches; "?" is answered once it has.)
        std::string answer;
        return ask("qSupported", &answer, why) && ask("?", &answer, why);
    }
    // The processor stopped, where it runs.
    bool stop(std::string* why) {
        if (!running_) return true;
        if (!link_.send("\x03", why)) return false;
        std::string answer;
        do {
            if (!link_.packet(&answer, why, kAnswerMs)) return false;
            if (!answer.empty() && (answer[0] == 'W' || answer[0] == 'X')) return *why = "the program the gdb server has ended", link_.drop(), false;
        } while (answer.empty() || (answer[0] != 'T' && answer[0] != 'S'));  // (O...: what it prints)
        running_ = false;
        return true;
    }
    bool ask(std::string_view body, std::string* answer, std::string* why) {
        if (!link_.send(gdb_packet(body), why)) return false;
        do {
            if (!link_.packet(answer, why, kAnswerMs)) return false;
            // (Said late, that it had stopped, or what the program prints: no answer to this.)
        } while ((body[0] == 'm' || body[0] == 'M') && !answer->empty() && *answer != "OK" && std::strchr("TSO", (*answer)[0]));
        return true;
    }

    GdbLink link_;
    bool running_ = false, held_ = false;
};

}  // namespace

std::unique_ptr<ProbeMemory> probe_memory(std::string_view kind, LoopbackEnd end, bool big, LoopbackDial dial) {
    if (kind == "openocd") return std::make_unique<OpenOcdMemory>(std::move(end), big, std::move(dial));
    return std::make_unique<GdbMemory>(std::move(end), std::move(dial));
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

}  // namespace blit
