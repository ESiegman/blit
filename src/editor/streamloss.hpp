#pragma once
// What a board's stream did not deliver (RTT, SWO): how much, when, and how
// it is known. Four ways, each as good as what it is from:
//
//   - the stream's own packets: SystemView's OVERFLOW says how many it could
//     not send (sysview.hpp), the ITM's overflow packet that at least one
//     was lost (itm.hpp);
//   - its text: a logger that counts what it had no room for says so in a
//     line of its own (kDropLines: Zephyr's, the Linux kernel's);
//   - its frames: defmt-print passes over one that is cut short;
//   - an RTT channel's ring, looked at beside its reader (RttRingWatch): its
//     control block says how full it is and what the firmware does when it
//     is full (SEGGER_RTT.h: skip, trim or wait). Nothing in it counts what
//     was skipped, so that is worked out: the ring stood still with data in
//     it, went on as soon as some had been read, and at the pace the
//     firmware had been writing, that long was worth so many bytes. (Looked
//     at too seldom to see it fill, on a busy machine or a slow link, it may
//     have written faster than was seen: then that is the least it lost.)
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct StreamLoss {
    enum Unit : u8 { kBytes, kPackets, kMessages, kFrames };
    enum Sure : u8 { kExact, kAtLeast, kAbout };
    u64 ns = 0;      // when it began, by the wall clock
    u64 for_ns = 0;  // how long it went on (0: not known, or at once)
    u64 much = 0;    // (0: not known)
    Unit unit = kBytes;
    Sure sure = kExact;
    std::string why;  // "the RTT buffer was full"
    u64 noted = 0;   // when it was known, and noted in the stream's tab
};
// "about 2.1 KB", "at least 3 packets", "an unknown amount".
std::string loss_much(const StreamLoss& l);
// "about 2.1 KB over 240 ms: the RTT buffer was full".
std::string loss_words(const StreamLoss& l);

// A stream's losses, and their sum by unit.
class LossBook {
public:
    void add(StreamLoss l);
    bool any() const { return count_ != 0; }
    u64 count() const { return count_; }
    const std::deque<StreamLoss>& losses() const { return losses_; }  // (the last 200)
    // "about 2.1 KB", "at least 3 packets, 5 messages".
    std::string sum() const;
    void clear() { *this = {}; }

private:
    std::deque<StreamLoss> losses_;
    StreamLoss sums_[4];
    bool have_[4] = {};
    u64 count_ = 0;
};

// Losses that come many a second gathered into one a second at most: the
// first at once, then what has gathered.
class LossGather {
public:
    explicit LossGather(u64 every_ns = 1'000'000'000) : every_(every_ns) {}
    void add(const StreamLoss& l);
    // What is due by now (false: nothing); all there is, with `end`.
    bool take(u64 now, StreamLoss* out, bool end = false);

private:
    u64 every_, last_ = 0;
    StreamLoss held_;
    bool holds_ = false;
};

// The lines of a text in which the firmware itself says what it dropped.
class LossLines {
public:
    void feed(std::string_view bytes, u64 ns, std::vector<StreamLoss>* out);

private:
    std::string line_;
};

// ---------------------------------------------------------------- an RTT channel's ring

struct RttRing {
    enum Mode : u8 { kSkip, kTrim, kWait, kOther };
    u64 size = 0, wr = 0, rd = 0;
    Mode mode = kSkip;
    u64 used() const { return size ? (wr + size - rd) % size : 0; }
};
// The control block's up-channels, from its bytes (`ptr`: a pointer's size
// there); empty when they are none (not made yet by the program).
std::vector<RttRing> rtt_rings(std::string_view block, u32 ptr);
// How many bytes of it hold `channels` up-channels.
u32 rtt_rings_size(int channels, u32 ptr);

class RttRingWatch {
public:
    // The ring as read at `ns`; a loss that has ended (or gone on for five
    // seconds) added to `out`.
    void take(const RttRing& r, u64 ns, std::vector<StreamLoss>* out);
    // Whether it is worth looking at again at once: it is filling up, or
    // has just stopped with data in it, or been read after it had.
    bool close(u64 ns) const { return ns < close_until_; }
    const RttRing& ring() const { return last_; }
    u64 most() const { return most_; }        // the most it has held
    u64 waited() const { return waited_; }    // (kWait: how long the firmware has waited for room, ns)

private:
    static constexpr u64 kResume = 20'000'000, kClose = 200'000'000;
    struct Pace {
        double bytes = 0, ns = 0;
        double of() const { return ns > 0 ? bytes / ns : 0; }
        void add(const Pace& p) {  // (the older counts less: by half after some 200 ms of writing)
            const double keep = p.ns > 0 ? 3e8 / (3e8 + p.ns) : 1;
            bytes = bytes * keep + p.bytes, ns = ns * keep + p.ns;
        }
    };
    void add(const Pace& p) {
        pace_.add(p);
        if (!from_) return;
        quiet_ += p.ns;
        if (p.bytes > 0) under_.bytes += p.bytes, under_.ns += std::exchange(quiet_, 0);
    }
    void pause(u64 ns) { add({0, static_cast<double>(ns)}); }  // (it only had nothing to write: its pace takes that in)
    // The best that is known of its pace: as it wrote between the stops of
    // the loss under way (it may have been quieter before), else lately.
    double pace() const { return under_.ns >= 1e7 ? under_.of() : pace_.bytes > 0 ? pace_.of() : part_.of(); }
    RttRing last_;
    u64 ns_ = 0, most_ = 0, waited_ = 0, close_until_ = 0;
    Pace pace_, part_, next_;               // the pace the firmware writes at while it can; from looks that caught it standing too; the last look's
    bool next_cut_ = false;
    u64 silent_ = 0;                        // (it has had nothing to write for that long)
    u64 still_since_ = 0, still_room_ = 0;  // it has stood with data in it since then, with that much room
    u64 read_at_ = 0, stood_from_ = 0;      // some was read then, after it had stood since then
    // The loss under way.
    u64 from_ = 0, to_ = 0, stood_ = 0;  // (from the first stop to the end of the last; how long in all)
    Pace under_;                         // (written between them, none of it forgotten)
    u64 leap_ = 0;                       // the most written from one look to the next, since shortly before it
    double quiet_ = 0;                   // (it has written nothing since for that long: no part of that unless it goes on)
};

}  // namespace blit
