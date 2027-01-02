// A CAN log sent onto a bus again (canreplay.hpp).

#include "canreplay.hpp"
#include "missing.hpp"
#include "paths.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

#include <poll.h>
#include <pthread.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#endif

#include "process.hpp"
#include "threadstart.hpp"

namespace blit {

CanLog can_log_read(std::string_view text) {
    CanLog log;
    double first = 0, last = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        CanFrame f;
        if (!can_frame_read(line, &f)) {
            log.unread += line.find_first_not_of(" \t\r") != std::string_view::npos;
            continue;
        }
        if (f.id > 0x1FFFFFFF) {  // (candump -e writes them with the kernel's error flag in the id)
            ++log.errors;
            continue;
        }
        if (log.frames.empty()) first = f.time;
        log.timed = log.timed || f.time != 0;
        last = f.time = std::max(last, f.time - first);
        if (std::ranges::find(log.buses, f.iface) == log.buses.end()) log.buses.push_back(f.iface);
        log.frames.push_back(std::move(f));
    }
    return log;
}

namespace {

// This thread ahead of the others, the drawing's too: one that waits its
// turn, or that the system wakes late to save power, keeps a frame waiting.
#ifdef __APPLE__
// macOS lets any program ask for this, a thread at a time, as sound does:
// a little work (0.5 ms), done within a little time (1 ms). It is also what
// keeps the thread's timers from being put off to go with others' (by up to
// 100 ms for a program that is not the one in front).
thread_time_constraint_policy_data_t on_time() {
    mach_timebase_info_data_t tb{};
    mach_timebase_info(&tb);
    auto units = [&](u64 ns) { return static_cast<u32>(ns * tb.denom / tb.numer); };
    return {.period = 0, .computation = units(500'000), .constraint = units(1'000'000), .preemptible = 1};
}
void be_on_time() {
    thread_time_constraint_policy_data_t want = on_time();
    const thread_act_t me = pthread_mach_thread_np(pthread_self());
    (void)thread_policy_set(me, THREAD_TIME_CONSTRAINT_POLICY, reinterpret_cast<thread_policy_t>(&want), THREAD_TIME_CONSTRAINT_POLICY_COUNT);
}
#elif defined(__linux__)
// Linux grants it only to users who may ask (a "realtime" group). A program
// this thread starts, python-can's, has it as well.
void be_on_time() {
    const sched_param first{.sched_priority = 1};
    (void)::sched_setscheduler(0, SCHED_RR, &first);
}
#else
void be_on_time() {}
#endif

#ifdef __linux__
class SocketCan : public CanSink {
public:
    static std::unique_ptr<CanSink> open(const std::string& name, bool fd, std::function<bool()> stop, std::string* why) {
        auto out = std::make_unique<SocketCan>();
        out->stop_ = std::move(stop);
        ifreq r{};
        if (name.size() >= sizeof r.ifr_name) return *why = "no interface has so long a name", nullptr;
        std::memcpy(r.ifr_name, name.c_str(), name.size() + 1);
        out->fd_ = ::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW);
        if (out->fd_ < 0) return *why = errno == EAFNOSUPPORT ? "this system's kernel has no SocketCAN" : std::strerror(errno), nullptr;
        if (::ioctl(out->fd_, SIOCGIFINDEX, &r) != 0) return *why = "there is no such interface", nullptr;
        const int on = 1;
        if (fd && ::setsockopt(out->fd_, SOL_CAN_RAW, CAN_RAW_FD_FRAMES, &on, sizeof on) != 0) return *why = "it takes no CAN FD frames", nullptr;
        (void)::setsockopt(out->fd_, SOL_CAN_RAW, CAN_RAW_FILTER, nullptr, 0);  // (nothing is read from it)
        sockaddr_can a{};
        a.can_family = AF_CAN, a.can_ifindex = r.ifr_ifindex;
        if (::bind(out->fd_, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0) return *why = std::strerror(errno), nullptr;
        return out;
    }
    ~SocketCan() override {
        if (fd_ >= 0) ::close(fd_);
    }
    bool send(const CanFrame& f, std::string* why) override {
        canfd_frame w{};
        w.can_id = f.id | (f.extended ? CAN_EFF_FLAG : 0) | (f.remote ? CAN_RTR_FLAG : 0);
        w.len = static_cast<u8>(f.remote ? f.asked : f.data.size());
        w.flags = f.fd_flags;
        std::memcpy(w.data, f.data.data(), std::min(f.data.size(), sizeof w.data));
        const size_t size = f.fd ? CANFD_MTU : CAN_MTU;
        // (A full queue takes it once the bus has taken some of what is in it.)
        for (int tries = 0;; ++tries) {
            if (::write(fd_, &w, size) == static_cast<ssize_t>(size)) return true;
            if (errno == EINTR) continue;
            if (errno == ENETDOWN) return *why = "the interface is down", false;
            if (errno != ENOBUFS && errno != EAGAIN) return *why = std::strerror(errno), false;
            if (stop_()) return *why = "stopped", false;
            if (tries >= kFullTries) return *why = "the bus takes no frames (is anything else on it, to acknowledge them?)", false;
            ::usleep(kFullWaitUs);
        }
    }

private:
    static constexpr int kFullWaitUs = 200, kFullTries = 5000;  // (a second)
    int fd_ = -1;
    std::function<bool()> stop_;
};
#endif

// python-can: a frame a line in ("ID EXTENDED REMOTE FD RATE LENGTH HEX"), a
// line back once it is sent. (On macOS its thread asks to be on time as the
// replay's does, be_on_time: what it asks for comes as four numbers.)
constexpr const char* kPythonSink = R"PY(
import sys
def say(*what):
    print(*what, flush=True)
try:
    import can
except ImportError:
    say("none")
    sys.exit(1)
try:
    more = {"fd": True} if sys.argv[3] == "1" else {}
    bus = can.Bus(interface=sys.argv[1], channel=sys.argv[2], **more)
except Exception as e:
    say("error", " ".join(str(e).split()) or type(e).__name__)
    sys.exit(1)
if len(sys.argv) > 4:
    try:
        import ctypes
        c = ctypes.CDLL(None)
        c.pthread_self.restype = ctypes.c_void_p
        c.pthread_mach_thread_np.argtypes = [ctypes.c_void_p]
        c.thread_policy_set(c.pthread_mach_thread_np(c.pthread_self()), 2, (ctypes.c_uint32 * 4)(*map(int, sys.argv[4:8])), 4)
    except Exception:
        pass  # (it sends all the same, if not always as soon)
say("ready")
try:
    while line := sys.stdin.readline():
        w = line.split()
        data = bytes.fromhex(w[6]) if len(w) > 6 else b""
        try:
            bus.send(can.Message(arbitration_id=int(w[0]), is_extended_id=w[1] == "1", is_remote_frame=w[2] == "1", is_fd=w[3] == "1",
                                 bitrate_switch=w[4] == "1", dlc=int(w[5]), data=None if w[2] == "1" else data))
            say("sent")
        except Exception as e:
            say("error", " ".join(str(e).split()) or type(e).__name__)
finally:
    bus.shutdown()
)PY";

class PythonCan : public CanSink {
public:
    static std::unique_ptr<CanSink> open(const std::string& interface, const std::string& channel, bool fd, const std::string& python, std::function<bool()> stop, std::string* why) {
        auto out = std::make_unique<PythonCan>();
        out->stop_ = std::move(stop);
        ProcessSpec spec;
        spec.argv = {"python3", "-c", kPythonSink, interface, channel, fd ? "1" : "0"};
#ifdef __APPLE__
        const thread_time_constraint_policy_data_t want = on_time();
        for (const u32 n : {want.period, want.computation, want.constraint, static_cast<u32>(want.preemptible)}) spec.argv.push_back(std::to_string(n));
#endif
        spec.argv = python_argv(std::move(spec.argv), python, "can");
        spec.in = spec.out = Stdio::kPipe;
        spec.group = true;
        if (!process_start(spec, &out->p_, why)) return *why = program_on_path("python3").empty() ? not_installed("python3", "") : "python3 could not start: " + *why, nullptr;
        std::string line;
        if (!out->line(&line, kOpenMs, why)) return nullptr;
        if (line == "none") return *why = python_not_installed("python-can", python.empty() ? "python3" : python, ""), nullptr;
        if (line != "ready") return *why = said(line), nullptr;
        return out;
    }
    ~PythonCan() override {
        if (p_.in >= 0) ::close(p_.in);  // (it closes the bus and ends)
        if (p_.pid > 0) (void)process_end(p_, 0, kEndMs);
        if (p_.out >= 0) ::close(p_.out);
    }
    bool send(const CanFrame& f, std::string* why) override {
        char head[64];
        std::snprintf(head, sizeof head, "%u %d %d %d %d %zu ", f.id, f.extended, f.remote, f.fd, f.fd_flags & 1, f.remote ? size_t{f.asked} : f.data.size());
        std::string l = head;
        for (const char c : f.data) {
            char b[4];
            std::snprintf(b, sizeof b, "%02X", static_cast<u8>(c));
            l += b;
        }
        l += '\n';
        // (A line is far less than a pipe holds, and the last one has been read.)
        if (::write(p_.in, l.data(), l.size()) != static_cast<ssize_t>(l.size())) return *why = "python-can's program has ended", false;
        std::string answer;
        if (!line(&answer, kSendMs, why)) return false;
        return answer == "sent" || (*why = said(answer), false);
    }

private:
    static constexpr int kOpenMs = 20000, kSendMs = 5000, kEndMs = 1000;
    static std::string said(const std::string& line) { return line.starts_with("error ") ? line.substr(6) : line; }
    bool line(std::string* out, int ms, std::string* why) {
        const i64 until = process_now_ms() + ms;
        for (;;) {
            if (const size_t nl = got_.find('\n'); nl != std::string::npos) {
                *out = got_.substr(0, nl);
                got_.erase(0, nl + 1);
                return true;
            }
            if (stop_()) return *why = "stopped", false;
            if (process_now_ms() >= until) return *why = "python-can does not answer", false;
            pollfd w{p_.out, POLLIN, 0};
            if (::poll(&w, 1, 50) <= 0) continue;
            char b[1024];
            const ssize_t n = ::read(p_.out, b, sizeof b);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return *why = "python-can's program has ended", false;
            got_.append(b, static_cast<size_t>(n));
        }
    }
    Process p_;
    std::string got_;
    std::function<bool()> stop_;
};

}  // namespace

std::unique_ptr<CanSink> can_sink(const std::string& bus, bool fd, const std::function<bool()>& stop, std::string* why, const std::string& python) {
    std::string interface, channel;
    if (bus.empty() || bus.starts_with('-')) return *why = "no bus is said", nullptr;
    if (can_python(bus, &interface, &channel)) return PythonCan::open(interface, channel, fd, python, stop, why);
#ifdef __linux__
    return SocketCan::open(bus, fd, stop, why);
#else
    return *why = "SocketCAN is Linux's: say an adapter python-can knows (slcan:/dev/tty.usbmodem1)", nullptr;
#endif
}

struct CanPlayer::Shared {
    CanPlaySpec spec;
    mutable std::mutex mu;
    std::condition_variable cv;
    Look look;
    double late_sum = 0;
    bool stop = false, paused = false;
    size_t steps = 0;
    u32 turn = 0;  // counts up with each pause, step or change of speed: a wait begun before it is over
    mutable bool fresh = false;
    u64 told = 0;  // when it last notified
    std::thread thread;

