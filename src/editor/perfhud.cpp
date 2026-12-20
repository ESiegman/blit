#include "perfhud.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace blit::perf {

bool g_on = false;

namespace {

u64 (*g_clock)() = nullptr;
u64 clock_now() { return g_clock ? g_clock() : now_ns(); }

// The frame under way: each subsystem's time so far, the one timed now and
// since when.
u64 g_acc[kCount];
Sys g_cur = kOther;
u64 g_start = 0;

// The frames kept (a ring: g_head the next to write), each subsystem's ms
// and the frame's whole, and when each ended (for frames a second).
float g_sys[kCount][kFrames];
float g_total[kFrames];
u64 g_ended[kFrames];
u32 g_head = 0, g_kept = 0;

// What a crash report says: atomics a signal handler may read.
std::atomic<u64> g_frame_ns{0}, g_frames{0}, g_resident{0}, g_peak{0};

struct Entry {
    std::atomic<u64> ns{0};
    char text[kWords];
};
Entry g_ring[kRing];
std::atomic<u32> g_noted{0};

u32 slot_of(u32 i) { return (g_head + kFrames - g_kept + i) % kFrames; }

}  // namespace

const char* sys_name(Sys s) {
    switch (s) {
    case kInput: return "input";
    case kTerminals: return "terminals";
    case kLsp: return "language servers";
    case kLua: return "Lua";
    case kFiles: return "files and git";
    case kLayout: return "layout";
    case kText: return "text to cells";
    case kGlyphs: return "glyphs";
    case kRender: return "GPU submit";
    case kOther: return "other";
    case kWait: return "display wait";
    case kIdle: return "idle";
    case kCount: break;
    }
    return "?";
}

void set_on(bool yes) {
    if (yes == g_on) return;
    g_on = yes;
    std::memset(g_acc, 0, sizeof g_acc);
    g_cur = kOther;
    g_start = clock_now();
    g_head = g_kept = 0;
}

void set_clock(u64 (*clock)()) { g_clock = clock; }

void Scope::enter(Sys s) {
    const u64 now = clock_now();
    g_acc[g_cur] += now - std::min(now, g_start);
    prev_ = g_cur;
    g_cur = s;
    g_start = now;
    armed_ = true;
}

void Scope::leave() {
    const u64 now = clock_now();
    g_acc[g_cur] += now - std::min(now, g_start);
    g_cur = prev_;
    g_start = now;
}

void move(Sys from, Sys to, u64 ns) {
    if (!g_on) return;
    ns = std::min(ns, g_acc[from]);
    g_acc[from] -= ns;
    g_acc[to] += ns;
}

void charge(Sys s, u64 ns) {
    if (g_on) g_acc[s] += ns;
}

void frame_end() {
    if (!g_on) return;
    const u64 now = clock_now();
    g_acc[g_cur] += now - std::min(now, g_start);
    g_start = now;
    double total = 0;
    for (int s = 0; s < kCount; ++s) {
        const double ms = static_cast<double>(g_acc[s]) * 1e-6;
        g_sys[s][g_head] = static_cast<float>(ms);
        if (s < kWork) total += ms;
        g_acc[s] = 0;
    }
    g_total[g_head] = static_cast<float>(total);
    g_ended[g_head] = now;
    g_head = (g_head + 1) % kFrames;
    g_kept = std::min(g_kept + 1, kFrames);
}

Stats stats_of(const float* v, u32 n, float* scratch) {
    Stats st;
    st.frames = n;
    if (!n) return st;
    double sum = 0;
    float most = v[0];
    for (u32 i = 0; i < n; ++i) {
        sum += v[i];
        most = std::max(most, v[i]);
        scratch[i] = v[i];
    }
    st.last = v[n - 1];
    st.avg = sum / n;
    st.max = most;
    // (The nearest rank: the ceil(0.99 n)-th smallest.)
    const u32 rank = static_cast<u32>((static_cast<u64>(n) * 99 + 99) / 100);
    std::nth_element(scratch, scratch + (rank - 1), scratch + n);
    st.p99 = scratch[rank - 1];
    return st;
}

Stats frame_stats() {
    float v[kFrames], scratch[kFrames];
    for (u32 i = 0; i < g_kept; ++i) v[i] = g_total[slot_of(i)];
    return stats_of(v, g_kept, scratch);
}

