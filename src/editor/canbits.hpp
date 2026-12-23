#pragma once
// Which bits of a CAN message change (appcan.cpp): kept from one frame of
// an id to the next, so that the ones that do can be lit, and those no
// signal of the database has listed as fields nobody knows yet.

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class CanBits {
public:
    void frame(double time, std::string_view data);
    // From here on: what has changed so far is forgotten (press a pedal
    // after it, and what is lit is the pedal's).
    void forget();

    // Bits are numbered as a DBC does: byte 0's lowest is 0, byte 1's 8.
    u64 changes(u32 bit) const { return bit < bits_.size() ? bits_[bit].changes : 0; }
    // Changed at `since` or later.
    bool changed_since(u32 bit, double since) const { return bit < bits_.size() && bits_[bit].changes && bits_[bit].last >= since; }

    // Bits side by side that change and are not in `known` (a bit for each
    // of the message's), taken for one field each. A field's low bits change
    // most: where the next bit changes clearly more, another begins.
    struct Field {
        u32 start = 0, length = 0;
        u64 changes = 0;  // its busiest bit's
    };
    std::vector<Field> unknown(const std::vector<bool>& known) const;

private:
    struct Bit {
        u64 changes = 0;
        double last = 0;
    };
    std::vector<Bit> bits_;
    std::string data_;  // the last frame's
};

}  // namespace blit