    using Clock = std::chrono::steady_clock;

    bool stopping() const {
        std::lock_guard l(mu);
        return stop;
    }
    // (With mu held; a frame sent is told at most every 50 ms.)
    bool tell(bool now) {
        const u64 t = now_ns();
        if (!now && t - told < 50'000'000ull) return false;
        told = t;
        return !std::exchange(fresh, true);
    }
    void say(std::unique_lock<std::mutex>& l) const {
        l.unlock();
        if (spec.notify) spec.notify();
        l.lock();
    }
    void is(State st, std::string why = {}) {
        bool post = false;
        {
            std::lock_guard l(mu);
            look.state = st, look.why = std::move(why);
            post = tell(true);
        }
        if (post && spec.notify) spec.notify();
    }

    void run() {
        const std::vector<CanFrame>& frames = *spec.frames;
        be_on_time();
        std::string why;
        const std::unique_ptr<CanSink> sink = spec.open([this] { return stopping(); }, &why);
        if (!sink) return stopping() ? is(kStopped) : is(kFailed, why);
        // Where in the log's time the replay is, and since when: a frame's
        // time is counted from here until it is paused or its speed changes.
        double here = 0;
        Clock::time_point since = Clock::now() + std::chrono::milliseconds(5);  // (so that the first is not late already)
        // The waiting left to the system ends this long before the frame's
        // time: a sleep's end is that inexact.
        constexpr auto kInexact = std::chrono::microseconds(200);
        constexpr double kLongest = 1e8;  // (seconds: three years, what a broken log's time may say)
        std::unique_lock l(mu);
        look.state = paused ? kPaused : kPlaying;
        double speed = look.speed;
        if (tell(true)) say(l);
        auto settle_here = [&] {  // (as the replay stops going on, or goes on at another speed)
            const auto now = Clock::now();
            if (look.state == kPlaying) here += std::chrono::duration<double>(now - since).count() * speed;
            if (look.next < frames.size()) here = std::clamp(here, 0.0, frames[look.next].time);  // (one that is late stays next)
            since = now;
        };
        while (!stop && look.next < frames.size()) {
            const CanFrame& f = frames[look.next];
            if (paused != (look.state == kPaused) || speed != look.speed) {
                settle_here();
                look.state = paused ? kPaused : kPlaying, speed = look.speed;
                if (tell(true)) say(l);
                continue;
            }
            const bool timed = !paused && speed > 0;
            Clock::time_point due = Clock::now();
            if (paused && !steps) {
                cv.wait(l, [&] { return stop || !paused || steps || speed != look.speed; });
                continue;
            }
            if (paused) {
                --steps;
            } else if (timed) {
                due = since + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(std::min((f.time - here) / speed, kLongest)));
                const u32 was = turn;
                // (A long wait says every so often that it goes on: who
                // listens stops a replay nobody sees any more.)
                const auto look_up = Clock::now() + std::chrono::milliseconds(500);
                if (cv.wait_until(l, std::min(due - kInexact, look_up), [&] { return stop || turn != was; })) continue;
                if (look_up < due - kInexact) {
                    if (tell(true)) say(l);
                    continue;
                }
                l.unlock();
                while (Clock::now() < due) std::this_thread::yield();
                l.lock();
                if (stop || turn != was) continue;
            }
            l.unlock();
            const bool armed = !spec.gate || spec.gate->open();
            const bool sent = armed && sink->send(f, &why);
            const double late = std::chrono::duration<double>(Clock::now() - due).count();
            l.lock();
            if (!sent) {
                if (stop) break;
                l.unlock();
                return is(kFailed, armed ? why : "hardware is not armed for scripts");
            }
            ++look.next;
            if (paused || !timed) here = f.time, since = Clock::now();
            if (timed) {
                late_sum += late;
                look.late_mean = late_sum / static_cast<double>(++look.timed);
                look.late_most = std::max(look.late_most, late);
            }
            if (tell(paused)) say(l);
        }
        const bool all = look.next == frames.size();
        l.unlock();
        is(all ? kDone : kStopped);
    }
};

