// The devices scripts hold open, each on its thread (hwlink.hpp).
#include "hwlink.hpp"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <csignal>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "process.hpp"

namespace blit {

namespace {

constexpr const char* kNotArmed = "hardware is not armed for scripts";
constexpr size_t kUnread = 16u << 20;  // what may wait to be read: the oldest goes first then

std::atomic<int> g_threads{0};

struct Op {
    enum Kind : u8 { kBytes, kLines, kBreak, kAsk } kind = kBytes;
    std::string text;
    int dtr = -1, rts = -1;
    bool answered = false;
    size_t size() const { return kind == kBytes ? text.size() : 1; }
};

}  // namespace

struct HwLink::Shared {
    HwLinkSpec spec;
    int wake[2] = {-1, -1};  // (its thread waits on the device and on this)
    std::mutex mu;           // the rest
    std::condition_variable cv;
    bool want = false;       // the device is to be open
    bool over = false;       // closed for good
    bool has = false;        // its thread has it
    bool fresh = false;      // news()
    State state = kOpening;
    std::string why, data, refused;
    std::vector<Answer> answers;
    std::deque<Op> ops;
    size_t unsent = 0;
    std::vector<std::function<void()>> gone;

    ~Shared() {
        for (const int fd : wake)
            if (fd >= 0) ::close(fd);
    }
    void poke() {
        cv.notify_all();
        if (wake[1] >= 0) [[maybe_unused]] const ssize_t n = ::write(wake[1], "", 1);
    }
    void tell() {
        {
            std::lock_guard l(mu);
            fresh = true;
        }
        if (spec.notify) spec.notify();
    }
    bool armed() const { return spec.gate && spec.gate->open(); }
    // Closed for good, by what happened to it (its thread's).
    void fail(const std::string& what) {
        {
            std::lock_guard l(mu);
            if (state != kClosed) state = kClosed, why = what;
            over = true, want = false;
        }
        tell();
    }
    bool wanted() {
        std::lock_guard l(mu);
        return want;
    }
    void is(State s) {
        {
            std::lock_guard l(mu);
            if (state == kClosed) return;
            state = s;
        }
        tell();
    }
    void came(std::string_view bytes) {
        {
            std::lock_guard l(mu);
            data += bytes;
            if (data.size() > kUnread) data.erase(0, data.size() - kUnread / 2);
        }
        tell();
    }
    // The next thing to do; none while hardware is not armed: everything
    // queued is given up then, and said.
    bool next(Op* op) {
        bool refused_now = false;
        {
            std::lock_guard l(mu);
            if (ops.empty()) return false;
            if (!armed()) {
                refused = kNotArmed;
                for (const Op& o : ops)
                    if (o.kind == Op::kAsk) answers.push_back({false, kNotArmed});
                ops.clear();
                unsent = 0;
                refused_now = true;
            } else {
                *op = ops.front();
            }
        }
        if (refused_now) tell();
        return !refused_now;
    }
    void did(size_t n) {  // of the first
        {
            std::lock_guard l(mu);
            if (ops.empty()) return;  // (given up meanwhile)
            Op& o = ops.front();
            unsent -= std::min(unsent, n);
            if (o.kind == Op::kBytes && n < o.text.size()) o.text.erase(0, n);
            else ops.pop_front();
        }
        tell();
    }
    bool more() {
        std::lock_guard l(mu);
        return !ops.empty();
    }
    void drain() const {
        char b[64];
        while (::read(wake[0], b, sizeof b) > 0) {}
    }

