#pragma once
// A GPU's PC samples per instruction (isa.hpp reads them; a profile keeps
// them, profile.hpp): apart from isa.hpp so that the profiler, in a library
// below the ISA view's, can hold them.
#include <map>
#include <string>

#include "common.hpp"

namespace blit {

// PC samples for the instructions: by source file and line, then the
// instruction's text (spaces made single), the samples on it, how many of
// them issued, and each stall reason's count.
struct InsnSamples {
    u64 samples = 0, issued = 0;
    bool issued_known = false;
    std::map<std::string, u64> stalls;
};
using IsaSamples = std::map<std::string, std::map<u32, std::map<std::string, InsnSamples>>>;

}  // namespace blit
