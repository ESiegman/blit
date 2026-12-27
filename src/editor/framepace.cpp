// When frames begin and how far what moves goes in each (framepace.hpp).
#include "framepace.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

constexpr u64 kFirstStepNs = 8'000'000;  // what moves goes this far in its first frame, with no display known
constexpr u64 kLongestStepNs = 50'000'000;  // after a stall it goes on from where it was, not from where it would be
constexpr u64 kLinkFreshNs = 100'000'000;  // a refresh told of says when the next ones are for this long
constexpr u64 kShownFreshNs = 5'000'000'000;  // and one a frame was shown at, for this long
constexpr u64 kHeldNs = 1'000'000;  // a wait this long is for the display
constexpr u64 kAhead = 4;  // refreshes
constexpr double kPull = 0.1;  // how much of its distance to the clock the motion makes up in a frame

i64 since(u64 a, u64 b) { return static_cast<i64>(a) - static_cast<i64>(b); }
double ratio(u64 a, u64 b) { return static_cast<double>(a) / static_cast<double>(b); }

}  // namespace

u32 FramePacer::fade_refreshes(u64 period_ns) {
    if (!period_ns) return 1;
    return std::max(1u, static_cast<u32>(1e9 / 55 / static_cast<double>(period_ns)));
}

void FramePacer::display(u64 fastest_ns, u64 slowest_ns) {
    if (fastest_ns == said_ns_ && slowest_ns == slowest_ns_) return;  // (the same: what was measured stands)
    said_ns_ = period_ns_ = fastest_ns;
    slowest_ns_ = slowest_ns;
    variable_ = ratio(slowest_ns, std::max<u64>(fastest_ns, 1)) > 1.05;
    link_ns_ = link_at_ns_ = 0;
    told_ = false;
    odd_ = 0;
    begun_ns_ = clock_ns_ = 0;
    gap_count_ = 0;
    last_shown_ns_ = 0;
}

void FramePacer::refresh(u64 at_ns, u64 period_ns) {
    if (!at_ns || !period_ns) return;
    // The refresh nearest to the one told of, counted from one known of.
    const auto from = [&](u64 known) {
        return static_cast<u64>(static_cast<i64>(known) + std::llround(static_cast<double>(since(at_ns, known)) / static_cast<double>(period_ns)) * static_cast<i64>(period_ns));
    };
    // (A rate that varies does not keep to them over a rest.)
    if (last_shown_ns_ && since(at_ns, last_shown_ns_) < static_cast<i64>(variable_ ? kLinkFreshNs : kShownFreshNs)) {
        at_ns = from(last_shown_ns_);  // (frames are shown at none but the real ones)
    } else if (link_at_ns_ && link_ns_ == period_ns && since(at_ns, link_at_ns_) < static_cast<i64>(kLinkFreshNs)) {
        const u64 next = from(link_at_ns_);
        const bool odd = static_cast<u64>(std::llabs(since(at_ns, next))) > period_ns / 16;
        odd_ = odd ? odd_ + 1 : 0;
        if (odd && odd_ < 4) at_ns = next;  // (and after that they are what counts)
        else odd_ = 0;
    }
    told_ = true;
    link_at_ns_ = at_ns;
    link_ns_ = period_ns;
}

void FramePacer::motion(Motion m) {
    motion_ = m;
    if (m != Motion::kNone) return;
    clock_ns_ = 0;
    follows_ = false;
    link_ns_ = link_at_ns_ = 0;  // (its display link rests too)
    odd_ = 0;
}

// The time from one frame to the next, a whole number of refreshes.
u64 FramePacer::gap_ns() const {
    const u64 gap = motion_ == Motion::kFade ? period_ns_ * fade_refreshes(period_ns_) : period_ns_;
    if (!link_ns_) return gap;
    return link_ns_ * std::max<u64>(1, static_cast<u64>(std::llround(ratio(gap, link_ns_))));
}

