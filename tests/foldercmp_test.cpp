// Two folders compared, read (foldercmp.hpp): diff -rq's lines, what
// differs and what is only under one, in the order of their paths.
#include <cstdio>
#include <string>

#include "foldercmp.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::string got;
    for (const FolderDiffRow& r : folder_diff_read("Files /a/x and y.c and /b/x and y.c differ\n"
                                                   "Only in /a/sub: old.txt\nOnly in /b: new dir\n"
                                                   "File /a/z is a directory while file /b/z is a regular file\n"
                                                   "Only in /elsewhere: q\ndiff: something else\n",
                                                   "/a", "/b"))
        got += std::to_string(r.kind) + " " + r.rel + "|";
    check("diff -rq", got, "2 new dir|1 sub/old.txt|0 x and y.c|3 z|");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("foldercmp: all passed\n");
    return failed ? 1 : 0;
}
