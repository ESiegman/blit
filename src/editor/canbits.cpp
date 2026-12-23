// The bits of a CAN message that change (canbits.hpp).

#include "canbits.hpp"

#include <algorithm>

namespace blit {

void CanBits::frame(double time, std::string_view data) {
    const size_t both = std::min(data.size(), data_.size());
    if (bits_.size() < data.size() * 8) bits_.resize(data.size() * 8);
    for (size_t i = 0; i < both; ++i) {
        const u32 diff = static_cast<u8>(data[i]) ^ static_cast<u8>(data_[i]);
        for (u32 b = 0; diff >> b; ++b)
            if (diff >> b & 1) ++bits_[i * 8 + b].changes, bits_[i * 8 + b].last = time;
    }
    data_.assign(data);
}

void CanBits::forget() { std::ranges::fill(bits_, Bit{}); }

std::vector<CanBits::Field> CanBits::unknown(const std::vector<bool>& known) const {
    std::vector<Field> out;
    for (u32 b = 0; b < bits_.size(); ++b) {
        const u64 n = bits_[b].changes;
        if (!n || (b < known.size() && known[b])) continue;
        const u64 before = !out.empty() && out.back().start + out.back().length == b ? bits_[b - 1].changes : 0;
        if (before && n <= before + before / 2 + 1) {
            ++out.back().length;
            out.back().changes = std::max(out.back().changes, n);
        } else {
            out.push_back({b, 1, n});
        }
    }
    return out;
}

}  // namespace blit