// The next frame's turn: a gap after the last one's, counted from that turn
// and not from when it was taken, so that being a little early or late never
// adds up to a frame too many or too few; moved to just after a refresh
// where those are known. (To the one it follows, not the nearest: moved past
// the next one, the frame would leave that one without any.)
u64 FramePacer::next_begin(u64 gap) const {
    const u64 next = begun_ns_ + gap;
    u64 known = 0, one = link_ns_;
    if (link_ns_ && since(next, link_at_ns_) < static_cast<i64>(kLinkFreshNs)) known = link_at_ns_;
    // (A scroll's second frame, before any is told of: a frame shown before
    // the rest says as well when they are.)
    else if (told_ && !variable_ && last_shown_ns_ && since(next, last_shown_ns_) < static_cast<i64>(kShownFreshNs)) known = last_shown_ns_, one = period_ns_;
    if (!known) return next;
    const i64 after = static_cast<i64>(one / 8);
    const double off = static_cast<double>(since(next, known) - after) / static_cast<double>(one);
    return static_cast<u64>(static_cast<i64>(known) + after + static_cast<i64>(std::floor(off + 0.25)) * static_cast<i64>(one));
}

// How long before its turn a frame may begin. Those that wait for a turn on
// the screen anyway may run ahead: the window system then holds them back,
// at the rate the display really has, and one that takes long is in time.
// (Only so many: some window systems hold nothing back.)
u64 FramePacer::ahead(u64 gap) const { return queued_ && gap == period_ns() ? kAhead * gap : 0; }

u64 FramePacer::due(u64 now_ns, bool soon) const {
    if (!period_ns_ || !begun_ns_) return now_ns;
    // (Held back by the window system: once is enough. But it knows nothing
    // of a fade's fewer frames, and where the refreshes are told of, following
    // it would keep a queue of frames that filled up once full for good.)
    const u64 one = period_ns(), gap = soon ? one : gap_ns();
    if (held_ && gap == one && !link_ns_) return now_ns;
    const u64 next = next_begin(gap), early = ahead(gap);
    return next > now_ns + early ? next - early : now_ns;
}

void FramePacer::begin(u64 now_ns) {
    const u64 one = period_ns(), gap = gap_ns(), next = begun_ns_ && period_ns_ ? next_begin(gap) : 0;
    // (Too late for its turn, well before it, or held back elsewhere: the
    // turns go on from now.)
    const bool turn = next && !held_ && now_ns < next + one / 2 && next <= now_ns + ahead(gap) + one / 4;
    begun_ns_ = turn ? next : now_ns;
    began_ns_ = now_ns;
    follows_ = motion_ != Motion::kNone && clock_ns_;
}

void FramePacer::held(u64 waited_ns) { held_ = waited_ns > std::min<u64>(period_ns() / 4, kHeldNs); }

double FramePacer::advance(u64 now_ns) {
    const u64 one = period_ns(), before = stepped_ns_;
    stepped_ns_ = now_ns;
    if (!clock_ns_) {
        clock_ns_ = now_ns;
        return static_cast<double>(one ? one : kFirstStepNs) * 1e-9;
    }
    const i64 gone = since(now_ns, clock_ns_);
    // No refreshes to count in: a display that shows a frame as it comes, or
    // none at all. The same after a stall.
    if (!one || (variable_ && !link_ns_) || gone > static_cast<i64>(kLongestStepNs)) {
        clock_ns_ = now_ns;
        return static_cast<double>(std::min(now_ns - before, kLongestStepNs)) * 1e-9;
    }
    // One refresh, unless the clock says that more have gone by; and a
    // little toward the clock, so that the two never part.
    const double refreshes = static_cast<double>(gone) / static_cast<double>(one);
    const double whole = std::max(1.0, std::floor(refreshes + 0.25));
    if (refreshes - whole < -1.5) {  // (frames come faster than the display is said to show them)
        clock_ns_ = now_ns;
        return static_cast<double>(std::min(now_ns - before, kLongestStepNs)) * 1e-9;
    }
    const double step = (whole + (refreshes - whole) * kPull) * static_cast<double>(one);
    clock_ns_ += static_cast<u64>(step);
    return step * 1e-9;
}

void FramePacer::drawn(u64 frame) {
    drawn_[frame % drawn_.size()] = {.frame = frame, .at_ns = began_ns_, .gap_ns = follows_ && frame == last_drawn_ + 1 ? gap_ns() : 0, .held = held_, .lost = false};
    if (frame < last_drawn_) last_shown_ = last_shown_ns_ = 0;  // (a device made again counts from nothing)
    last_drawn_ = frame;
}