CanPlayer::CanPlayer(CanPlaySpec spec) : s_(std::make_unique<Shared>()) {
    s_->paused = spec.paused, s_->look.speed = spec.speed;
    s_->spec = std::move(spec);
    s_->thread = thread_start([s = s_.get()] { s->run(); });
}

CanPlayer::~CanPlayer() {
    stop();
    s_->thread.join();
}

void CanPlayer::pause(bool on) {
    {
        std::lock_guard l(s_->mu);
        s_->paused = on, s_->steps = 0, ++s_->turn;
    }
    s_->cv.notify_all();
}

void CanPlayer::step(size_t frames) {
    {
        std::lock_guard l(s_->mu);
        if (!s_->paused) s_->steps = 0;
        s_->paused = true, s_->steps += frames, ++s_->turn;
    }
    s_->cv.notify_all();
}

void CanPlayer::speed(double x) {
    {
        std::lock_guard l(s_->mu);
        s_->look.speed = x, ++s_->turn;
    }
    s_->cv.notify_all();
}

void CanPlayer::stop() {
    {
        std::lock_guard l(s_->mu);
        s_->stop = true, ++s_->turn;
    }
    s_->cv.notify_all();
}

CanPlayer::Look CanPlayer::look() const {
    std::lock_guard l(s_->mu);
    s_->fresh = false;
    return s_->look;
}

bool CanPlayer::news() const {
    std::lock_guard l(s_->mu);
    return s_->fresh;
}

}  // namespace blit
