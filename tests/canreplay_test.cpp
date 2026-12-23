// A CAN log sent onto a bus again (canreplay.hpp): the log read; each frame
// written within a millisecond of its time on two buses that only note when
// (one here, one behind the program that runs python-can, with a stand-in
// for it, tests/fake-can), and on a virtual SocketCAN interface where the
// machine has one called vcan0; other speeds, one at a time, paused, and
// what ends a replay early. Its argument: the tests' folder.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#ifdef __linux__
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/time.h>
#endif

#include "canreplay.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A bus that notes what is written to it, and when.
struct Heard {
    std::mutex mu;
    std::vector<std::pair<u64, std::string>> frames;
    size_t fail_at = ~size_t{0};
    std::string ids() {
        std::lock_guard l(mu);
        std::string out;
        for (const auto& [t, id] : frames) out += (out.empty() ? "" : " ") + id;
        return out;
    }
    size_t count() {
        std::lock_guard l(mu);
        return frames.size();
    }
};
struct NotingSink : CanSink {
    Heard& h;
    explicit NotingSink(Heard& heard) : h(heard) {}
    bool send(const CanFrame& f, std::string* why) override {
        std::lock_guard l(h.mu);
        if (h.frames.size() == h.fail_at) return *why = "unplugged", false;
        h.frames.emplace_back(now_ns(), can_id_text(f.id, f.extended));
        return true;
    }
};

static CanPlaySpec onto(Heard& h, const CanLog& log) {
    CanPlaySpec s;
    s.frames = std::make_shared<const std::vector<CanFrame>>(log.frames);
    s.open = [&h](const std::function<bool()>&, std::string*) { return std::make_unique<NotingSink>(h); };
    return s;
}