void FramePacer::shown(u64 frame, u64 at_ns) {
    Drawn& d = drawn_[frame % drawn_.size()];
    if (d.frame != frame || frame <= last_shown_) return;
    if (!at_ns) {  // (counted with the next one that was)
        d.lost = true;
        return;
    }
    measured_ = true;
    delay_ns_ = at_ns > d.at_ns ? at_ns - d.at_ns : 0;
    // The frames since the last one heard of: how long they were meant to take.
    u64 meant = 0;
    i64 lost = 0;
    bool whole = last_shown_ns_ && frame - last_shown_ < drawn_.size(), held = true;
    for (u64 f = last_shown_ + 1; whole && f <= frame; ++f) {
        const Drawn& x = drawn_[f % drawn_.size()];
        whole = x.frame == f && x.gap_ns;
        meant += x.gap_ns;
        held = held && x.held;
        lost += x.lost;
    }
    const u64 frames = frame - last_shown_, took = at_ns > last_shown_ns_ ? at_ns - last_shown_ns_ : 0;
    last_shown_ = frame;
    last_shown_ns_ = at_ns;
    const u64 one = period_ns();
    if (!whole || !meant || !one) return;
    const i64 missed = lost + std::max<i64>(0, std::llround(static_cast<double>(since(took, meant)) / static_cast<double>(one)));
    for (u64 k = 0; k < frames; ++k) late_[judged_++ % kKept] = static_cast<u8>(k + 1 == frames ? std::min<i64>(missed, 255) : 0);
    dropped_ += static_cast<u64>(missed);
    // (Only frames the window system held back tell of the display: the
    // others' gaps are those they were given here. And where the system tells
    // of the refreshes, slow frames are no slower display.)
    if (told_ || !held) return;
    gaps_[gap_count_++ % gaps_.size()] = took / std::max<u64>(1, static_cast<u64>(std::llround(ratio(meant, one))));
    measure();
}

// The display's rate from the last frames' gaps: the one nearly all of them
// have, whatever it was said to be; or, where they have none in common and
// are no whole number of refreshes, a rate that varies. (On a busy machine
// frames are heard of late, which looks like that too. But one heard of late
// leaves the next a gap shorter than any refresh, and later on the gaps are
// all one refresh again: then the rate does not vary, or it makes no
// difference now.)
void FramePacer::measure() {
    constexpr u32 kNeed = 24;
    if (gap_count_ < kNeed) return;
    std::array<u64, 32> v = gaps_;
    const u32 n = std::min<u32>(gap_count_, static_cast<u32>(v.size()));
    std::sort(v.begin(), v.begin() + n);
    const u64 mid = v[n / 2];
    if (!mid || !said_ns_) return;
    const u64 room = std::max<u64>(mid / 25, 350'000);  // (when a frame is heard of varies by some tenths of a millisecond)
    u64 sum = 0;
    u32 same = 0, between = 0, hasty = 0;
    for (u32 i = 0; i < n; ++i) {
        if (v[i] + room >= mid && v[i] <= mid + room) sum += v[i], ++same;
        const double r = ratio(v[i], said_ns_);
        const double off = std::fabs(r - std::round(r));
        const bool uneven = off > 0.15 && off * static_cast<double>(said_ns_) > 700'000;
        between += uneven && r > 1 && r < 2;
        hasty += uneven && r < 1;
    }
    const bool steady = same * 5 >= n * 4;
    const bool said_so = ratio(slowest_ns_, said_ns_) > 1.05;
    if (between * 3 >= n && hasty * 4 < between) {
        variable_ = true;
        period_ns_ = said_ns_;
    } else if (steady && (!variable_ || (!said_so && std::fabs(ratio(mid, said_ns_) - 1) < 0.05))) {
        variable_ = false;
        period_ns_ = sum / same;
    }
}

u32 FramePacer::recent_dropped() const {
    u32 sum = 0;
    for (u32 i = 0; i < recent(); ++i) sum += late_[i];
    return sum;
}

void FramePacer::forget() {
    judged_ = dropped_ = 0;
    last_shown_ns_ = 0;
    follows_ = false;
}

std::string FramePacer::describe() const {
    if (!period_ns()) return "";
    char b[64];
    auto rate = [](u64 ns) { return std::round(1e10 / static_cast<double>(ns)) / 10; };
    if (!variable_) std::snprintf(b, sizeof b, "%g Hz", rate(period_ns()));
    else if (slowest_ns_ > said_ns_) std::snprintf(b, sizeof b, "%.0f to %.0f Hz, variable", rate(slowest_ns_), rate(said_ns_));
    else std::snprintf(b, sizeof b, "up to %.0f Hz, variable", rate(said_ns_));
    return b;
}

}  // namespace blit
