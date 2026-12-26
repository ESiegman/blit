#include "waveanalog.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace blit {

namespace {

// A bus wider than 64 bits as the double nearest to it: the 64 bits from its
// highest one down, a small value's as well as a large one's, and whether
// anything is under them. False with x or z in it.
bool wide_number(const Lane& lane, u64 i, bool sign, double* out) {
    const u32 n = lane.width();
    const bool neg = sign && lane.bits(i, n - 1, 1) != 0;
    u64 lead = 0, under = 0, last = 0;  // (the highest word that is not 0, the one below it, the one before this)
    u32 at = 0;
    bool rest = false, below = false, carry = neg;  // (rest: a bit under those two; below: one under `last`)
    for (u32 from = 0; from < n; from += 64) {
        const u32 take = std::min(64u, n - from);
        if (lane.xz(i, from, take) != 0) return false;
        u64 w = lane.bits(i, from, take);
        if (neg) {  // (its size: two's complement, a word at a time)
            w = ~w + (carry ? 1 : 0), carry = carry && w == 0;
            if (take < 64) w &= (u64{1} << take) - 1;
        }
        if (w) lead = w, under = last, rest = below, at = from;
        below = below || last != 0, last = w;
    }
    if (const int up = lead ? std::countl_zero(lead) : 0; up > 0 && at > 0) {
        lead = lead << up | under >> (64 - up);
        rest = rest || under << up != 0;
        at -= static_cast<u32>(up);
    } else {
        rest = rest || under != 0;
    }
    const double d = std::ldexp(static_cast<double>(rest ? lead | 1 : lead), static_cast<int>(at));  // (| 1: rounded as the whole of it would be)
    *out = neg ? -d : d;
    return true;
}

}  // namespace

bool wave_number(const Lane& lane, u64 i, bool sign, u8 frac, double* out) {
    if (i >= lane.size()) return false;
    if (lane.kind() == LaneKind::kReal) {
        *out = lane.real(i);
        return std::isfinite(*out);
    }
    if (lane.kind() != LaneKind::kBits) return false;
    const u32 n = lane.width();
    double d = 0;
    if (n > 64) {
        if (!wide_number(lane, i, sign, &d)) return false;
    } else {
        if (lane.xz(i, 0, n) != 0) return false;
        const u64 v = lane.bits(i, 0, n);
        if (sign && n > 0 && (v >> (n - 1)) & 1) d = static_cast<double>(static_cast<i64>(n == 64 ? v : v | (~0ull << n)));
        else d = static_cast<double>(v);
    }
    if (frac) d = std::ldexp(d, -static_cast<int>(frac));
    *out = d;
    return std::isfinite(d);  // (a bus of more than 1024 bits can hold more than a double does)
}

float half_to_float(u32 h) {
    const u32 sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31) v = man ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    else v = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

bool wave_float(const Lane& lane, u64 i, double* out) {
    if (lane.kind() != LaneKind::kBits || (lane.width() != 16 && lane.width() != 32 && lane.width() != 64)) return wave_number(lane, i, false, 0, out);
    if (i >= lane.size() || lane.xz(i, 0, lane.width())) return false;
    const u64 low = lane.bits(i, 0, lane.width());
    *out = lane.width() == 64 ? std::bit_cast<double>(low) : lane.width() == 32 ? std::bit_cast<float>(static_cast<u32>(low)) : half_to_float(static_cast<u32>(low));
    return std::isfinite(*out);
}

namespace {
constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
}

void WaveRange::grow(const Lane& lane) {
    const u64 n = lane.size();
    if (n <= n_) return;
    // Level 0 from the changes; each level above from the one below: the nodes that are whole now.
    for (size_t k = 0;; ++k) {
        const u64 below = k == 0 ? n : lo_[k - 1].size();
        const u64 whole = below / kFan;
        if (whole == 0) break;
        if (lo_.size() <= k) lo_.emplace_back(), hi_.emplace_back();
        std::vector<double>& lo = lo_[k];
        std::vector<double>& hi = hi_[k];
        for (u64 j = lo.size(); j < whole; ++j) {
            double a = kNone, b = kNone;
            for (u64 c = j * kFan; c < (j + 1) * kFan; ++c) {
                double x = 0, y = 0;
                if (k == 0) {
                    if (!number(lane, c, &x)) continue;
                    y = x;
                } else {
                    x = lo_[k - 1][c], y = hi_[k - 1][c];
                    if (std::isnan(x)) continue;
                }
                a = std::isnan(a) ? x : std::min(a, x);
                b = std::isnan(b) ? y : std::max(b, y);
            }
            lo.push_back(a), hi.push_back(b);
        }
    }
    n_ = n;
}

std::shared_ptr<const WaveRange> WaveRange::extended(const std::shared_ptr<const WaveRange>& self, const Lane& lane) const {
    if (lane.size() <= n_) return self;
    auto r = std::make_shared<WaveRange>(*this);
    r->grow(lane);
    return r;
}

bool WaveRange::span(const Lane& lane, u64 a, u64 b, double* lo, double* hi) const {
    b = std::min(b, lane.size());
    double l = kNone, h = kNone;
    auto take = [&](double x, double y) {
        if (std::isnan(x)) return;
        l = std::isnan(l) ? x : std::min(l, x);
        h = std::isnan(h) ? y : std::max(h, y);
    };
    auto change = [&](u64 i) {
        double x = 0;
        if (number(lane, i, &x)) take(x, x);
    };
    // (Past what the pyramid covers: each change.)
    if (b > n_) {
        for (u64 i = std::max(a, n_); i < b; ++i) change(i);
        b = std::max(a, n_);
    }
    // Level by level: the ends one at a time until they meet a node's edge, then the nodes above.
    for (size_t k = 0; a < b; ++k) {
        while (a < b && a % kFan) {
            if (k == 0) change(a);
            else take(lo_[k - 1][a], hi_[k - 1][a]);
            ++a;
        }
        while (a < b && b % kFan) {
            --b;
            if (k == 0) change(b);
            else take(lo_[k - 1][b], hi_[k - 1][b]);
        }
        if (a >= b) break;
        if (k >= lo_.size()) {  // (no level above: these one by one)
            for (u64 j = a; j < b; ++j) {
                if (k == 0) change(j);
                else take(lo_[k - 1][j], hi_[k - 1][j]);
            }
            break;
        }
        a /= kFan, b /= kFan;
    }
    if (std::isnan(l)) return false;
    *lo = l, *hi = h;
    return true;
}

}  // namespace blit