static bool until(const std::function<bool()>& yes) {
    for (int i = 0; i < 10000; ++i) {
        if (yes()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
static CanPlayer::Look ended(const CanPlayer& p) {
    until([&] { return p.look().over(); });
    return p.look();
}

// Gaps of a bus: bursts, 0.3 ms to 23 ms apart, about 0.6 s of them.
static std::string log_text(int frames) {
    std::string out;
    double t = 1700000000.25;
    for (int i = 0; i < frames; ++i) {
        char b[64];
        std::snprintf(b, sizeof b, "(%.6f) can0 %03X#%02X\n", t, 0x100 + i, i & 255);
        out += b;
        t += i % 10 == 9 ? 0.0231 : i % 3 == 0 ? 0.0003 : i % 7 == 0 ? 0 : 0.0047;
    }
    return out;
}

// How far each of these times is from the log's (ms), but for what they are
// all late by (their median: when the replay began).
static std::vector<double> off_by(const std::vector<u64>& at, const CanLog& log) {
    std::vector<double> off;
    if (at.size() != log.frames.size()) return off;
    for (size_t i = 0; i < at.size(); ++i) off.push_back(static_cast<double>(static_cast<i64>(at[i] - at[0])) * 1e-6 - log.frames[i].time * 1e3);
    std::vector<double> sorted = off;
    std::ranges::sort(sorted);
    for (double& o : off) o = std::fabs(o - sorted[sorted.size() / 2]);
    return off;
}
// Every frame within a millisecond of its time. A machine that runs a whole
// test suite may take the processor away for longer than that at any frame:
// one that is late in every run is the replay's own doing, so each frame's
// best of a few runs is what counts.
static void in_time(const char* what, const std::function<std::vector<double>()>& run) {
    std::vector<double> best;
    int runs = 0;
    double most = 1e9, first = 0;
    for (; runs < 12 && most >= 1; ++runs) {
        const std::vector<double> off = run();
        if (off.empty()) return check(what, "frames missing", "all of them");
        if (best.empty()) best = off, first = std::ranges::max(off);
        for (size_t i = 0; i < off.size(); ++i) best[i] = std::min(best[i], off[i]);
        most = std::ranges::max(best);
    }
    std::printf("%s: %.3f ms at most from the log's times in the first run, %.3f ms in the best of %d\n", what, first, most, runs);
    check(what, most < 1 ? "within 1 ms" : std::to_string(most) + " ms", "within 1 ms");
}

static void reading() {
    const CanLog log = can_log_read("date Mon Dec 8 10:00:00 am 2026\n(5.5) can0 123#01\n(5.4) can1 124#R4\n\n(6.0) can0 20000004#0000000000000000\n(7.5) can0 125##1AABB\n");
    std::string all;
    for (const CanFrame& f : log.frames) {
        char b[64];
        std::snprintf(b, sizeof b, "%.1f %s%s%u%s%u; ", f.time, can_id_text(f.id, f.extended).c_str(), f.remote ? " asks " : " ", f.asked, f.fd ? " fd " : " ", f.fd_flags);
        all += b;
    }
    check("the times from 0, none backwards", all, "0.0 123 0 0; 0.0 124 asks 4 0; 2.0 125 0 fd 1; ");
    check("its buses, what is no frame, the errors", log.buses[0] + " " + log.buses[1] + " " + std::to_string(log.unread) + " " + std::to_string(log.errors) + (log.timed ? " timed" : ""), "can0 can1 1 1 timed");
    check("no times", can_log_read("can0 123 [1] 01\ncan0 124 [1] 01\n").timed ? "timed" : "none", "none");
}

static void playing() {
    const CanLog log = can_log_read(log_text(100));
    in_time("at its own speed", [&] {
        Heard h;
        CanPlayer p(onto(h, log));
        const CanPlayer::Look l = ended(p);
        check("all of it", std::to_string(h.count()) + " " + std::to_string(l.state == CanPlayer::kDone) + " " + std::to_string(l.timed), "100 1 100");
        std::vector<u64> at;
        for (const auto& [t, id] : h.frames) at.push_back(t);
        // (What it says of itself: no frame was later than that.)
        const u64 seen = at.back() - at.front();
        check("how late it says it was", static_cast<double>(seen) * 1e-9 <= log.seconds() + l.late_most + 0.001 && l.late_mean <= l.late_most ? "so" : "not so", "so");
        return off_by(at, log);
    });
    in_time("ten times slower and then faster", [&] {
        CanLog few = can_log_read(log_text(10)), slow = few;
        for (CanFrame& f : slow.frames) f.time *= 10;
        Heard h;
        CanPlaySpec s = onto(h, few);
        s.speed = 0.1;
        CanPlayer p(std::move(s));
        ended(p);
        std::vector<u64> at;
        for (const auto& [t, id] : h.frames) at.push_back(t);
        return off_by(at, slow);
    });
    {
        CanLog far = log;
        for (CanFrame& f : far.frames) f.time *= 100;  // (a minute)
        Heard h;
        CanPlaySpec s = onto(h, far);
        s.speed = 0;
        const u64 t = now_ns();
        CanPlayer p(std::move(s));
        const CanPlayer::Look l = ended(p);
        check("as fast as it goes: all, none timed", std::to_string(h.count()) + " " + std::to_string(l.timed) + (now_ns() - t < 5'000'000'000ull ? " quick" : " slow"), "100 0 quick");
    }
}

static void stepping() {
    const CanLog log = can_log_read("(0) c 100#\n(3600) c 101#\n(7200) c 102#\n(7200.001) c 103#\n(7200.002) c 104#\n(9000) c 105#\n");
    Heard h;
    CanPlaySpec s = onto(h, log);
    s.paused = true;
    std::atomic<int> told{0};
    s.notify = [&] { ++told; };
    CanPlayer p(std::move(s));
    until([&] { return p.look().state == CanPlayer::kPaused; });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check("paused: nothing goes out", h.ids(), "");
    p.step();
    until([&] { return h.count() == 1; });
    p.step(2);
    until([&] { return h.count() == 3; });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check("one, then two, hours apart in the log", h.ids() + " " + std::to_string(p.look().next), "100 101 102 3");
    p.pause(false);
    until([&] { return h.count() == 5; });
    check("on from there at its speed, and waiting for the last", h.ids() + (p.look().state == CanPlayer::kPlaying ? " playing" : ""), "100 101 102 103 104 playing");
    p.pause(true);
    until([&] { return p.look().state == CanPlayer::kPaused; });
    p.pause(false);
    p.speed(1e6);
    const CanPlayer::Look l = ended(p);
    check("another speed takes hold of a wait begun", h.ids() + " " + std::to_string(l.state == CanPlayer::kDone) + " " + (told > 3 ? "told" : "not told"), "100 101 102 103 104 105 1 told");
}

static void ending() {
    const CanLog log = can_log_read("(0) c 100#\n(0.01) c 101#\n(3600) c 102#\n");
    {
        Heard h;
        CanPlayer p(onto(h, log));
        until([&] { return h.count() == 2; });
        p.stop();
        check("stopped as it waits", std::to_string(ended(p).state == CanPlayer::kStopped) + " " + h.ids(), "1 100 101");
    }
    {
        Heard h;
        const u64 t = now_ns();
        { CanPlayer p(onto(h, log)); }
        check("let go of as it plays: not waited for", now_ns() - t < 5'000'000'000ull ? "at once" : "late", "at once");
    }
    {
        Heard h;
        h.fail_at = 1;
        CanPlayer p(onto(h, log));
        const CanPlayer::Look l = ended(p);
        check("a frame that cannot be sent", l.why + " after " + std::to_string(l.next), "unplugged after 1");
    }
    {
        // The gate, asked before each frame: closed once the first has gone.
        Heard h;
        CanPlaySpec s = onto(h, log);
        const auto gate = std::make_shared<HwGate>();
        gate->arm(~u64{0});
        s.gate = gate, s.paused = true;
        CanPlayer p(std::move(s));
        p.step();
        until([&] { return h.count() == 1; });
        gate->disarm();
        p.pause(false);
        const CanPlayer::Look l = ended(p);
        check("disarmed on the way", h.ids() + ": " + l.why, "100: hardware is not armed for scripts");
    }
}

static CanPlaySpec onto_bus(const std::string& bus, const CanLog& log) {
    CanPlaySpec s;
    s.frames = std::make_shared<const std::vector<CanFrame>>(log.frames);
    const bool fd = std::ranges::any_of(log.frames, &CanFrame::fd);
    s.open = [bus, fd](const std::function<bool()>& stop, std::string* why) { return can_sink(bus, fd, stop, why); };
    return s;
}

static void python(const std::string& tests) {
    const char* tmp = std::getenv("TMPDIR");
    const std::string heard = std::string(tmp && *tmp ? tmp : "/tmp") + "/canreplay-" + std::to_string(::getpid()) + ".log";
    ::setenv("PYTHONPATH", (tests + "/fake-can").c_str(), 1);
    ::setenv("PYTHONDONTWRITEBYTECODE", "1", 1);
    ::setenv("FAKE_CAN_LOG", heard.c_str(), 1);
    auto lines = [&](std::vector<u64>* at) {
        std::string out;
        if (FILE* f = std::fopen(heard.c_str(), "r")) {
            char what[256];
            unsigned long long t = 0;
            while (std::fscanf(f, "%llu %255[^\n]", &t, what) == 2) {
                if (at) at->push_back(t);
                out += (out.empty() ? "" : " | ") + std::string(what);
            }
            std::fclose(f);
        }
        ::unlink(heard.c_str());
        return out;
    };
    const CanLog log = can_log_read(log_text(100));
    in_time("through python-can's program", [&] {
        CanPlayer p(onto_bus("pcan:PCAN_USBBUS1", log));
        const CanPlayer::Look l = ended(p);
        check("sent", l.why, "");
        std::vector<u64> at;
        lines(&at);
        return off_by(at, log);
    });
    CanPlaySpec s = onto_bus("slcan:/dev/ttyACM0", can_log_read("(0) c 123#DEAD\n(0) c 18FEF100#\n(0) c 7#R3\n(0) c 100##1AABBCC\n"));
    s.speed = 0;
    CanPlayer p(std::move(s));
    const std::string kinds = ended(p).why;
    check("every kind of frame", kinds + lines(nullptr), "slcan /dev/ttyACM0 123#DEAD | slcan /dev/ttyACM0 18FEF100# | slcan /dev/ttyACM0 007#R3 | slcan /dev/ttyACM0 100##1AABBCC");
    CanPlayer broken(onto_bus("slcan:broken", log));
    check("an adapter that is not there", ended(broken).why, "no such adapter");
    CanPlayer full(onto_bus("slcan:x", can_log_read("(0) c 100#\n(0) c 666#\n")));
    const CanPlayer::Look refused = ended(full);
    check("a frame it refuses", refused.why + " after " + std::to_string(refused.next), "the adapter's queue is full after 1");
    lines(nullptr);
    ::setenv("PYTHONPATH", (tests + "/no-such-folder").c_str(), 1);
    CanPlayer none(onto_bus("slcan:x", log));
    const std::string why = ended(none).why;  // (this machine may have python-can: then there is no such port)
    check("said why", why.empty() ? "nothing said" : "said", "said");
}

static void socketcan() {
    CanPlayer none(onto_bus("blit-no-bus0", can_log_read("(0) c 100#\n")));
    const std::string why = ended(none).why;
#ifdef __linux__
    check("no such interface", why == "there is no such interface" || why == "this system's kernel has no SocketCAN" ? "said" : why, "said");
    if (!::if_nametoindex("vcan0")) return void(std::printf("(no vcan0 here: SocketCAN itself is not tried)\n"));
    // Read on another socket, each frame's time the kernel's.
    const int fd = ::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC, CAN_RAW);
    sockaddr_can a{};
    a.can_family = AF_CAN, a.can_ifindex = static_cast<int>(::if_nametoindex("vcan0"));
    const int on = 1;
    const timeval most{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof on);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &most, sizeof most);
    ::setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FD_FRAMES, &on, sizeof on);
    check("vcan0 is up", ::bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0 ? "yes" : "no", "yes");
    auto read = [&](std::vector<u64>* at) {
        canfd_frame f{};
        iovec v{&f, sizeof f};
        alignas(cmsghdr) char ctl[128];
        msghdr m{};
        m.msg_iov = &v, m.msg_iovlen = 1, m.msg_control = ctl, m.msg_controllen = sizeof ctl;
        const ssize_t n = ::recvmsg(fd, &m, 0);
        if (n <= 0) return std::string("nothing");
        for (cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_TIMESTAMPNS && at) {
                timespec t{};
                std::copy_n(CMSG_DATA(c), sizeof t, reinterpret_cast<unsigned char*>(&t));
                at->push_back(static_cast<u64>(t.tv_sec) * 1'000'000'000ull + static_cast<u64>(t.tv_nsec));
            }
        char b[64];
        std::snprintf(b, sizeof b, "%X/%d/%zd/%X", f.can_id, f.len, n, f.len ? f.data[0] : 0u);
        return std::string(b);
    };
    const CanLog log = can_log_read(log_text(100));
    in_time("on vcan0", [&] {
        CanPlayer p(onto_bus("vcan0", log));
        std::vector<u64> at;
        for (size_t i = 0; i < log.frames.size(); ++i) read(&at);
        check("sent", ended(p).why, "");
        return off_by(at, log);
    });
    CanPlayer p(onto_bus("vcan0", can_log_read("(0) c 123#DEAD\n(0) c 18FEF100#\n(0) c 7#R3\n(0) c 100##1AABBCC\n")));
    std::string all;
    for (int i = 0; i < 4; ++i) all += read(nullptr) + " ";
    check("every kind of frame, as the kernel has it", ended(p).why + all, "123/2/16/DE 98FEF100/0/16/0 40000007/3/16/0 100/3/72/AA ");
    ::close(fd);
#else
    check("said where there is none", why.starts_with("SocketCAN is Linux's") ? "said" : why, "said");
#endif
}

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);  // (as blit has it)
    reading();
    playing();
    stepping();
    ending();
    if (argc > 1) python(argv[1]);
    socketcan();
    if (!failed) std::printf("canreplay: all passed\n");
    return failed ? 1 : 0;
}
