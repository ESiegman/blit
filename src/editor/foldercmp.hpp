#pragma once
// Two folders compared, read (appcompare.cpp runs diff and shows it):
// what diff -rq says differs, and what is only under one of them. And
// compared here, where one of them is in a commit or an image
// (treehost.hpp), which no diff can be run on.
#include <functional>
#include <stop_token>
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
// How `diff -rq` ended (its exit status, below 0: it never ran), what it
// wrote and its errors, read: why it cannot be taken for a whole answer
// ("": it can), so that a diff that failed, or whose lines are not known
// here, is never two folders that are the same.
std::string folder_diff_why(int status, std::string_view out, std::string_view err, const std::vector<FolderDiffRow>& rows);

// The files of a folder that a repository has or would take (none that it
// ignores), by their paths from it: false where it is in no repository.
using FolderTracked = std::function<bool(const std::string& folder, std::vector<std::string>* files, std::stop_token stop)>;
// The same of two folders, one of them or both a commit's or an image's
// ("git://...", "fw://..."): files by what they hold, links by where they
// lead, a folder only one has as one row. A folder on a disk held against a
// commit: only its `tracked` files, so that what was built there is not all
// listed. A worker's call; false, and why, if one could not be read.
bool folder_compare(const std::string& a, const std::string& b, const FolderTracked& tracked, std::vector<FolderDiffRow>* rows, std::string* why, std::stop_token stop);

}  // namespace blit
