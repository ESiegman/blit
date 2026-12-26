// AMD's RGP profiles (rgpfile.hpp, sqtt.hpp) as traces: a frame whose every
// token is known (tests/graphics/rgp.py), real ones of three generations of
// GPU, ones whose waves aren't read, and all of them cut short and damaged.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "rgpfile.hpp"
#include "sqtt.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

using namespace blit;

static int failed = 0;
static std::string dir;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    if (++failed < 60) std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.substr(0, 3000).c_str(), got.substr(0, 3000).c_str());
}
static void check(const std::string& what, bool got) { check(what, got ? "true" : "false", "true"); }
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.contains(part)) return;
    if (++failed < 60) std::printf("FAIL: %s: no \"%s\" in\n%s\n", what.c_str(), part.c_str(), text.substr(0, 4000).c_str());
}

static std::string bytes(const std::string& name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// A track's spans, "from-to name (detail)" each.
static std::string track(const TraceIndex& t, const std::string& name, bool details = true) {
    std::string s;
    for (u32 i = 0; i < t.tracks().size(); ++i) {
        if (t.tracks()[i].name != name) continue;
        for (const TraceSpan& p : t.spans())
            if (p.track == i) s += std::to_string(t.start() + p.t0) + "-" + std::to_string(t.start() + p.t1) + " " + std::string(t.name_of(p.name)) + (details && p.detail ? " (" + std::string(t.detail_of(p.detail)) + ")" : "") + "\n";
        break;
    }
    return s;
}

// Text with each run of blanks as one.
static std::string close(const std::string& s) {
    std::string out;
    for (const char c : s)
        if (c != ' ' || !out.ends_with(' ')) out += c;
    return out;
}

static void frame() {
    TraceIndex t;
    TraceAbout a;
    std::string why;
    check("the frame read", read_rgp_trace(bytes("frame.rgp"), {}, &t, &a, &why));
    check("no reason", why, "");
    check("what it is", a.kind + "; " + a.gpu + "; " + a.program + "; " + a.unit, "AMD RGP profile; NAVI31, gfx11; Vulkan frame; clocks");
    check("the passes", track(t, "Passes"), "100-184 Shadow pass (the program's own group, 84 clocks (33.6 ns))\n100-184 Render pass (84 clocks (33.6 ns))\n");
    check("the draws", track(t, "Draws and dispatches"),
          "100-184 1 Draw indexed (Shadow map, 4 waves, 84 clocks (33.6 ns))\n224-424 2 Dispatch (8 \xC3\x97 8 \xC3\x97 1 groups, Blur, 6 waves, 200 clocks (80 ns))\n");
    check("the barrier", track(t, "Barriers"), "184-224 Barrier (waits for pixel work, colour cache written back, 2 layouts changed, 40 clocks (16 ns))\n");
    check("the pipelines", track(t, "Pipelines", false), "100-224 Shadow map\n224-424 Blur\n");
    check("the command buffer", track(t, "Command buffers", false), "100-424 Command buffer 7\n");
    check("a SIMD's waves", track(t, "WGP 0 SIMD 0"),
          "100-184 1 Draw indexed (wave slot 0, 84 clocks (33.6 ns), 5 instructions, waiting 92.9% of it)\n"
          "224-424 2 Dispatch (wave slot 0, 200 clocks (80 ns))\n224-424 2 Dispatch (wave slot 1, 200 clocks (80 ns))\n");
    check("the traced wave", track(t, "Wave 0, WGP 0 SIMD 0", false), "100-110 waiting for its first instruction\n110-111 scalar memory\n112-113 wait or hint\n113-162 waiting\n162-163 vector\n163-164 vector\n164-166 memory\n166-184 waiting after memory\n");
    a.waits = close(a.waits);
    has("the page", a.waits, "2 draws and dispatches ran as 10 waves");
    has("the waits by kind", a.waits, "| wait or hint | 2 | 2 |");
    has("the longest", a.waits, "| 2 Dispatch, 8 \xC3\x97 8 \xC3\x97 1 groups | Blur | 6 | 200 clocks (80 ns) |");
    has("the engines", a.waits, "| 0 | 6 | 4 | 5 |");
    has("the queues", a.waits, "| Compute queue 1 | Command buffers | 0.990 ms | 3.000 ms |");
    has("the counters", a.waits, "performance counters as well");
}

static void real(const std::string& name, const std::string& gpu, const std::string& unit, u64 waves) {
    TraceIndex t;
    TraceAbout a;
    std::string why;
    check(name + " read", read_rgp_trace(bytes(name), {}, &t, &a, &why));
    check(name + ": the GPU", a.gpu, gpu);
    check(name + ": the waves", std::to_string(a.spans), std::to_string(waves));
    check(name + ": nothing left unread", a.skipped == 0);
    check(name + ": the kernel", std::to_string(a.dispatches), "1");
    a.waits = close(a.waits);
    has(name + ": by its name", a.waits, "| 1 Dispatch");
    has(name + ": by its name", a.waits, "r_32_32_16_2 |");
    has(name + ": its instructions", a.waits, "| vector |");
    const auto& tr = t.tracks();
    check(name + ": its units", std::ranges::any_of(tr, [&](const TraceTrack& x) { return x.name.starts_with(unit + " "); }));
    check(name + ": its waves' own", std::ranges::any_of(tr, [&](const TraceTrack& x) { return x.name.starts_with("Wave "); }));
}

static void unread() {
    TraceIndex t;
    TraceAbout a;
    std::string why;
    check("only its queues", read_rgp_trace(bytes("queues.rgp"), {}, &t, &a, &why));
    check("in time, not clocks", a.unit, "");
    check("a queue", track(t, "Graphics queue 0"), "0-2500000 Command buffers\n2500000-2501000 Semaphore signalled\n3990000-3995000 Present\n");
    // A damaged file's times, past what 64 bits hold in ns (one tick a second, a stretch of 2^63 of them): a hundred years at most.
    std::string far = bytes("queues.rgp");
    const auto set = [&far](size_t at, u64 v) { std::memcpy(far.data() + at, &v, sizeof v); };
    for (size_t at = static_cast<u8>(far[16]), size = 0; at + 16 <= far.size(); at += size) {
        u32 n = 0, skipped = 0;
        std::memcpy(&n, far.data() + at + 8, 4);
        size = n;
        std::memcpy(&skipped, far.data() + at + 20, 4);
        if (far[at] == 0) set(at + 424, 1);
        if (far[at] == 5) set(at + 32 + skipped + 48, u64{1} << 63);
    }
    TraceIndex l;
    TraceAbout m;
    check("times past any clock", read_rgp_trace(far, {}, &l, &m, &why));
    check("end somewhere", track(l, "Graphics queue 0"), "0-4000000000000000000 Command buffers\n250000000000000-250100000000000 Semaphore signalled\n399000000000000-399500000000000 Present\n");
    TraceIndex g;
    TraceAbout b;
    check("RDNA 2's: its queues", read_rgp_trace(bytes("gfx10.rgp"), {}, &g, &b, &why));
    has("and what isn't read", b.waits, "version 2.4 (gfx10, RDNA 1 and 2), whose waves blit does not read");
    check("not one", !read_rgp_trace("B00Q", {}, &g, &b, &why) && why.contains("not a Radeon GPU Profiler file"));
}

// Cut short anywhere, or with bytes changed: read or refused, never worse.
static void damaged() {
    for (const char* name : {"frame.rgp", "queues.rgp", "kernel-gfx9.rgp", "kernel-gfx12.rgp"}) {
        const std::string all = bytes(name);
        const size_t step = std::max<size_t>(1, all.size() / 150);
        u32 seed = 7;
        for (size_t i = 0; i < all.size(); i += step) {
            std::string cut = all.substr(0, i), odd = all;
            for (int k = 0; k < 6; ++k) {
                seed = seed * 1664525 + 1013904223;
                odd[(seed >> 8) % (k < 3 ? std::min<size_t>(odd.size(), 1500) : odd.size())] = static_cast<char>(seed);
            }
            for (const std::string& s : {cut, odd}) {
                TraceIndex t;
                TraceAbout a;
                std::string why;
                if (!read_rgp_trace(s, {}, &t, &a, &why)) check("a reason", !why.empty());
            }
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    dir = argv[1];
    frame();
    real("kernel-gfx9.rgp", "MI350X, gfx9", "CU", 96);
    real("kernel-gfx11.rgp", "NAVI31, gfx11", "WGP", 512);
    real("kernel-gfx12.rgp", "NAVI48, gfx12", "WGP", 768);
    unread();
    damaged();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("RGP profiles: ok\n");
}
