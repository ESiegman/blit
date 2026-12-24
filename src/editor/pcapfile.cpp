// Network capture files, pcap and pcapng (pcapfile.hpp).
#include "pcapfile.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>

namespace blit {

namespace {

constexpr u32 kMostPacket = 128u << 20;  // a packet said to be longer than this is no packet: the file is damaged
constexpr u32 kNgSection = 0x0A0D0D0A, kNgInterface = 1, kNgOldPacket = 2, kNgSimple = 3, kNgPacket = 6;
constexpr u32 kNgOrder = 0x1A2B3C4D;

template <typename T>
T get(std::string_view s, size_t at, bool swap) {
    T v{};
    if (at + sizeof v <= s.size()) std::memcpy(&v, s.data() + at, sizeof v);
    return swap ? std::byteswap(v) : v;
}

i64 to_ns(u64 ticks, const PcapInterface& f) {
    const u64 s = ticks / f.units, part = ticks % f.units;
    // (A clock finer than 10 GHz: its last digits are of no use here.)
    const u64 ns = f.units <= 10'000'000'000ull ? part * 1'000'000'000ull / f.units
                                                : static_cast<u64>(static_cast<long double>(part) * 1e9L / static_cast<long double>(f.units));
    // (A time past 2262 is no time, but must not overflow.)
    constexpr i64 kMost = std::numeric_limits<i64>::max() / 1'000'000'000 - 1;
    const i64 whole = std::clamp<i64>(static_cast<i64>(std::min<u64>(s, static_cast<u64>(kMost))) + std::clamp<i64>(f.offset_s, -kMost, kMost), -kMost, kMost);
    return whole * 1'000'000'000 + static_cast<i64>(ns);
}

// A pcapng block's options, each to `each` until it says to stop.
template <typename F>
void options(std::string_view s, bool swap, F each) {
    while (s.size() >= 4) {
        const u16 code = get<u16>(s, 0, swap), n = get<u16>(s, 2, swap);
        if (!code || 4u + n > s.size()) return;
        each(code, s.substr(4, n));
        s.remove_prefix(std::min<size_t>(s.size(), 4 + ((n + 3u) & ~3u)));
    }
}

struct Magic {
    u32 value;
    u64 units;
    u32 record;  // the header before each packet
};
constexpr Magic kMagics[] = {
    {0xA1B2C3D4, 1'000'000, 16},
    {0xA1B23C4D, 1'000'000'000, 16},
    {0xA1B2CD34, 1'000'000, 24},  // (the "modified" one some old Linux systems wrote)
};
const Magic* magic_of(u32 v) {
    for (const Magic& m : kMagics)
        if (m.value == v) return &m;
    return nullptr;
}

std::string at_byte(u64 at) { return "at byte " + std::to_string(at); }

}  // namespace

const char* pcap_link_name(u32 link) {
    switch (link) {
        case 0: return "BSD loopback";
        case 1: return "Ethernet";
        case 12: case 14: case 101: return "raw IP";
        case 108: return "OpenBSD loopback";
        case 113: return "Linux cooked capture";
        case 227: return "SocketCAN";
        case 228: return "raw IPv4";
        case 229: return "raw IPv6";
        case 276: return "Linux cooked capture v2";
        default: return "";
    }
}

PcapFile::~PcapFile() {
    if (fd_ >= 0) ::close(fd_);
}

bool PcapFile::is_capture(std::string_view head) {
    if (head.size() < 12) return false;
    const u32 v = get<u32>(head, 0, false);
    if (magic_of(v) || magic_of(std::byteswap(v))) return true;
    const u32 order = get<u32>(head, 8, false);
    return v == kNgSection && (order == kNgOrder || std::byteswap(order) == kNgOrder);
}

std::shared_ptr<PcapFile> PcapFile::open(const std::string& path, std::string* why) {
    std::shared_ptr<PcapFile> f(new PcapFile);
    f->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (f->fd_ < 0 || ::fstat(f->fd_, &st) != 0) return *why = std::string("it cannot be read: ") + std::strerror(errno), nullptr;
    f->size_ = static_cast<u64>(std::max<i64>(0, st.st_size));
    if (!f->head(why)) return nullptr;
    return f;
}

std::shared_ptr<PcapFile> PcapFile::from_bytes(std::string bytes, std::string* why) {
    std::shared_ptr<PcapFile> f(new PcapFile);
    f->owned_ = std::move(bytes);
    f->size_ = f->owned_.size();
    if (!f->head(why)) return nullptr;
    return f;
}

bool PcapFile::head(std::string* why) {
    PcapWindow w(4096);
    const std::string_view h = read(0, 24, w);
    if (!is_capture(h)) return *why = size_ ? "it is no packet capture (neither pcap nor pcapng)" : "it is empty", false;
    ng_ = get<u32>(h, 0, false) == kNgSection;
    if (!ng_) {
        if (h.size() < 24) return *why = "it ends inside its first header", false;
        PcapInterface f;
        const u32 v = get<u32>(h, 0, false);
        f.swap = !magic_of(v);
        const Magic& m = *magic_of(f.swap ? std::byteswap(v) : v);
        f.units = m.units, record_ = m.record;
        f.link = get<u32>(h, 20, f.swap) & 0xFFFF;  // (above it, the length of a checksum kept after each frame)
        interfaces_.push_back(std::move(f));
        first_ = 24;
    }
    // Room for as many packets as the file could hold.
    blocks_.resize(static_cast<size_t>(size_ / 12 / kBlock + 1));
    return true;
}

std::string_view PcapFile::read(u64 at, size_t n, PcapWindow& w) const {
    if (at >= size_) return {};
    n = static_cast<size_t>(std::min<u64>(n, size_ - at));
    if (fd_ < 0) return std::string_view(owned_).substr(static_cast<size_t>(at), n);
    if (at < w.at || at + n > w.at + w.held.size()) {
        const size_t want = static_cast<size_t>(std::min<u64>(std::max(n, w.ahead), size_ - at));
        w.at = at;
        w.held.resize(want);
        size_t got = 0;
        while (got < want) {
            const ssize_t r = ::pread(fd_, w.held.data() + got, want - got, static_cast<off_t>(at + got));
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;  // (made shorter since, or the disk gone)
            got += static_cast<size_t>(r);
        }
        w.held.resize(got);
    }
    const std::string_view held(w.held);
    return held.substr(std::min(held.size(), static_cast<size_t>(at - w.at)), n);
}

double PcapFile::progress() const { return indexed() ? 1 : size_ ? static_cast<double>(done_.load(std::memory_order_relaxed)) / static_cast<double>(size_) : 1; }

std::string PcapFile::trouble() const {
    const std::lock_guard lock(mu_);
    return trouble_;
}

std::string PcapFile::kind() const { return ng_ ? "pcapng" : "pcap"; }

std::vector<PcapInterface> PcapFile::interfaces() const {
    const std::lock_guard lock(mu_);
    return interfaces_;
}

void PcapFile::stop_at(std::string why) {
    const std::lock_guard lock(mu_);
    trouble_ = std::move(why);
}

void PcapFile::add(u64 at, u32 interface, i64 ns, bool timed) {
    const u64 i = count_.load(std::memory_order_relaxed);
    std::unique_ptr<u64[]>& block = blocks_[static_cast<size_t>(i / kBlock)];
    if (!block) block = std::make_unique_for_overwrite<u64[]>(kBlock);
    block[i % kBlock] = at | static_cast<u64>(interface) << kPlaceBits;
    if (!timed) ns = std::numeric_limits<i64>::min();
    if (i % kTimes == 0) {
        const std::lock_guard lock(mu_);
        latest_.push_back(latest_.empty() ? ns : std::max(ns, latest_.back()));
    } else if (ns > latest_.back()) {  // (only this thread writes it)
        const std::lock_guard lock(mu_);
        latest_.back() = ns;
    }
    count_.store(i + 1, std::memory_order_release);
}

bool PcapFile::index(std::stop_token stop, const std::function<void()>& more) {
    const bool whole = ng_ ? index_ng(stop, more) : index_pcap(stop, more);
    if (whole) indexed_.store(true, std::memory_order_release);
    return whole;
}

namespace {

// How far a worker has got, told now and then.
struct Pace {
    const std::stop_token& stop;
    const std::function<void()>& more;
    std::atomic<u64>& done;
    u64 told = now_ns();
    u32 n = 0;
    bool go_on(u64 at) {
        if (++n % 1024) return true;
        done.store(at, std::memory_order_relaxed);
        if (stop.stop_requested()) return false;
        if (const u64 now = now_ns(); now - told > 50'000'000) {
            told = now;
            if (more) more();
        }
        return true;
    }
};

}  // namespace

bool PcapFile::index_pcap(std::stop_token stop, const std::function<void()>& more) {
    PcapWindow w(4 << 20);
    const PcapInterface f = interfaces_[0];
    Pace pace{stop, more, done_};
    for (u64 at = first_; at < size_;) {
        if (!pace.go_on(at)) return false;
        const std::string_view h = read(at, record_, w);
        const std::string next = "packet " + std::to_string(count() + 1);
        if (h.size() < record_) return stop_at("The file ends inside " + next + "'s header"), true;
        const u32 held = get<u32>(h, 8, f.swap);
        if (held > kMostPacket) return stop_at("Damaged " + at_byte(at) + ": " + next + " would be " + std::to_string(held) + " bytes"), true;
        if (at + record_ + held > size_) return stop_at("The file ends inside " + next), true;
        add(at, 0, to_ns(static_cast<u64>(get<u32>(h, 0, f.swap)) * f.units + get<u32>(h, 4, f.swap), f), true);
        at += record_ + held;
    }
    return true;
}

bool PcapFile::index_ng(std::stop_token stop, const std::function<void()>& more) {
    PcapWindow w(4 << 20);
    Pace pace{stop, more, done_};
    bool swap = false;
    size_t base = 0;  // (the section's first interface)
    std::vector<PcapInterface> all;
    for (u64 at = 0; at < size_;) {
        if (!pace.go_on(at)) return false;
        std::string_view h = read(at, 28, w);
        if (h.size() < 12) return stop_at("The file ends inside a block's header"), true;
        const u32 raw = get<u32>(h, 0, false);
        if (raw == kNgSection) {
            const u32 order = get<u32>(h, 8, false);
            if (order != kNgOrder && std::byteswap(order) != kNgOrder) return stop_at("Damaged " + at_byte(at) + ": a section with no byte order"), true;
            swap = order != kNgOrder;
            base = all.size();
        }
        const u32 type = swap ? std::byteswap(raw) : raw, n = get<u32>(h, 4, swap);
        if (n < 12 || n % 4 || n > kMostPacket) return stop_at("Damaged " + at_byte(at) + ": a block of " + std::to_string(n) + " bytes"), true;
        if (at + n > size_) return stop_at(type == kNgPacket || type == kNgSimple || type == kNgOldPacket ? "The file ends inside packet " + std::to_string(count() + 1) : "The file ends inside a block"), true;
        if (type == kNgInterface) {
            const std::string b(read(at, n, w));
            PcapInterface f;
            f.link = get<u16>(b, 8, swap), f.swap = swap;
            if (n >= 20)
                options(std::string_view(b).substr(16, b.size() < 20 ? 0 : b.size() - 20), swap, [&](u16 code, std::string_view v) {
                    if (code == 2) f.name = std::string(v.substr(0, v.find('\0')));
                    if (code == 9 && !v.empty()) {
                        const u8 r = static_cast<u8>(v[0]);
                        f.units = 1;
                        if (r & 0x80) f.units <<= std::min(r & 0x7F, 63);
                        else
                            for (int i = 0; i < std::min<int>(r, 19); ++i) f.units *= 10;
                    }
                    if (code == 14 && v.size() >= 8) f.offset_s = get<i64>(v, 0, swap);
                });
            all.push_back(f);
            const std::lock_guard lock(mu_);
            interfaces_.push_back(std::move(f));
        } else if (type == kNgPacket || type == kNgOldPacket || type == kNgSimple) {
            const size_t i = base + (type == kNgPacket ? get<u32>(h, 8, swap) : type == kNgOldPacket ? get<u16>(h, 8, swap) : 0);
            if (i >= all.size() || i >= 1u << (64 - kPlaceBits)) return stop_at("Damaged " + at_byte(at) + ": packet " + std::to_string(count() + 1) + " is of an interface the file does not have"), true;
            const bool timed = type != kNgSimple;
            add(at, static_cast<u32>(i), timed ? to_ns(static_cast<u64>(get<u32>(h, 12, swap)) << 32 | get<u32>(h, 16, swap), all[i]) : 0, timed);
        }
        at += n;
    }
    return true;
}

bool PcapFile::interface(u32 i, PcapWindow& w) const {
    if (w.known == i) return true;
    const std::lock_guard lock(mu_);
    if (i >= interfaces_.size()) return false;
    w.known = i, w.interface = interfaces_[i];
    return true;
}

bool PcapFile::packet(u64 i, PcapWindow& w, PcapPacket* out) const {
    *out = {};
    if (i >= count()) return false;
    const u64 place = blocks_[static_cast<size_t>(i / kBlock)][i % kBlock];
    const u64 at = place & ((1ull << kPlaceBits) - 1);
    out->interface = static_cast<u32>(place >> kPlaceBits);
    if (!interface(out->interface, w)) return false;
    const PcapInterface& f = w.interface;
    out->link = f.link;
    if (!ng_) {
        std::string_view h = read(at, record_, w);
        if (h.size() < record_) return false;
        out->timed = true;
        out->ns = to_ns(static_cast<u64>(get<u32>(h, 0, f.swap)) * f.units + get<u32>(h, 4, f.swap), f);
        const u32 held = get<u32>(h, 8, f.swap);
        out->len = get<u32>(h, 12, f.swap);
        if (held > kMostPacket) return false;  // (another file's bytes now)
        h = read(at, record_ + held, w);
        out->bytes = h.substr(std::min<size_t>(h.size(), record_));
        out->len = std::max(out->len, static_cast<u32>(out->bytes.size()));
        return true;
    }
    std::string_view h = read(at, 28, w);
    if (h.size() < 16) return false;
    const u32 type = get<u32>(h, 0, f.swap), n = get<u32>(h, 4, f.swap);
    if (n < 16 || n > kMostPacket) return false;
    h = read(at, n, w);
    if (type == kNgSimple) {
        out->len = get<u32>(h, 8, f.swap);
        out->bytes = h.size() > 16 ? h.substr(12, std::min<size_t>(out->len, h.size() - 16)) : std::string_view();
        return true;
    }
    if (h.size() < 32 || (type != kNgPacket && type != kNgOldPacket)) return false;
    out->timed = true;
    out->ns = to_ns(static_cast<u64>(get<u32>(h, 12, f.swap)) << 32 | get<u32>(h, 16, f.swap), f);
    const u32 held = get<u32>(h, 20, f.swap);
    out->len = get<u32>(h, 24, f.swap);
    const std::string_view rest = h.substr(28, h.size() - 32);
    out->bytes = rest.substr(0, held);
    out->len = std::max(out->len, static_cast<u32>(out->bytes.size()));
    const size_t after = (static_cast<size_t>(held) + 3) & ~size_t{3};
    if (after < rest.size())
        options(rest.substr(after), f.swap, [&](u16 code, std::string_view v) {
            if (code == 1) out->comment += (out->comment.empty() ? "" : "\n") + std::string(v);
        });
    return true;
}

i64 PcapFile::at_time(i64 ns, PcapWindow& w) const {
    const u64 n = count();
    size_t run = 0, runs = 0;
    {
        const std::lock_guard lock(mu_);
        runs = latest_.size();
        run = static_cast<size_t>(std::ranges::lower_bound(latest_, ns) - latest_.begin());
        if (runs && latest_.back() == std::numeric_limits<i64>::min()) return -1;
    }
    if (!n || !runs) return -1;
    if (run >= runs) run = runs - 1;  // (after them all: the last timed one)
    i64 best = -1, first = -1;
    PcapPacket p;
    for (u64 i = run * kTimes; i < std::min<u64>(n, (run + 1) * kTimes); ++i) {
        if (!packet(i, w, &p) || !p.timed) continue;
        if (first < 0) first = static_cast<i64>(i);
        if (p.ns > ns) break;
        best = static_cast<i64>(i);
        if (p.ns == ns) break;
    }
    if (best >= 0) return best;
    // (The run's first is after it: the one before that run.)
    for (u64 i = run * kTimes; i-- > 0;)
        if (packet(i, w, &p) && p.timed) return static_cast<i64>(i);
    return first;
}

}  // namespace blit
