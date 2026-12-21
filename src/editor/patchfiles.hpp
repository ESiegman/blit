#pragma once
// The files a patch changes, read from its text (a unified diff, git's or
// diff -u's): each one's path before and after, as git apply takes them
// (the first folder of each path dropped, -p1), "" for /dev/null (a file
// made, or deleted). appgitmore.cpp reads them before and after git apply,
// so that the patch is one change to files that undo takes back.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct PatchFile {
    std::string from, to;  // ("" : made / deleted)
    bool operator==(const PatchFile&) const = default;
};

std::vector<PatchFile> patch_files(std::string_view diff);

}  // namespace blit