    void serial();
    void instrument();
    void program();
};

// The port open: read, and what is asked for done, until it is to be let go
// of; opened again when the device goes away.
void HwLink::Shared::serial() {
    if (spec.port.vid == 0 && !spec.port.path.empty()) {  // (the USB device it is on, to find it again by)
        const SerialPortId found = serial_identify(spec.port.path);
        if (spec.port.serial.empty()) spec.port.serial = found.serial;
        spec.port.vid = found.vid, spec.port.pid = found.pid, spec.port.iface = found.iface;
    }
    const u64 began = now_ns();
    bool opened = false;  // (once)
    while (wanted()) {
        std::string no;
        int fd = -1;
        const std::string path = serial_locate(spec.port, &no);
        if (!path.empty()) {
            if (!armed()) return fail(kNotArmed);
            serial_open(path, spec.config, &fd, &no);
        }
        if (fd < 0) {
            {
                std::lock_guard l(mu);
                if (!opened && now_ns() - began > static_cast<u64>(spec.timeout_ms) * 1'000'000ull) {
                    if (no.empty()) no = spec.name + " is not plugged in";
                }
                else no.clear();
            }
            if (!no.empty()) return fail(no);
            pollfd w{wake[0], POLLIN, 0};
            ::poll(&w, 1, 50);
            drain();
            continue;
        }
        opened = true;
        is(kOpen);
        for (bool there = true; there && wanted();) {
            Op op;
            const bool due = next(&op);
            bool writing = false;
            if (due) {
                std::string err;
                if (op.kind == Op::kBytes) {
                    const ssize_t n = ::write(fd, op.text.data(), op.text.size());
                    if (n > 0) did(static_cast<size_t>(n));
                    else if (n < 0 && errno != EAGAIN && errno != EINTR) there = false;
                    else writing = true;
                } else {
                    const bool ok = op.kind == Op::kBreak ? serial_break(fd, &err) : serial_set_lines(fd, op.dtr, op.rts, &err);
                    if (!ok) {
                        std::lock_guard l(mu);
                        refused = err;
                    }
                    did(1);
                }
            }
            pollfd p[2] = {{fd, static_cast<short>(POLLIN | (writing ? POLLOUT : 0)), 0}, {wake[0], POLLIN, 0}};
            ::poll(p, 2, due && !writing ? 0 : -1);
            if (p[1].revents) drain();
            if (p[0].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
                char b[16384];
                const ssize_t n = ::read(fd, b, sizeof b);
                if (n > 0) came({b, static_cast<size_t>(n)});
                else if (n == 0 || (errno != EAGAIN && errno != EINTR)) there = false;
            }
        }
        serial_close(fd);
        if (wanted()) is(kOpening);  // (it went away: until it is back)
    }
}

void HwLink::Shared::instrument() {
    if (!armed()) return fail(kNotArmed);
    std::string no;
    std::unique_ptr<ScpiLink> link = scpi_open(spec.address, spec.timeout_ms, &no);
    if (!link) return fail(no);
    is(kOpen);
    while (wanted()) {
        Op op;
        if (!next(&op)) {
            std::unique_lock l(mu);
            cv.wait(l, [this] { return !want || !ops.empty(); });
            continue;
        }
        Answer a;
        a.ok = link->send(op.text, op.answered ? &a.text : nullptr, &no);
        if (!a.ok) a.text = no;
        {
            std::lock_guard l(mu);
            answers.push_back(a);
        }
        did(1);
        if (!a.ok) {  // (what is left of the answer would be the next one's: a new link)
            link.reset();
            link = scpi_open(spec.address, spec.timeout_ms, &no);
            if (!link) return fail(no);
        }
    }
}

void HwLink::Shared::program() {
    if (!armed()) return fail(kNotArmed);
    ProcessSpec ps;
    ps.argv = spec.argv;
    ps.out = ps.err = Stdio::kPipe;
    if (spec.input) ps.in = Stdio::kPipe, ::signal(SIGPIPE, SIG_IGN);  // (one that has ended is no reason to)
    Process p;
    std::string no;
    if (!process_start(ps, &p, &no)) return fail(errno == ENOENT ? spec.argv.front() + " is not installed" : spec.argv.front() + ": " + no);
    if (p.in >= 0) ::fcntl(p.in, F_SETFL, O_NONBLOCK);
    is(kOpen);
    std::string err;
    bool told = false;
    for (int open_ends = 2; open_ends > 0;) {
        if (!told && !wanted()) told = true, process_kill(p, SIGTERM);
        bool writing = false;
        if (Op op; !told && next(&op)) {
            const ssize_t n = op.kind == Op::kBytes && p.in >= 0 ? ::write(p.in, op.text.data(), op.text.size()) : 0;
            if (n > 0) did(static_cast<size_t>(n));
            else if (n < 0 && (errno == EAGAIN || errno == EINTR)) writing = true;
            else did(op.size());  // (it reads no more: why, it says as it ends)
        }
        pollfd f[4] = {{p.out, POLLIN, 0}, {p.err, POLLIN, 0}, {wake[0], POLLIN, 0}, {writing ? p.in : -1, POLLOUT, 0}};
        const int n = ::poll(f, 4, told ? 5000 : more() && !writing ? 0 : -1);
        if (n == 0 && told) {  // (and still there)
            process_kill(p, SIGKILL);
            break;
        }
        if (f[2].revents) drain();
        for (int i = 0; i < 2; ++i) {
            if (!f[i].revents) continue;
            char b[65536];
            int& fd = i == 0 ? p.out : p.err;
            const ssize_t got = ::read(fd, b, sizeof b);
            if (got > 0) {
                if (i == 0) came({b, static_cast<size_t>(got)});
                else if (err.size() < 65536) err.append(b, static_cast<size_t>(got));
            } else if (got == 0 || errno != EINTR) {
                ::close(fd);
                fd = -1;
                --open_ends;
            }
        }
    }
    for (const int fd : {p.in, p.out, p.err})
        if (fd >= 0) ::close(fd);
    const int status = process_wait(p.pid);
    if (told) return;
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
    if (const size_t nl = err.rfind('\n'); nl != std::string::npos) err.erase(0, nl + 1);
    fail(!err.empty() ? err : spec.argv.front() + " ended (status " + std::to_string(status) + ")");
}

HwLink::HwLink(HwLinkSpec spec) : s_(std::make_shared<Shared>()) {
    s_->spec = std::move(spec);
    if (pipe_cloexec(s_->wake))
        for (const int fd : s_->wake) ::fcntl(fd, F_SETFL, O_NONBLOCK);
    ++g_threads;
    std::thread([s = s_] {
        for (;;) {
            {
                std::unique_lock l(s->mu);
                s->cv.wait(l, [&] { return s->over || s->want; });
                if (!s->want) break;
                s->has = true;
                if (s->state != kClosed) s->state = kOpening;
            }
            switch (s->spec.kind) {
                case HwLinkSpec::kSerial: s->serial(); break;
                case HwLinkSpec::kInstrument: s->instrument(); break;
                case HwLinkSpec::kProgram: s->program(); break;
            }
            std::vector<std::function<void()>> gone;
            {
                std::lock_guard l(s->mu);
                s->has = false;
                if (s->state != kClosed && !s->want) s->state = kLent;
                gone.swap(s->gone);
            }
            for (const auto& g : gone) g();
            s->tell();
        }
        --g_threads;
    }).detach();
}

HwLink::~HwLink() { close(); }

void HwLink::open() {
    {
        std::lock_guard l(s_->mu);
        if (s_->over) return;
        s_->want = true;
    }
    s_->poke();
}

bool HwLink::settled() const {
    std::lock_guard l(s_->mu);
    return s_->state == kOpen || s_->state == kClosed;
}

void HwLink::let_go(std::function<void()> gone) {
    {
        std::lock_guard l(s_->mu);
        s_->want = false;
        if (s_->has) s_->gone.push_back(std::exchange(gone, nullptr));
    }
    s_->poke();
    if (gone) gone();
}

void HwLink::close(const std::string& why) {
    {
        std::lock_guard l(s_->mu);
        if (s_->state != kClosed) s_->state = kClosed, s_->why = why, s_->fresh = true;
        s_->over = true, s_->want = false;
        s_->ops.clear();
        s_->unsent = 0;
    }
    s_->poke();
}

bool HwLink::closed() const {
    std::lock_guard l(s_->mu);
    return s_->over;
}

bool HwLink::held() const {
    std::lock_guard l(s_->mu);
    return s_->want || s_->has;
}

HwLink::Look HwLink::take() {
    std::lock_guard l(s_->mu);
    Look k;
    k.state = s_->state;
    k.why = s_->why;
    k.data = std::exchange(s_->data, {});
    k.refused = std::exchange(s_->refused, {});
    k.unsent = s_->unsent;
    k.answers = std::exchange(s_->answers, {});
    return k;
}

bool HwLink::news() {
    std::lock_guard l(s_->mu);
    return std::exchange(s_->fresh, false);
}

namespace {
void put(auto& s, Op op) {
    {
        std::lock_guard l(s.mu);
        if (s.over) return;
        s.unsent += op.size();
        s.ops.push_back(std::move(op));
    }
    s.poke();
}
}  // namespace

void HwLink::send(std::string bytes) {
    if (!bytes.empty()) put(*s_, {Op::kBytes, std::move(bytes)});
}
void HwLink::lines(int dtr, int rts) { put(*s_, {Op::kLines, {}, dtr, rts}); }
void HwLink::send_break() { put(*s_, {Op::kBreak, {}}); }
void HwLink::ask(std::string command, bool answered) { put(*s_, {Op::kAsk, std::move(command), -1, -1, answered}); }

void HwLink::settle(int ms) {
    for (const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000ull; g_threads.load() > 0 && now_ns() < until;) std::this_thread::sleep_for(std::chrono::milliseconds(2));
}

}  // namespace blit
