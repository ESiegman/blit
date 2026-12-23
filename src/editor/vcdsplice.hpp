#pragma once
// Two dumps of a simulation (VCD) made one: a run's until a time, and from
// there on another's that went on from a checkpoint of it (simcheckpoint.hpp).
// And two compared from a time on, by the signals' names. Knows no window.
#include <optional>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// The dump `base` until `fs` (femtoseconds) and at it, then what `again`
// has: its signals, those that are blit's own (blit_..., of the cuts) left
// out. At `fs` only what differs from there on changes. `base` null: `again`
// alone, without blit's signals. False, and why, for what is not a VCD.
bool vcd_join(const std::string_view* base, std::string_view again, u64 fs, std::string* out, std::string* why);

// Where two dumps first differ, from `fs` on, in the signals both have.
struct VcdDifference {
    u64 fs = 0;
    std::string path, was, is;  // (a signal that differs there, and its values)
    size_t others = 0;          // (how many more do there)
};
struct VcdCompared {
    bool ok = false;
    std::string why;    // (not a VCD)
    size_t signals = 0; // compared
    u64 end = 0;        // (the later's end)
    std::optional<VcdDifference> first;
};
VcdCompared vcd_compare(std::string_view a, std::string_view b, u64 fs);

}  // namespace blit
