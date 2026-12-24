#include "dumpserver.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace blit {

namespace {

constexpr std::string_view kHex = "0123456789abcdef";
constexpr size_t kMaxPacket = 0x4000;

std::string hex_bytes(std::string_view s) {
    std::string out;
    out.reserve(s.size() * 2);
    for (const char c : s) {
        out += kHex[static_cast<unsigned char>(c) >> 4];
        out += kHex[static_cast<unsigned char>(c) & 15];
    }
    return out;
}

// A hexadecimal number taken from the start of s.
bool number(std::string_view& s, u64* v) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *v, 16);
    if (r.ec != std::errc()) return false;
    s.remove_prefix(static_cast<size_t>(r.ptr - s.data()));
    return true;
}

std::string hex_number(u64 v) {
    char b[20];
    const auto r = std::to_chars(b, b + sizeof b, v, 16);
    return {b, r.ptr};
}

}  // namespace

DumpServer::DumpServer(std::shared_ptr<const DumpImage> dump, std::shared_ptr<const Elf> elf) : d_(std::move(dump)), elf_(std::move(elf)) {}

const DumpThread& DumpServer::chosen() const { return d_->threads[std::min(thread_, d_->threads.size() - 1)]; }

std::string DumpServer::reg(const DumpThread& t, u32 number) const {
    const u32 bytes = number >= d_->machine.narrow ? 4 : d_->machine.word;
    const auto it = t.regs.find(number);
    if (it == t.regs.end()) return std::string(bytes * 2, 'x');
    std::string s;
    for (u32 i = 0; i < bytes; ++i) s += static_cast<char>(it->second >> (8 * i));
    return hex_bytes(s);
}

std::string DumpServer::memory(u64 addr, u64 n) const {
    std::string out;
    n = std::min<u64>(n, (kMaxPacket - 16) / 2);
    while (out.size() < n) {
        const u64 at = addr + out.size();
        std::string more = d_->read(at, static_cast<size_t>(n - out.size()));
        if (more.empty() && elf_) {
            for (const ElfSection& s : elf_->sections()) {
                constexpr u64 kWrite = 1, kAlloc = 2;
                constexpr u32 kNoBits = 8;
                if (!(s.flags & kAlloc) || (s.flags & kWrite) || s.type == kNoBits || at < s.addr || at - s.addr >= s.size) continue;
                const std::string_view data = elf_->data(s);
                if (at - s.addr >= data.size()) continue;
                u64 most = n - out.size();
                // (Where the dump has the bytes after these, its own are given.)
                for (const DumpImage::Block& b : d_->memory)
                    if (b.addr > at) {
                        most = std::min(most, b.addr - at);
                        break;
                    }
                more = std::string(data.substr(static_cast<size_t>(at - s.addr), static_cast<size_t>(most)));
                break;
            }
        }
        if (more.empty()) break;
        out += more;
    }
    return out;
}

