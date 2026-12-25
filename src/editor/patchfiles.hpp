#pragma once
// The files a patch changes, read from its text (a unified diff, git's or
// diff -u's): each one's path before and after, as git apply takes them
// (the first folder of each path dropped, -p1), "" for /dev/null (a file
// made, or deleted). appgitmore.cpp reads them before and after git apply,
// so that the patch is one change to files that undo takes back.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PatchFile {
    std::string from, to;  // ("" : made, from nothing or as a copy / deleted)
    bool operator==(const PatchFile&) const = default;
};

std::vector<PatchFile> patch_files(std::string_view diff);

// A path as a diff's header has it after "--- " or "+++ ": git's quotes
// ("b/caf\303\251 x.py") and what follows a tab taken off, its first folder
// (the a/ or b/) dropped where `strip`; "" for /dev/null.
std::string patch_path(std::string_view s, bool strip);
// A hunk's heading, "@@ -12,3 +12,4 @@ ...": how many lines it has of the old
// text and of the new, and the new text's line it starts at. False for any
// other line.
struct PatchHunk {
    u64 old_n = 0, new_n = 0, new_at = 0;
};
bool patch_hunk(std::string_view line, PatchHunk* h);

}  // namespace blit
