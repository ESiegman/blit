#include "streamloss.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace blit {

namespace {

// A logger's line that counts what it dropped: the number between the two.
struct DropLine {
    std::string_view before, after, why;
};
constexpr DropLine kDropLines[] = {
    {"--- ", " messages dropped ---", "Zephyr's log had no room for them"},  // (log_output.c, log_output_dropped_process)
    {"** ", " printk messages dropped **", "the kernel's log had no room for them"},  // (printk.c, console_prepend_dropped)
};

std::string size_words(u64 n) {
    char b[32];
    if (n < 1024) std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(n));
    else if (n < 1024 * 1024) std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(n) / 1024);
    else std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(n) / (1024 * 1024));
    return b;
}

}  // namespace

std::string loss_much(const StreamLoss& l) {
    if (!l.much) return "an unknown amount";
    const std::string sure = l.sure == StreamLoss::kAbout ? "about " : l.sure == StreamLoss::kAtLeast ? "at least " : "";
    if (l.unit == StreamLoss::kBytes) return sure + size_words(l.much);
    static const char* const kOne[] = {"", "packet", "message", "frame"};
    return sure + std::to_string(l.much) + " " + kOne[l.unit] + (l.much == 1 ? "" : "s");
}

std::string loss_words(const StreamLoss& l) {
    std::string s = loss_much(l);
    if (const u64 ms = l.for_ns / 1'000'000; ms >= 10'000) s += " over " + std::to_string(ms / 1000) + " s";
    else if (ms) s += " over " + std::to_string(ms) + " ms";
    return s + (l.why.empty() ? "" : ": " + l.why);
}

void LossBook::add(StreamLoss l) {
    StreamLoss& s = sums_[l.unit];
    // (A sum is as sure as the least sure of its parts; one of an unknown amount makes it "at least".)
    const StreamLoss::Sure sure = l.much ? l.sure : StreamLoss::kAtLeast;
    s.sure = have_[l.unit] ? std::max(s.sure, sure) : sure;
    s.unit = l.unit;
    s.much += l.much;
    have_[l.unit] = true;
    ++count_;
    losses_.push_back(std::move(l));
    if (losses_.size() > 200) losses_.pop_front();
}

std::string LossBook::sum() const {
    std::string out;
    for (size_t i = 0; i < std::size(sums_); ++i)
        if (have_[i]) out += (out.empty() ? "" : ", ") + loss_much(sums_[i]);
    return out;
}

void LossGather::add(const StreamLoss& l) {
    if (!holds_) {
        held_ = l, holds_ = true;
        return;
    }
    held_.much += l.much;
    held_.sure = std::max(held_.sure, l.sure);
    held_.for_ns = std::max(held_.ns + held_.for_ns, l.ns + l.for_ns) - held_.ns;
}

bool LossGather::take(u64 now, StreamLoss* out, bool end) {
    if (!holds_ || (!end && last_ && now < last_ + every_)) return false;
    *out = std::move(held_);
    holds_ = false;
    last_ = now;
    return true;
}

void LossLines::feed(std::string_view bytes, u64 ns, std::vector<StreamLoss>* out) {
    while (!bytes.empty()) {
        const size_t nl = bytes.find('\n');
        line_.append(bytes.substr(0, nl));
        if (line_.size() > 512) line_.erase(0, line_.size() - 256);  // (no such line is that long)
        if (nl == std::string_view::npos) return;
        bytes.remove_prefix(nl + 1);
        for (const DropLine& d : kDropLines) {
            const size_t at = line_.find(d.before);
            if (at == std::string::npos) continue;
            const char* const from = line_.data() + at + d.before.size();
            u64 n = 0;
            const auto [p, ec] = std::from_chars(from, line_.data() + line_.size(), n);
            if (ec != std::errc() || !n || !std::string_view(line_).substr(static_cast<size_t>(p - line_.data())).starts_with(d.after)) continue;
            out->push_back({ns, 0, n, StreamLoss::kMessages, StreamLoss::kExact, std::string(d.why)});
        }
        line_.clear();
    }
}

// ---------------------------------------------------------------- an RTT channel's ring

namespace {
// SEGGER_RTT_CB: its ID (16 bytes), how many up- and down-buffers, then the
// up-buffers: a name's and a buffer's address, SizeOfBuffer, WrOff, RdOff,
// Flags (each 32 bits).
constexpr size_t kBlockHead = 24;
constexpr size_t ring_size(u32 ptr) { return 2 * static_cast<size_t>(ptr) + 16; }
}  // namespace

u32 rtt_rings_size(int channels, u32 ptr) { return static_cast<u32>(kBlockHead + ring_size(ptr) * static_cast<size_t>(std::max(channels, 0))); }

std::vector<RttRing> rtt_rings(std::string_view b, u32 ptr) {
    auto word = [&](size_t at) {
        u32 v = 0;
        for (size_t i = 4; i-- > 0;) v = v << 8 | static_cast<u8>(b[at + i]);
        return v;
    };
    std::vector<RttRing> out;
    if (b.size() < kBlockHead || !b.starts_with("SEGGER RTT")) return out;
    const u32 up = word(16);
    for (size_t i = 0; i < std::min<u32>(up, 64); ++i) {
        const size_t at = kBlockHead + i * ring_size(ptr) + 2 * static_cast<size_t>(ptr);
        if (at + 16 > b.size()) break;
        RttRing r;
        r.size = word(at), r.wr = word(at + 4), r.rd = word(at + 8);
        const u32 mode = word(at + 12) & 3;
        r.mode = mode == 0 ? RttRing::kSkip : mode == 1 ? RttRing::kTrim : mode == 2 ? RttRing::kWait : RttRing::kOther;
        if (r.wr >= r.size || r.rd >= r.size) r = {};  // (not set up, or a chip still starting)
        out.push_back(r);
    }
    return out;
}

void RttRingWatch::take(const RttRing& r, u64 ns, std::vector<StreamLoss>* out) {
    const RttRing was = last_;
    const u64 before = ns_;
    last_ = r, ns_ = ns;
    auto finish = [&] {
        if (from_) {
            StreamLoss l;
            l.ns = from_, l.for_ns = to_ - from_;
            l.much = static_cast<u64>(std::llround(pace() * static_cast<double>(stood_)));
            l.sure = 2 * leap_ >= was.size ? StreamLoss::kAtLeast : StreamLoss::kAbout;
            l.why = "the RTT buffer (" + size_words(last_.size ? last_.size : was.size) + ") was full";
            out->push_back(std::move(l));
        }
        from_ = to_ = stood_ = leap_ = 0, under_ = {}, quiet_ = 0;
    };
    if (from_ && (ns > to_ + 500'000'000 || ns > from_ + 5'000'000'000)) finish();
    if (!r.size || !before || was.size != r.size || ns <= before) {  // (the first reading, or another program's ring)
        still_since_ = read_at_ = 0;
        pace_ = part_ = {};
        next_ = {};
        return;
    }
    most_ = std::max(most_, r.used());
    const u64 wrote = (r.wr + r.size - was.wr) % r.size;
    const bool drained = r.rd != was.rd;
    leap_ = from_ || still_since_ || read_at_ ? std::max(leap_, wrote) : wrote;
    if ((wrote || drained) && 2 * std::max(was.used(), r.used()) >= r.size) close_until_ = ns + kClose;  // (it may fill before the next look)
    // It stood that long, and went on as soon as some had been read: the
    // firmware had something to write, and no room. (One that had nothing to
    // say would not go on just then; nor does it count when the room there
    // was would have held what that long was worth.)
    auto stood = [&](u64 since, u64 until) {
        const double now = pace();
        if (now > 0 && now * static_cast<double>(until - since) <= static_cast<double>(still_room_)) return pause(until - since);
        if (r.mode == RttRing::kWait) {
            waited_ += until - since;
            return;
        }
        if (!from_) from_ = since;
        to_ = until, stood_ += until - since;
    };
    // (The time it takes to fill up again is what says the firmware's pace; a
    // look that caught it standing for a part of the time says less.)
    bool cut = false;
    if (next_.ns > 0) {
        const bool full = !wrote && !drained && was.used();
        if (full || next_cut_) part_.add(next_);
        else add(next_);
        next_ = {};
    }
    if (still_since_ && drained) {
        close_until_ = ns + kClose;
        if (wrote) stood(still_since_, before), cut = true;
        else read_at_ = ns, stood_from_ = still_since_;
        still_since_ = 0;
    } else if (read_at_ && (wrote || ns > read_at_ + kResume)) {
        if (ns <= read_at_ + kResume) stood(stood_from_, read_at_), cut = true;
        read_at_ = 0;  // (else it had said all it had to)
    } else if (still_since_ && wrote) {
        pause(before - still_since_);
        still_since_ = 0;
    } else if (!still_since_ && !read_at_ && !wrote && !drained && was.used()) {
        still_since_ = before, still_room_ = was.size - 1 - was.used();
        close_until_ = ns + kClose;
    }
    if (still_since_ || read_at_) return;
    // (It wrote, or had nothing to write: its pace. A long silence is no part of it.)
    silent_ = wrote || r.used() ? 0 : silent_ + (ns - before);
    if (silent_ < 60'000'000) next_ = {static_cast<double>(wrote), static_cast<double>(ns - before)}, next_cut_ = cut;
}

}  // namespace blit
