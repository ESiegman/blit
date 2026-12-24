#include "calllink.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>

namespace blit {

namespace {

constexpr u64 kMs = 1'000'000;
constexpr u64 kAgainMs = 1000;   // a question with no answer is sent again
constexpr size_t kMostCame = 1u << 16;

u16 crc(std::string_view s) {
    u16 c = 0xffff;
    for (const char ch : s) {
        c = static_cast<u16>(c ^ (static_cast<u8>(ch) << 8));
        for (int i = 0; i < 8; ++i) c = static_cast<u16>(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
    }
    return c;
}

// The link's device, and what wakes the thread that waits for an answer.
struct Bell {
    std::mutex mu;
    std::condition_variable cv;
    bool rung = false;
    void ring() {
        {
            const std::lock_guard l(mu);
            rung = true;
        }
        cv.notify_all();
    }
    void wait(u64 ns) {
        std::unique_lock l(mu);
        cv.wait_for(l, std::chrono::nanoseconds(ns), [this] { return rung; });
        rung = false;
    }
};

class SerialCalls : public CallLink {
public:
    explicit SerialCalls(HwLinkSpec spec) : bell_(std::make_shared<Bell>()) {
        spec.notify = [bell = bell_] { bell->ring(); };
        port_ = std::make_unique<HwLink>(std::move(spec));
    }
    ~SerialCalls() override { port_->close(); }

    bool ask(std::string_view body, std::string* told, std::string* why, int ms, const std::atomic<bool>& stop) override {
        // (0 is no number of a question's: a board just started has answered none.)
        number_ = static_cast<u8>(number_ % 255 + 1);
        const std::string frame = call_frame(static_cast<char>(number_) + std::string(body));
        u64 left = static_cast<u64>(ms) * kMs, sent = 0, last = now_ns();
        bool out = false;
        came_.clear();
        while (!stop) {
            const HwLink::Look l = port_->take();
            if (l.state == HwLink::kClosed) return *why = l.why, false;
            const u64 now = now_ns(), passed = now - last;
            last = now;
            if (l.state != HwLink::kOpen) {  // (not its fault: a flash has the port, or it is on its way)
                was_open_ = out = false;
                if (l.state != HwLink::kLent) left -= std::min(left, passed);
            } else {
                if (!was_open_) was_open_ = again_ = true;
                left -= std::min(left, passed);
                if (!out || now - sent > kAgainMs * kMs) port_->send(frame), out = true, sent = now;
            }
            came_ += l.data;
            for (std::string bytes; call_frame_next(&came_, &bytes);)
                if (bytes.size() >= 2 && static_cast<u8>(bytes[0]) == number_) return *told = bytes.substr(1), true;
            if (!l.refused.empty()) return *why = l.refused, false;
            if (!left) break;
            bell_->wait(std::min<u64>(left, 50 * kMs));
        }
        return *why = was_open_ ? "the board does not answer" : "the port is not there", false;
    }
    bool opened_again() override { return std::exchange(again_, false); }
    void rest() override {
        const HwLink::Look l = port_->take();  // (what a board says unasked is passed over)
        if (l.state != HwLink::kOpen) was_open_ = false;
        else if (!was_open_) was_open_ = again_ = true;
    }
    void open() override { port_->open(); }
    void let_go(std::function<void()> gone) override { port_->let_go(std::move(gone)); }
    void close(const std::string& why) override { port_->close(why); }
    bool held() const override { return port_->held(); }

private:
    std::shared_ptr<Bell> bell_;
    std::unique_ptr<HwLink> port_;
    std::string came_;
    u8 number_ = 0;
    bool was_open_ = false;
    bool again_ = false;
};

class ProbeCalls : public CallLink {
public:
    explicit ProbeCalls(CallProbe p) : p_(std::move(p)), bell_(std::make_shared<Bell>()) {
        if (p_.server.argv.empty()) return;
        p_.server.notify = [bell = bell_] { bell->ring(); };
        server_ = std::make_unique<HwLink>(p_.server);
    }
    ~ProbeCalls() override {  // (on the asking thread: the board left running, its gdb server told so)
        memory_.reset();
        if (server_) server_->close();
    }

    bool ask(std::string_view body, std::string* told, std::string* why, int ms, const std::atomic<bool>& stop) override {
        u64 left = static_cast<u64>(ms) * kMs, last = now_ns(), pause = kFirst;
        bool asked = false;
        std::string no = "the board does not answer";
        while (!stop) {
            const u64 now = now_ns(), passed = now - last;
            last = now;
            rest();
            if (server_ && server_->closed()) return *why = server_->take().why, false;
            const bool here = memory_ != nullptr;
            if (!lost_.empty()) {
                left -= std::min(left, passed);
                no = lost_;
            } else if (here) {
                left -= std::min(left, passed);
                if (!found_) asked = false;
                const int r = !found_ ? find(&no) : asked ? look(told, &no) : put(body, &asked, &no);
                if (r > 0) return true;
                if (r < 0) return *why = no, false;
            }
            if (!left) break;
            // (What the first look finds no answer to is given a little longer each time.)
            if (!here || !found_) bell_->wait(20 * kMs);
            else if (asked) bell_->wait(std::min(pause, left));
            if (asked) pause = std::min<u64>(pause * 3 / 2, 5 * kMs);
        }
        // (Another program may be there by now, its mailbox elsewhere.)
        found_ = false, memory_.reset(), looked_ = 0;
        return *why = no, false;
    }
    bool opened_again() override { return std::exchange(again_, false); }
    void rest() override {
        std::function<void()> gone;
        bool lent;
        {
            const std::lock_guard l(mu_);
            gone.swap(gone_);
            lent = lent_;
        }
        const bool there = !lent && (!server_ || server_->take().state == HwLink::kOpen);
        if (!there) memory_.reset(), found_ = false, looked_ = 0, lost_.clear();
        else if (!memory_ && now_ns() > looked_ + 500 * kMs) {
            looked_ = now_ns(), lost_.clear();
            if (p_.box(&box_, &lost_)) memory_ = probe_memory(p_.kind, p_.end, box_.big, p_.dial), again_ = true;
        }
        if (!gone) return;
        if (server_) return server_->let_go(std::move(gone));
        held_ = false;
        gone();
    }
    void open() override {
        {
            const std::lock_guard l(mu_);
            lent_ = false;
        }
        held_ = true;
        if (server_) server_->open();
        bell_->ring();
    }
    void let_go(std::function<void()> gone) override {
        {
            const std::lock_guard l(mu_);
            lent_ = true, gone_ = std::move(gone);
        }
        bell_->ring();
    }
    void close(const std::string& why) override {
        if (server_) server_->close(why);
        else held_ = false;
    }
    bool held() const override { return server_ ? server_->held() : held_.load(); }

private:
    static constexpr u64 kFirst = kMs / 5;
    static constexpr u32 kHead = 24, kWith = 56;  // the box's bytes before `ask`; the answer's read with its number
    u32 word(std::string_view b) const {
        u32 v = 0;
        for (size_t i = 0; i < 4; ++i) v |= static_cast<u32>(static_cast<u8>(b[box_.big ? 3 - i : i])) << (8 * i);
        return v;
    }
    std::string bytes(u32 v) const {
        std::string b;
        for (size_t i = 0; i < 4; ++i) b += static_cast<char>(v >> (8 * (box_.big ? 3 - i : i)));
        return b;
    }
    // Each gives 1 done, 0 not yet, -1 it cannot be (and why).
    int find(std::string* why) {
        std::string b;
        if (!memory_->read(box_.at, kHead, &b, why)) return 0;  // (a server that is still starting refuses)
        if (!b.starts_with("blit board 1")) return *why = "the board's program has no mailbox of blit's where its ELF says: is this ELF what runs there?", 0;
        room_ = word(std::string_view(b).substr(16));
        if (room_ < 16 || room_ > 65535 || room_ % 4) return *why = "the board's mailbox is not one blit wrote", -1;
        if (!memory_->read(box_.at + kHead + room_, 4, &b, why)) return 0;
        const u16 there = static_cast<u16>(word(b) >> 16);
        number_ = there;
        found_ = true;
        return 0;
    }
    int put(std::string_view body, bool* asked, std::string* why) {
        if (!p_.server.gate || !p_.server.gate->open()) return *why = "hardware is not armed for scripts", -1;
        std::string b = std::string(1, '\0') + std::string(body);
        if (b.size() > room_) return *why = "the board's program has room for " + std::to_string(room_) + " bytes (BLIT_BOARD_ROOM), and this takes " + std::to_string(b.size()), -1;
        number_ = static_cast<u16>(number_ % 65535 + 1);
        const u32 n = static_cast<u32>(number_) << 16 | static_cast<u32>(b.size());
        b.resize((b.size() + 3) & ~size_t{3});
        if (!memory_->hold(why)) return 0;
        *asked = memory_->write(box_.at + kHead, b, why) && memory_->write(box_.at + 20, bytes(n), why);
        memory_->go();
        if (*asked) *why = "the board does not answer";
        return 0;
    }
    int look(std::string* told, std::string* why) {
        std::string b, no;
        const u64 at = box_.at + kHead + room_;
        const u32 with = std::min(kWith, room_);
        if (!memory_->hold(&no)) return *why = no, 0;
        bool ok = memory_->read(at, 4 + with, &b, &no);
        const u32 n = ok ? word(b) : 0, size = n & 0xffff;
        const bool there = ok && n >> 16 == number_;
        if (there && size > with) {
            std::string more;
            ok = memory_->read(at + 4 + with, ((std::min(size, room_) + 3) & ~3u) - with, &more, &no);
            b += more;
        }
        memory_->go();
        if (!ok) return *why = no, 0;
        if (!there) return 0;
        if (size < 2) return *why = "the board's answer is empty", -1;
        *told = b.substr(5, size - 1);
        return 1;
    }

    CallProbe p_;
    std::shared_ptr<Bell> bell_;
    std::unique_ptr<HwLink> server_;
    std::mutex mu_;
    bool lent_ = true;  // (until it is opened)
    std::function<void()> gone_;
    std::atomic<bool> held_{false};
    // The asking thread's:
    std::unique_ptr<ProbeMemory> memory_;
    CallProbe::Box box_;
    std::string lost_;  // why it is not known where that is
    u64 looked_ = 0;
    bool found_ = false, again_ = false;
    u32 room_ = 0;
    u16 number_ = 0;
};

}  // namespace

std::unique_ptr<CallLink> call_link_serial(HwLinkSpec spec) { return std::make_unique<SerialCalls>(std::move(spec)); }
std::unique_ptr<CallLink> call_link_probe(CallProbe probe) { return std::make_unique<ProbeCalls>(std::move(probe)); }

std::string call_frame(std::string_view bytes) {
    const u16 c = crc(bytes);
    std::string b(bytes), out(1, '\0');
    b += static_cast<char>(c >> 8), b += static_cast<char>(c);
    for (size_t at = 0;;) {
        size_t run = 0;
        while (at + run < b.size() && run < 254 && b[at + run]) ++run;
        out += static_cast<char>(run + 1);
        out.append(b, at, run);
        at += run;
        if (at >= b.size()) break;
        if (run < 254 && ++at == b.size()) {
            out += '\1';
            break;
        }
    }
    return out + '\0';
}

bool call_frame_next(std::string* came, std::string* bytes) {
    if (came->size() > kMostCame) came->erase(0, came->size() - kMostCame);
    for (;;) {
        const size_t end = came->find('\0');
        if (end == std::string::npos) return false;
        const std::string in = came->substr(0, end);
        came->erase(0, end + 1);
        bytes->clear();
        bool ok = !in.empty();
        for (size_t i = 0; ok && i < in.size();) {
            const size_t code = static_cast<u8>(in[i++]);
            if (i + code - 1 > in.size()) ok = false;
            else {
                bytes->append(in, i, code - 1);
                i += code - 1;
                if (code < 255 && i < in.size()) *bytes += '\0';
            }
        }
        if (!ok || bytes->size() < 3) continue;
        const u16 c = static_cast<u16>(static_cast<u8>((*bytes)[bytes->size() - 2]) << 8 | static_cast<u8>(bytes->back()));
        bytes->resize(bytes->size() - 2);
        if (crc(*bytes) == c) return true;
    }
}

}  // namespace blit
