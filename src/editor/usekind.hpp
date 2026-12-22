#pragma once
// What a use of a name does with it, read from its line (writes it, calls
// it, reads it, only declares it), and the next use of a kind from a place.
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class UseKind : u8 { kRead, kWrite, kCall, kDeclare };

// The use at bytes [col, end) of a line: a write (an assignment's left side,
// ++ or -- on it, a declaration with a value), a call (a "(" after it), a
// declaration with no value ("int x;", a parameter), else a read.
UseKind use_kind(std::string_view line, size_t col, size_t end);

// A use of a name in a document, by bytes.
struct NameUse {
    u64 start = 0, end = 0;
    bool write = false, read = false;  // (neither: it is declared there)
};

// From the cursor to the next use (by 1) or the one before (-1) that writes
// the name, or that reads it: which of the uses (-1: there is none), its
// number among those of the kind, how many there are, and whether it went
// round the end of the file (or the start). `uses` in order. The use the
// cursor is on is gone to only when it is the only one.
struct UseStep {
    int at = -1;
    u32 number = 0, count = 0;
    bool round = false, only = false;
};
UseStep use_step(const std::vector<NameUse>& uses, u64 cursor, bool write, int by);

}  // namespace blit
