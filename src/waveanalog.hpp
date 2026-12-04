#pragma once
// A lane drawn as a line (the wave tab's analog rows): its changes as
// numbers (a bus read unsigned, signed or in fixed point, a real as it
// is), and their least and greatest over any stretch of changes, from a
// pyramid of blocks: 16 changes, 16 of those, and so on, so that a pixel
// column over millions of changes asks a few dozen. Built once over a lane
// and carried on as the lane grows (a dump followed): `extended` makes a
// new one, so that the tile painters keep reading the one they have.
// Knows no window.
#include <memory>
#include <vector>

#include "timeline.hpp"

namespace blit {

// Change i of a lane as a number; false for x or z (or a lane of text or events).
bool wave_number(const Lane& lane, u64 i, bool sign, u8 frac, double* out);

class WaveRange {
public:
    static constexpr u32 kFan = 16;

    WaveRange(bool sign, u8 frac) : sign_(sign), frac_(frac) {}
    bool sign() const { return sign_; }
    u8 frac() const { return frac_; }
    u64 size() const { return n_; }  // the changes it covers

    // A copy carried on to the lane's changes now (the caller holds the
    // wave's lock, shared): itself, if there are none new.
    std::shared_ptr<const WaveRange> extended(const std::shared_ptr<const WaveRange>& self, const Lane& lane) const;
    // The least and greatest of changes [a, b) (those with numbers); false
    // if none has one. (b at most size(), or the lane's: past size() each is read.)
    bool span(const Lane& lane, u64 a, u64 b, double* lo, double* hi) const;

private:
    void grow(const Lane& lane);

    bool sign_ = false;
    u8 frac_ = 0;
    u64 n_ = 0;
    // Level k (from 0): node j the least and greatest of changes [j * 16^(k+1), (j + 1) * 16^(k+1)); NaN where none has a number.
    std::vector<std::vector<double>> lo_, hi_;
};

}  // namespace blit
