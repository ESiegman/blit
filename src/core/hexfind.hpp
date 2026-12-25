#pragma once
// Bytes looked for in a file's bytes (the hex view's and the binary
// inspector's "Find bytes…"): what is typed read as a pattern, and where it is.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct HexPattern {
    std::string bytes, any;  // (any[i] not 0: whatever byte is there)
};

// "7f 45 4c 46", "7f454c46", "0x7f, 0x45", "\x7f\x45", "7f ?? 4c" (?? any
// byte) and text in quotes ("RIFF", 'WAVE'), one after another. False, and
// why, at anything else, or with no byte that is known.
bool hex_pattern_parse(std::string_view typed, HexPattern* out, std::string* why);
// Its first place at or after `from`, or (back) its last at or before it; ~0: none.
u64 hex_pattern_find(std::string_view in, const HexPattern& p, u64 from, bool back = false);
// The same as a repeated search goes: from the byte after `at` (or before
// it), and past the end on from the start; *around where it went on so.
u64 hex_pattern_next(std::string_view in, const HexPattern& p, u64 at, bool back, bool* around);

}  // namespace blit
