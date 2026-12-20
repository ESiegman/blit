#pragma once
// Two folders compared, read (appcompare.cpp runs diff and shows it):
// what diff -rq says differs, and what is only under one of them.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// A file that differs, or that is only under one of the folders.
struct FolderDiffRow {
    int kind = 0;  // 0 differ, 1 only in A, 2 only in B, 3 a file on one side and a folder on the other
    std::string rel;
};

// `diff -rq A B`'s lines, read knowing A and B ("Files A/x and B/x differ",
// "Only in A/dir: x", "File A/x is a directory while file B/x is a regular
// file"): what is under each.
// In the order of their paths.
std::vector<FolderDiffRow> folder_diff_read(std::string_view out, const std::string& a, const std::string& b);

}  // namespace blit