std::string DumpServer::answer(std::string_view p, bool* done) {
    *done = false;
    if (p.empty()) return {};
    char stop[40];
    auto stopped = [&]() -> std::string {
        std::snprintf(stop, sizeof stop, "T%02xthread:1;", static_cast<unsigned>(d_->signal));
        return stop;
    };
    if (p.starts_with("qSupported")) return "PacketSize=" + hex_number(kMaxPacket) + ";qXfer:features:read-";
    if (p == "qAttached") return "1";
    if (p == "qC") return "QC1";
    if (p == "qOffsets" || p.starts_with("qSymbol")) return p == "qOffsets" ? "" : "OK";
    if (p == "qfThreadInfo") {
        std::string s = "m";
        for (size_t i = 0; i < d_->threads.size(); ++i) s += (i ? "," : "") + hex_number(thread_number(i));
        return s;
    }
    if (p == "qsThreadInfo") return "l";
    if (p.starts_with("qThreadExtraInfo,")) {
        p.remove_prefix(17);
        u64 n = 0;
        if (!number(p, &n) || n == 0 || n > d_->threads.size()) return "E01";
        const DumpThread& t = d_->threads[static_cast<size_t>(n - 1)];
        const std::string words = (t.name.empty() ? std::string() : t.name + ", ") + t.state + (t.id ? ", priority " + std::to_string(t.priority) : std::string());
        return hex_bytes(words);
    }
    switch (p[0]) {
        case '?': return stopped();
        // Nothing runs in a dump: a step or a continue is where it was.
        case 'c':
        case 's':
        case 'C':
        case 'S': return stopped();
        case 'D': *done = true; return "OK";
        case 'k': *done = true; return {};
        case 'H': {
            p.remove_prefix(std::min<size_t>(2, p.size()));
            u64 n = 0;
            if (p.starts_with("-") || !number(p, &n) || n == 0) return "OK";  // (all, any)
            if (n > d_->threads.size()) return "E01";
            thread_ = static_cast<size_t>(n - 1);
            return "OK";
        }
        case 'T': {
            p.remove_prefix(1);
            u64 n = 0;
            return number(p, &n) && n >= 1 && n <= d_->threads.size() ? "OK" : "E01";
        }
        case 'g': {
            std::string s;
            for (u32 i = 0; i < d_->machine.count; ++i) s += reg(chosen(), i);
            return s;
        }
        case 'p': {
            p.remove_prefix(1);
            u64 n = 0;
            if (!number(p, &n)) return "E01";
            return reg(chosen(), static_cast<u32>(n));
        }
        case 'm': {
            p.remove_prefix(1);
            u64 addr = 0, n = 0;
            if (!number(p, &addr) || !p.starts_with(",")) return "E01";
            p.remove_prefix(1);
            if (!number(p, &n)) return "E01";
            const std::string s = memory(addr, n);
            return s.empty() && n ? "E01" : hex_bytes(s);
        }
        case 'M':
        case 'X':
        case 'G':
        case 'P': return "E01";  // (a dump is not written)
        default: return {};
    }
}

int dump_serve(DumpServer& s, int in, int out) {
    auto send = [&](std::string_view text) {
        while (!text.empty()) {
            const auto n = ::write(out, text.data(), static_cast<unsigned>(text.size()));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            text.remove_prefix(static_cast<size_t>(n));
        }
        return true;
    };
    std::string packet, last;
    enum { kOut, kIn, kSum1, kSum2 } at = kOut;
    char buf[4096];
    while (true) {
        const auto n = ::read(in, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        for (long i = 0; i < static_cast<long>(n); ++i) {
            const char c = buf[i];
            if (at == kOut) {
                if (c == '$') at = kIn, packet.clear();
                else if (c == '-' && !send(last)) return 0;  // (asked for again)
                else if (c == '\x03' && !send("+")) return 0;
            } else if (at == kIn) {
                if (c == '#') at = kSum1;
                else if (packet.size() < 2 * kMaxPacket) packet += c;
            } else if (at == kSum1) {
                at = kSum2;
            } else {
                at = kOut;
                bool done = false;
                const std::string a = s.answer(packet, &done);
                unsigned sum = 0;
                for (const char x : a) sum += static_cast<unsigned char>(x);
                last = "$" + a + "#" + kHex[(sum >> 4) & 15] + kHex[sum & 15];
                // (gdb has the last word of a session that it ends, and then
                // closes the pipe: read to there.)
                if (!send("+" + last)) return 0;
            }
        }
    }
}

int dump_server_main(const std::string& dump, const std::string& elf) {
    std::string why;
    std::shared_ptr<const Elf> e;
    if (!elf.empty() && !(e = Elf::read_file(elf, &why))) {
        std::fprintf(stderr, "blit: %s: %s\n", elf.c_str(), why.c_str());
        return 1;
    }
    std::ifstream f(dump, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(f), {}};
    const std::shared_ptr<const DumpImage> d = dump_read(bytes, e.get(), &why);
    if (d && e) why = dump_mismatch(*d, *e);
    if (!d || (e && e->machine() != d->machine.elf)) {
        std::fprintf(stderr, "blit: %s: %s\n", dump.c_str(), why.c_str());
        return 1;
    }
    DumpServer s(d, e);
#if defined(_WIN32)
    return dump_serve(s, _fileno(stdin), _fileno(stdout));
#else
    return dump_serve(s, STDIN_FILENO, STDOUT_FILENO);
#endif
}

}  // namespace blit
