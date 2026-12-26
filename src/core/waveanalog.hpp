#pragma once
// A lane drawn as a plot (the wave tab's plots): its changes as
// numbers (a bus read unsigned, signed, in fixed point or as a float, a real as it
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
// The same, a bus's bits read as a float's (16, 32 or 64 of them; of
// another width, as they are); false for a NaN or an infinity too.
bool wave_float(const Lane& lane, u64 i, double* out);
float half_to_float(u32 bits);

class WaveRange {
public:
    static constexpr u32 kFan = 16;

    WaveRange(bool sign, u8 frac, bool real = false) : sign_(sign), real_(real), frac_(frac) {}  // (real: a bus's bits a float's)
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
    bool number(const Lane& lane, u64 i, double* out) const { return real_ ? wave_float(lane, i, out) : wave_number(lane, i, sign_, frac_, out); }

    bool sign_ = false, real_ = false;
    u8 frac_ = 0;
    u64 n_ = 0;
    // Level k (from 0): node j the least and greatest of changes [j * 16^(k+1), (j + 1) * 16^(k+1)); NaN where none has a number.
    std::vector<std::vector<double>> lo_, hi_;
};

}  // namespace blit
