#pragma once
// A file's changes against git, as each document keeps them for its gutter
// (Doc::hunks): apart from git.hpp, so that app.hpp need not include it.
#include "common.hpp"

namespace blit {

// A run of lines that differ from the committed text, in line numbers of
// the text as it is now.
struct GitHunk {
    enum : u8 { kAdded = 1, kModified = 2, kDeleted = 3 };
    u32 line = 0;
    u32 count = 0;  // 0 for kDeleted: lines are gone from before `line`
    u8 kind = 0;
    u32 removed = 0;  // lines of the committed text it took the place of
    bool staged = false;  // the text there is what is staged (the index has it)
    u32 old_line = 0;     // where the lines it took the place of start in the committed text
    bool operator==(const GitHunk&) const = default;
};

}  // namespace blit