double sys_last(Sys s) { return g_kept ? g_sys[s][slot_of(g_kept - 1)] : 0; }

double sys_avg(Sys s) {
    if (!g_kept) return 0;
    double sum = 0;
    for (u32 i = 0; i < g_kept; ++i) sum += g_sys[s][slot_of(i)];
    return sum / g_kept;
}

u32 frame_count() { return g_kept; }
double frame_ms(u32 i) { return i < g_kept ? g_total[slot_of(i)] : 0; }

u32 fps() {
    if (!g_kept) return 0;
    const u64 now = clock_now();
    u32 n = 0;
    for (u32 i = g_kept; i-- > 0;) {
        if (now - std::min(now, g_ended[slot_of(i)]) > 1'000'000'000ull) break;
        ++n;
    }
    return n;
}

void note_frame(u64 frame_ns) {
    g_frame_ns.store(frame_ns, std::memory_order_relaxed);
    g_frames.fetch_add(1, std::memory_order_relaxed);
}

void note_memory(u64 resident, u64 peak) {
    g_resident.store(resident, std::memory_order_relaxed);
    g_peak.store(peak, std::memory_order_relaxed);
}

void note_command(std::string_view what) {
    const u32 n = g_noted.load(std::memory_order_relaxed);
    Entry& e = g_ring[n % kRing];
    const size_t len = std::min<size_t>(what.size(), kWords - 1);
    for (size_t i = 0; i < len; ++i) {
        const char c = what[i];
        e.text[i] = static_cast<unsigned char>(c) < 0x20 || c == 0x7F ? ' ' : c;
    }
    e.text[len] = 0;
    e.ns.store(now_ns(), std::memory_order_relaxed);
    g_noted.store(n + 1, std::memory_order_release);  // (a crash reads up to here: the slot is whole)
}

u32 ring_noted() { return g_noted.load(std::memory_order_acquire); }
u32 ring_kept() { return std::min(ring_noted(), kRing); }

bool ring_at(u32 i, u64* ns, std::string_view* text) {
    const u32 n = ring_noted(), kept = std::min(n, kRing);
    if (i >= kept) return false;
    const Entry& e = g_ring[(n - kept + i) % kRing];
    if (ns) *ns = e.ns.load(std::memory_order_relaxed);
    if (text) *text = std::string_view(e.text, ::strnlen(e.text, kWords));
    return true;
}

void ring_clear() { g_noted.store(0, std::memory_order_release); }

#if !defined(_WIN32)

namespace {

// Writing without allocating (as crash.cpp's handler does).
void put(int fd, const char* s, size_t n) {
    while (n) {
        const ssize_t k = ::write(fd, s, n);
        if (k <= 0) return;
        s += k, n -= static_cast<size_t>(k);
    }
}
void put(int fd, const char* s) { put(fd, s, ::strnlen(s, 4096)); }
void put_u(int fd, u64 v) {
    char b[24];
    int n = 0;
    do b[sizeof b - 1 - n++] = static_cast<char>('0' + v % 10), v /= 10;
    while (v);
    put(fd, b + sizeof b - n, static_cast<size_t>(n));
}

}  // namespace

void crash_write(int fd, u64 now) {
    if (const u64 f = g_frames.load(std::memory_order_relaxed)) {
        put(fd, "frame_us ");
        put_u(fd, g_frame_ns.load(std::memory_order_relaxed) / 1000);
        put(fd, "\nframes ");
        put_u(fd, f);
        put(fd, "\n");
    }
    if (const u64 r = g_resident.load(std::memory_order_relaxed)) {
        put(fd, "resident ");
        put_u(fd, r);
        put(fd, "\npeak ");
        put_u(fd, g_peak.load(std::memory_order_relaxed));
        put(fd, "\n");
    }
    const u32 n = g_noted.load(std::memory_order_acquire), kept = std::min(n, kRing);
    for (u32 i = 0; i < kept; ++i) {
        const Entry& e = g_ring[(n - kept + i) % kRing];
        const u64 at = e.ns.load(std::memory_order_relaxed);
        put(fd, "cmd ");
        put_u(fd, (now - std::min(now, at)) / 1'000'000);
        put(fd, " ");
        put(fd, e.text, ::strnlen(e.text, kWords));
        put(fd, "\n");
    }
}

#else

void crash_write(int, u64) {}

#endif

}  // namespace blit::perf
